using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #181 / #341: a GPU Ribbon Renderer with an Engine Material or a Procedural Material. Per camera a list of Core (#574,
    // addTopologySurface) turns the strips the topology built into triangles facing that
    // camera, in Unity world space and in the GPU metaball vertex layout; the metaball glue kernels
    // (Resources/LiberaGpuMetaballMesh.compute) copy them into a Mesh's raw vertex buffer and write the indexed indirect
    // arguments, so Graphics.RenderMeshIndirect draws the ribbon with the material, like a GPU metaball surface. No readback.
    internal sealed class LiberaGpuTopologySurface : IDisposable
    {
        static readonly int DrawArgsId = Shader.PropertyToID("_DrawArgs"), VerticesId = Shader.PropertyToID("_Vertices"),
            MaxVerticesId = Shader.PropertyToID("_MaxVertices"), MeshVerticesId = Shader.PropertyToID("_MeshVertices"),
            MeshArgsId = Shader.PropertyToID("_MeshArgs"), FlipWindingId = Shader.PropertyToID("_FlipWinding"),
            SegmentUvId = Shader.PropertyToID("_SegmentUv"), OriginId = Shader.PropertyToID("_Origin");
        static readonly VertexAttributeDescriptor[] Layout =
        {
            new VertexAttributeDescriptor(VertexAttribute.Position, VertexAttributeFormat.Float32, 3),
            new VertexAttributeDescriptor(VertexAttribute.Normal, VertexAttributeFormat.Float32, 3),
            new VertexAttributeDescriptor(VertexAttribute.Color, VertexAttributeFormat.Float32, 4),
            new VertexAttributeDescriptor(VertexAttribute.TexCoord0, VertexAttributeFormat.Float32, 2)
        };
        // #341: the segment a vertex lies on (LiberaRibbonValues.hlsl).
        static readonly VertexAttributeDescriptor[] ValueLayout =
        {
            Layout[0], Layout[1], Layout[2], Layout[3],
            new VertexAttributeDescriptor(VertexAttribute.TexCoord1, VertexAttributeFormat.Float32, 2)
        };

        readonly ComputeShader glue;
        readonly int copyVertices, writeArgs;
        readonly GraphicsBuffer meshArgs;
        readonly LiberaGpuKeptBuffers work = new LiberaGpuKeptBuffers(); // the vertices and their number
        GraphicsBuffer meshVertices;
        Mesh mesh;
        readonly LiberaFxMetaballMaterialInstance material;
        readonly MaterialPropertyBlock properties = new MaterialPropertyBlock();
        bool disposed;

        internal int MaxVertices { get; }
        internal int DrawCount { get; private set; }
        internal Material Material => material?.material;
        internal MaterialPropertyBlock Properties => properties;
        /// <summary>#341: the value rows behind the topology's points, when the material reads them (else 0).</summary>
        internal uint ValueRows { get; }

        // maxVertices: the payload's surface vertex capacity (TopologyDraw::surfaceVertices), whole quads.
        // valueRows: those of the topology (LiberaGpuTopologyDrawPayload).
        internal LiberaGpuTopologySurface(int maxVertices, LiberaFxMetaballMaterialInstance material, uint valueRows)
        {
            this.material = material ?? throw new ArgumentNullException(nameof(material));
            ValueRows = material.ParticleRows != 0 ? valueRows : 0;
            MaxVertices = maxVertices - maxVertices % 6;
            if (MaxVertices <= 0) throw new ArgumentOutOfRangeException(nameof(maxVertices));
            try
            {
                LiberaGpuModules.TopologySurface.Load(); // here, not in the first frame that draws
                var glueSource = Resources.Load<ComputeShader>("LiberaGpuMetaballMesh");
                if (glueSource == null || !glueSource.HasKernel("CopyVertices"))
                    throw new InvalidOperationException("The GPU ribbon surface shaders are missing from Resources.");
                glue = LiberaComputeClone.Of(glueSource);
                copyVertices = glue.FindKernel("CopyVertices");
                writeArgs = glue.FindKernel("WriteArgs");
                meshArgs = new GraphicsBuffer(GraphicsBuffer.Target.IndirectArguments | GraphicsBuffer.Target.Structured, 1,
                    GraphicsBuffer.IndirectDrawIndexedArgs.size);
                meshArgs.SetData(new[] { new GraphicsBuffer.IndirectDrawIndexedArgs { instanceCount = 1 } });
                mesh = new Mesh { name = "Libera FX GPU ribbon surface", hideFlags = HideFlags.DontSave };
                mesh.vertexBufferTarget |= GraphicsBuffer.Target.Raw;
                mesh.SetVertexBufferParams(MaxVertices, ValueRows != 0 ? ValueLayout : Layout);
                mesh.SetIndexBufferParams(MaxVertices, IndexFormat.UInt32);
                var indices = new uint[MaxVertices];
                for (var index = 0; index < indices.Length; ++index) indices[index] = (uint)index;
                const MeshUpdateFlags flags = MeshUpdateFlags.DontRecalculateBounds | MeshUpdateFlags.DontValidateIndices |
                    MeshUpdateFlags.DontNotifyMeshUsers;
                mesh.SetIndexBufferData(indices, 0, 0, indices.Length, flags);
                mesh.subMeshCount = 1;
                mesh.SetSubMesh(0, new SubMeshDescriptor(0, MaxVertices, MeshTopology.Triangles), flags);
                mesh.bounds = new Bounds(Vector3.zero, Vector3.one * 1e6f);
                meshVertices = mesh.GetVertexBuffer(0);
                glue.SetBuffer(copyVertices, MeshVerticesId, meshVertices);
                glue.SetBuffer(writeArgs, MeshArgsId, meshArgs);
                glue.SetInt(MaxVerticesId, MaxVertices);
                glue.SetInt(SegmentUvId, ValueRows != 0 ? 1 : 0);
                material.Apply(properties);
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        // Expands the strips the topology built last (effect world, placed by effectToWorld) facing camera; points holds
        // pointCapacity points, the value rows behind them.
        internal unsafe void Build(GraphicsBuffer points, uint pointCapacity, GraphicsBuffer segments, GraphicsBuffer counters, Camera camera,
            Matrix4x4 effectToWorld, LiberaGpuTopologyDrawPayload draw)
        {
            if (disposed) throw new ObjectDisposedException(nameof(LiberaGpuTopologySurface));
            LiberaGpuWork.Clear(); // an exception may have left some
            ref var item = ref LiberaGpuWork.AddTopologySurface(work, points, segments, counters);
            fixed (float* rows = item.simToHost) NativeGpuWork.Matrix(rows, effectToWorld);
            // Perspective: the camera position (w 1). Orthographic (#124): the direction toward the viewer, -Forward (w 0).
            var position = camera.transform.position;
            var back = -camera.transform.forward;
            var eye = camera.orthographic ? new Vector4(back.x, back.y, back.z, 0) : new Vector4(position.x, position.y, position.z, 1);
            fixed (float* to = item.camera) NativeGpuWork.Set(to, eye);
            for (var axis = 0; axis < 3; ++axis) item.up[axis] = draw.up[axis];
            item.facing = draw.cameraFacing && !draw.crossRibbon ? 1u : 0u;
            item.crossRibbon = draw.crossRibbon ? 1u : 0u;
            item.curvePieces = (uint)draw.CurvePieces;
            item.segmentCapacity = (uint)segments.count;
            // As the strip shader: Size.x x Width is as wide as a sprite of the same particle, in host units (#162).
            item.widthToHost = draw.sizeScale * ((Vector3)effectToWorld.GetColumn(0)).magnitude;
            item.maxVertices = (uint)MaxVertices;
            LiberaGpuWork.Run();
            glue.SetBuffer(copyVertices, VerticesId, work.Vertices);
            glue.SetBuffer(copyVertices, DrawArgsId, work.DrawArgs);
            glue.SetBuffer(writeArgs, DrawArgsId, work.DrawArgs);
            // The quads' corner order follows the strip, not the camera: each triangle is turned to face its normal.
            glue.SetInt(FlipWindingId, 2);
            glue.Dispatch(writeArgs, 1, 1, 1);
            properties.SetFloat(LiberaFxRibbonValues.RepeatId, LiberaFxRibbonValues.Repeat(draw.uvMode));
            if (ValueRows == 0) return;
            properties.SetBuffer(LiberaFxRibbonValues.BufferId, points);
            properties.SetVector(LiberaFxRibbonValues.LayoutId, LiberaFxRibbonValues.GpuLayout(pointCapacity, ValueRows));
        }

        // Copies the surface built last into the mesh, relative to origin: Graphics.RenderMeshIndirect places a mesh at its
        // bounds' centre, so its vertices are relative to it; a command buffer draws it where it is (origin zero).
        void Place(Vector3 origin)
        {
            glue.SetVector(OriginId, origin);
            glue.Dispatch(copyVertices, (MaxVertices + 63) / 64, 1, 1);
        }

        // Draws the surface built last for camera; worldBounds bounds every vertex.
        internal void Draw(Camera camera, int layer, Bounds worldBounds, Material drawMaterial)
        {
            if (disposed || mesh == null) return;
            material.Refresh(properties);
            var parameters = new RenderParams(drawMaterial ? drawMaterial : material.material)
            {
                camera = camera,
                layer = layer,
                worldBounds = worldBounds,
                matProps = properties,
                shadowCastingMode = ShadowCastingMode.Off,
                receiveShadows = false
            };
            Place(worldBounds.center);
            Graphics.RenderMeshIndirect(parameters, mesh, meshArgs, 1, 0);
            DrawCount++;
        }

        // Under a Render Texture target (#132): the surface built last into the slot with its slot-blended material.
        internal void Record(CommandBuffer commands, Material drawMaterial)
        {
            if (disposed || mesh == null) return;
            material.Refresh(properties);
            Place(Vector3.zero);
            commands.DrawMeshInstancedIndirect(mesh, 0, drawMaterial, 0, meshArgs, 0, properties);
            DrawCount++;
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            meshVertices?.Dispose();
            meshVertices = null;
            work.Dispose();
            meshArgs?.Dispose();
            Destroy(mesh);
            mesh = null;
            Destroy(glue);
            material?.Dispose();
        }

        static void Destroy(UnityEngine.Object value)
        {
            if (value == null) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
