using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // A CPU Metaball Renderer (docs/design/metaball-renderer.md): every frame the Render Graph gives each live
    // particle a sphere (position, radius, weight, color; #489 a shape) in effect world, Core's Marching Cubes mesher
    // (libera_metaball_memory_build) builds the surface, and the triangles are written to one Unity Mesh in Unity
    // world space (effect world through the coordinate basis; winding kept when the basis mirrors). The mesh is
    // drawn by one submission with the card's material (LiberaFxMetaballMaterialInstance). All buffers are
    // reused and grow on demand.
    internal sealed class LiberaFxCpuMetaballRenderer : IDisposable
    {
        [StructLayout(LayoutKind.Sequential)]
        private struct Vertex
        {
            public Vector3 position;
            public Vector3 normal;
            public Vector4 color;
            public Vector2 uv;
        }

        private static readonly VertexAttributeDescriptor[] Layout =
        {
            new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3),
            new VertexAttributeDescriptor(VertexAttribute.Normal, VertexAttributeFormat.Float32, 3),
            new VertexAttributeDescriptor(VertexAttribute.Color, VertexAttributeFormat.Float32, 4),
            new VertexAttributeDescriptor(VertexAttribute.TexCoord0, VertexAttributeFormat.Float32, 2)
        };
        private const MeshUpdateFlags UpdateFlags = MeshUpdateFlags.DontRecalculateBounds |
            MeshUpdateFlags.DontValidateIndices | MeshUpdateFlags.DontNotifyMeshUsers;

        private readonly LiberaFxPreparedCpuParticleRenderer definition;
        private readonly Transform parent;
        private readonly LiberaFxRenderStatisticsCounter statistics;
        private readonly LiberaFxRenderGraph renderGraph;
        private readonly int positionSlot, radiusSlot, weightSlot, colorSlot;
        private readonly int shapeSlot; // where a shape starts in a row (Core checked it); -1: all are balls
        private const int ShapeFloats = 14;
        private readonly LiberaFxMetaballMaterialInstance material;
        private readonly LiberaFxDrawPropertyState propertyState;
        private readonly LiberaFxRenderSubmission submission;
        internal LiberaFxRenderSubmission Submission => submission;
        private Mesh mesh;
        private NativeRenderParticle[] renderParticles = Array.Empty<NativeRenderParticle>();
        private double[] renderCustom = Array.Empty<double>(), renderOutputs = Array.Empty<double>();
        private float[] spheres = Array.Empty<float>(), shapes; // shapes: null for balls
        private float[] coreVertices = Array.Empty<float>();
        private Vertex[] vertices = Array.Empty<Vertex>();
        private uint[] indices = Array.Empty<uint>();
        private readonly LiberaFxMetaballMemory memory = new LiberaFxMetaballMemory();
        private readonly double[] place = new double[16];
        private int meshVertexCapacity, meshIndexCapacity;
        private LiberaFxCpuMetaballRenderer lender; // whose mesh this card shows instead of its own, and as of when
        private int version, lentVersion;
        private bool disposed;

        internal LiberaFxCpuMetaballRenderer(Transform parent, LiberaFxPreparedCpuParticleRenderer definition,
            LiberaFxRenderStatisticsCounter statistics,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources = null,
            Func<string, uint, Texture> resolveGenerated = null)
        {
            this.parent = parent;
            this.definition = definition;
            this.statistics = statistics;
            try
            {
                renderGraph = new LiberaFxRenderGraph(definition.renderGraph);
                positionSlot = renderGraph.Require("position", 3);
                radiusSlot = renderGraph.Require("radius", 1);
                weightSlot = renderGraph.Require("weight", 1);
                colorSlot = renderGraph.Require("color", 4);
                shapeSlot = renderGraph.Optional("shape", 1);
                material = new LiberaFxMetaballMaterialInstance(definition.metaballMaterial,
                    proceduralResources, resolveGenerated);
                mesh = new Mesh { name = "Libera FX metaball surface " + definition.nodeId, hideFlags = HideFlags.DontSave };
                mesh.MarkDynamic();
                propertyState = new LiberaFxDrawPropertyState(1 + material.PropertyCount);
                material.Apply(propertyState);
                submission = new LiberaFxRenderSubmission(propertyState, statistics)
                    { owner = parent, useMeshRendererLighting = true, castShadows = definition.castShadows, sort = definition.sort };
                submission.Configure(mesh, material.material, 0, parent.gameObject.layer, statistics);
                submission.enabled = false;
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        internal int ActiveParticles { get; private set; }
        internal int VertexCount { get; private set; }
        internal Mesh Mesh => lender != null ? lender.mesh : mesh;
        internal Material Material => material?.material;

        // #303: a camera's copy draws the particles this one read just before; null: it reads them itself.
        internal LiberaFxCpuMetaballRenderer ParticleSource { private get; set; }

        // #499: the metaball cards of the scope that are updated before this one.
        internal LiberaFxCpuMetaballRenderer[] Earlier { private get; set; } = Array.Empty<LiberaFxCpuMetaballRenderer>();

        internal void Update(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            if (disposed || !parent) throw new ObjectDisposedException(nameof(LiberaFxCpuMetaballRenderer));
            material.Refresh(propertyState);
            var result = host.CpuParticleCount(containerId, instanceId, definition.systemIdBytes, out var count);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Could not read CPU particle count for " + definition.nodeId + ": " + result);
            var total = (int)count;
            // Effect world is the host world under the coordinate basis, relative to O (#144 stage 5); an unconnected
            // Draw Matrix is identity.
            var effectToWorld = host.EffectToHostMatrix();
            var drawMatrix = definition.drawRows != null
                ? LiberaFxRenderScope.ReadDrawTransform(host, containerId == null, containerId, instanceId, definition.drawRows)
                : Matrix4x4.identity;
            var sphereCount = 0;
            if (total > 0)
            {
                var customStride = renderGraph.CustomSlotCount;
                if (ParticleSource != null)
                {
                    renderParticles = ParticleSource.renderParticles;
                    renderCustom = ParticleSource.renderCustom;
                }
                else LiberaFxCpuParticleRenderInstance.ReadParticles(host, containerId, instanceId, definition.systemIdBytes, total,
                    ref renderParticles, ref renderCustom, customStride);
                LiberaFxReusedArrays.Grow(ref renderOutputs, checked(total * renderGraph.Stride));
                LiberaFxReusedArrays.Grow(ref spheres, checked(total * 9));
                if (shapeSlot >= 0 && (shapes == null || shapes.Length < total * ShapeFloats)) shapes = new float[checked(total * ShapeFloats)];
                renderGraph.SetContext(drawMatrix, definition.drawScale);
                // #285: the camera this copy is built for, when the card is split per camera; else the Render View's (#128).
                var own = LiberaFxLodViews.BuildCamera(definition.sort, parent);
                renderGraph.SetView(own ? own : LiberaFxRenderViewFilter.EffectCamera(definition.sort.renderView, parent, definition.viewDependent,
                    once: !string.IsNullOrEmpty(definition.sort.slot)), effectToWorld);
                renderGraph.SetHost(host, containerId, instanceId);
                renderGraph.Evaluate(renderParticles, total, renderCustom, customStride, renderOutputs);
                var stride = renderGraph.Stride;
                for (var index = 0; index < total; ++index)
                {
                    if (renderParticles[index].id == 0) continue; // not a live particle
                    var row = index * stride;
                    var radius = renderOutputs[row + radiusSlot];
                    var weight = renderOutputs[row + weightSlot];
                    if (!Finite(radius) || !Finite(weight) || (shapeSlot < 0 && radius <= 0) || weight == 0) continue;
                    var o = sphereCount * 9;
                    var finite = true;
                    for (var lane = 0; lane < 3; ++lane) finite &= Finite(renderOutputs[row + positionSlot + lane]);
                    for (var lane = 0; lane < 4; ++lane) finite &= Finite(renderOutputs[row + colorSlot + lane]);
                    for (var lane = 0; shapeSlot >= 0 && lane < ShapeFloats; ++lane) finite &= Finite(renderOutputs[row + shapeSlot + lane]);
                    if (!finite) continue;
                    for (var lane = 0; shapeSlot >= 0 && lane < ShapeFloats; ++lane)
                        shapes[sphereCount * ShapeFloats + lane] = (float)renderOutputs[row + shapeSlot + lane];
                    for (var lane = 0; lane < 3; ++lane) spheres[o + lane] = (float)renderOutputs[row + positionSlot + lane];
                    spheres[o + 3] = (float)radius;
                    spheres[o + 4] = (float)weight;
                    for (var lane = 0; lane < 4; ++lane) spheres[o + 5 + lane] = (float)renderOutputs[row + colorSlot + lane];
                    ++sphereCount;
                }
            }
            ActiveParticles = total;
            // #492: balls at rest keep their surface. Its vertices have the basis in them.
            for (var lane = 0; lane < 16; ++lane) place[lane] = effectToWorld[lane];
            var changed = memory.MustBuild(spheres, shapes, sphereCount, definition, place);
            if (changed || lender != null && lender.version != lentVersion)
            {
                // #499: an earlier card of the scope with the same surface (colour and Distortion of one system) lends its mesh.
                lender = null;
                foreach (var other in Earlier)
                    if (other.lender == null && memory.SameAs(other.memory)) lender = other;
                if (lender != null)
                {
                    VertexCount = lender.VertexCount;
                    lentVersion = lender.version;
                }
                else Upload(effectToWorld);
                submission.mesh = lender != null ? lender.mesh : mesh;
                memory.Built();
            }
            submission.layer = parent.gameObject.layer;
            submission.SetMatrix(Matrix4x4.identity);
            submission.effectToWorld = effectToWorld;
            submission.enabled = VertexCount > 0;
        }

        // Writes the surface to the mesh in Unity world space: positions through effectToWorld, normals through
        // its inverse transpose, and each triangle's winding reversed when the basis mirrors.
        private void Upload(Matrix4x4 effectToWorld)
        {
            memory.Build(ref coreVertices, ref indices, out var count, out var indexCount);
            if (vertices.Length < count) vertices = new Vertex[Math.Max(count, vertices.Length * 2)];
            var normals = effectToWorld.inverse.transpose;
            var min = new Vector3(float.MaxValue, float.MaxValue, float.MaxValue);
            var max = -min;
            for (var index = 0; index < count; ++index)
            {
                // Core vertex: position 3, normal 3, uv 2, color 4.
                var o = index * 12;
                var position = effectToWorld.MultiplyPoint3x4(new Vector3(coreVertices[o], coreVertices[o + 1], coreVertices[o + 2]));
                var normal = normals.MultiplyVector(new Vector3(coreVertices[o + 3], coreVertices[o + 4], coreVertices[o + 5]));
                vertices[index] = new Vertex
                {
                    position = position,
                    normal = normal.sqrMagnitude > 1e-12f ? normal.normalized : Vector3.up,
                    uv = new Vector2(coreVertices[o + 6], coreVertices[o + 7]),
                    color = new Vector4(coreVertices[o + 8], coreVertices[o + 9], coreVertices[o + 10], coreVertices[o + 11])
                };
                min = Vector3.Min(min, position);
                max = Vector3.Max(max, position);
            }
            if (effectToWorld.determinant < 0)
                for (var index = 0; index < indexCount; index += 3)
                    (indices[index + 1], indices[index + 2]) = (indices[index + 2], indices[index + 1]);
            if (count > meshVertexCapacity)
            {
                meshVertexCapacity = Math.Max(count, meshVertexCapacity * 2);
                mesh.SetVertexBufferParams(meshVertexCapacity, Layout);
            }
            if (indexCount > meshIndexCapacity)
            {
                meshIndexCapacity = Math.Max(indexCount, meshIndexCapacity * 2);
                mesh.SetIndexBufferParams(meshIndexCapacity, IndexFormat.UInt32);
            }
            if (indexCount > 0)
            {
                mesh.SetVertexBufferData(vertices, 0, 0, count, 0, UpdateFlags);
                mesh.SetIndexBufferData(indices, 0, 0, indexCount, UpdateFlags);
                statistics?.GeometryUpload(count);
            }
            if (meshIndexCapacity > 0)
            {
                mesh.subMeshCount = 1;
                mesh.SetSubMesh(0, new SubMeshDescriptor(0, indexCount, MeshTopology.Triangles) { vertexCount = count }, UpdateFlags);
            }
            mesh.bounds = count > 0 ? new Bounds((min + max) * 0.5f, max - min) : new Bounds(Vector3.zero, Vector3.zero);
            VertexCount = count;
            ++version;
        }

        private static bool Finite(double value) =>
            !double.IsNaN(value) && !double.IsInfinity(value) && value >= -float.MaxValue && value <= float.MaxValue;

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            submission?.Dispose();
            renderGraph?.Dispose();
            memory.Dispose();
            material?.Dispose();
            if (mesh)
            {
                if (Application.isPlaying) UnityEngine.Object.Destroy(mesh);
                else UnityEngine.Object.DestroyImmediate(mesh);
            }
            mesh = null;
        }
    }
}
