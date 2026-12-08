using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    internal sealed class LiberaFxCpuParticleRenderInstance : IDisposable
    {
        private readonly LiberaFxPreparedCpuParticleRenderer definition;
        private readonly List<Vector3> centers = new List<Vector3>();
        private readonly List<Vector2> uvs = new List<Vector2>();
        private readonly List<Vector2> offsets = new List<Vector2>();
        private readonly List<Color> colors = new List<Color>();
        private readonly List<Vector4>[] materialChannels = {
            new List<Vector4>(), new List<Vector4>(), new List<Vector4>(), new List<Vector4>(), new List<Vector4>() };
        private readonly NativeCpuParticleMaterialValues[] materialBatch = new NativeCpuParticleMaterialValues[256];
        private LiberaFxProceduralResource proceduralMaterial;
        private readonly List<Vector2> materialIndices = new List<Vector2>();
        private uint[] extraSlots;
        private float[] extraBatch, extraPixels;
        private Texture2D extraTexture;
        private readonly List<int> indices = new List<int>();
        private readonly Transform parent;
        private readonly LiberaFxRenderStatisticsCounter statistics;
        private LiberaFxRenderSubmission submission;
        private Mesh mesh;
        private Material material;
        private bool ownsMaterial;
        private bool disposed;
        // A CPU Model Renderer draws through its own submissions instead of the sprite batch.
        private LiberaFxCpuModelRenderer modelRenderer;
        // Render Graph inputs and outputs for every live particle (grown on demand).
        private LiberaFxRenderGraph renderGraph;
        private int positionSlot, rightSlot, upSlot, sizeSlot, colorSlot;
        private NativeRenderParticle[] renderParticles = Array.Empty<NativeRenderParticle>();
        private NativeCpuParticleMaterialValues[] materialValues = Array.Empty<NativeCpuParticleMaterialValues>();
        private double[] renderCustom = Array.Empty<double>(), renderOutputs = Array.Empty<double>();

        private LiberaFxCpuParticleRenderInstance(Transform parent,
            LiberaFxPreparedCpuParticleRenderer definition,
            LiberaFxRenderStatisticsCounter statistics)
        {
            this.parent = parent;
            this.definition = definition;
            this.statistics = statistics;
            centers.Capacity = 256;
            uvs.Capacity = 256;
            offsets.Capacity = 256;
            colors.Capacity = 256;
            indices.Capacity = 384;
        }

        public static LiberaFxCpuParticleRenderInstance Create(
            Transform parent, LiberaFxPreparedCpuParticleRenderer definition,
            LiberaFxRenderStatisticsCounter statistics,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources = null)
        {
            var instance = new LiberaFxCpuParticleRenderInstance(parent, definition, statistics);
            try
            {
                if (definition.model != null)
                {
                    instance.modelRenderer = new LiberaFxCpuModelRenderer(parent, definition, statistics);
                    return instance;
                }
                instance.renderGraph = new LiberaFxRenderGraph(definition.renderGraph);
                instance.positionSlot = instance.renderGraph.Require("position", 3);
                instance.rightSlot = instance.renderGraph.Require("right", 3);
                instance.upSlot = instance.renderGraph.Require("up", 3);
                instance.sizeSlot = instance.renderGraph.Require("size", 2);
                instance.colorSlot = instance.renderGraph.Require("color", 4);
                if (!SystemInfo.supports32bitsIndexBuffer)
                    throw new NotSupportedException(
                        "CPU particles require 32-bit mesh indices.");
                instance.mesh = new Mesh
                {
                    name = "Libera FX CPU particle batch",
                    hideFlags = HideFlags.DontSave,
                    indexFormat = IndexFormat.UInt32
                };
                instance.mesh.MarkDynamic();
                LiberaFxDrawPropertyState propertyState = null;
                if (definition.customMaterial != null)
                {
                    instance.material = definition.customMaterial;
                    instance.ownsMaterial = false;
                    var propCount = (definition.texturePropertyIds?.Length ?? 0) +
                        (definition.materialParameterPropertyIds?.Length ?? 0);
                    if (propCount > 0)
                    {
                        propertyState = new LiberaFxDrawPropertyState(propCount);
                        for (var i = 0; i < (definition.texturePropertyIds?.Length ?? 0); ++i)
                            propertyState.SetTexture(definition.texturePropertyIds[i], definition.textureValues[i]);
                        for (var i = 0; i < (definition.materialParameterPropertyIds?.Length ?? 0); ++i)
                        {
                            var val = definition.materialParameterDefaults[i];
                            if (val.Length == 1)
                                propertyState.SetFloat(definition.materialParameterPropertyIds[i], val[0]);
                            else
                                propertyState.SetVector(definition.materialParameterPropertyIds[i],
                                    new Vector4(val.Length > 0 ? val[0] : 0f, val.Length > 1 ? val[1] : 0f,
                                        val.Length > 2 ? val[2] : 0f, val.Length > 3 ? val[3] : 0f));
                        }
                    }
                }
                else
                {
                    var shader = Resources.Load<Shader>("LiberaFxCpuParticle");
                    if (!shader || !shader.isSupported)
                        throw new NotSupportedException(
                            "CPU particles require the Libera FX billboard shader.");
                    var activeTexture = definition.texture;
                    var additive = definition.additive;
                    var proceduralId = !string.IsNullOrEmpty(definition.proceduralMaterial)
                        ? definition.proceduralMaterial : definition.proceduralTexture;
                    if (!string.IsNullOrEmpty(proceduralId))
                    {
                        if (proceduralResources == null ||
                            !proceduralResources.TryGetValue(proceduralId, out var producer) || !producer.texture)
                            throw new InvalidOperationException("CPU particle procedural material/texture is outside this resource scope.");
                        activeTexture = producer.texture;
                        if (!string.IsNullOrEmpty(definition.proceduralMaterial))
                        {
                            instance.proceduralMaterial = producer;
                            additive = producer.definition.recipe.blend == "additive";
                        }
                    }
                    instance.material = new Material(shader)
                    {
                        hideFlags = HideFlags.DontSave,
                        mainTexture = activeTexture
                    };
                    instance.ownsMaterial = true;
                    instance.proceduralMaterial?.BindFragment(instance.material);
                    instance.material.SetInt("_SrcBlend", (int)BlendMode.SrcAlpha);
                    instance.material.SetInt("_DstBlend", (int)(additive
                        ? BlendMode.One : BlendMode.OneMinusSrcAlpha));
                }
                instance.submission = new LiberaFxRenderSubmission(propertyState, statistics);
                instance.submission.owner = parent;
                instance.submission.Configure(instance.mesh, instance.material, 0,
                    parent.gameObject.layer, statistics);
                return instance;
            }
            catch
            {
                instance.Dispose();
                throw;
            }
        }

        public void Update(NativeInstance.NativeSpawnableHostBase host,
            byte[] containerId = null, ulong instanceId = 0)
        {
            if (disposed || !parent)
            {
                throw new ObjectDisposedException(nameof(LiberaFxCpuParticleRenderInstance));
            }
            if (modelRenderer != null)
            {
                modelRenderer.Update(host, containerId, instanceId);
                return;
            }
            var result = host.CpuParticleCount(containerId, instanceId, definition.nodeIdBytes, out var count);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Could not read CPU particle count for " + definition.nodeId + ": " + result);
            if (count > 1000000)
                throw new InvalidOperationException("CPU particle count exceeds the native system capacity limit.");
            if (count == 0 || definition.spriteAnimation?.partCount==0)
            {
                submission.enabled = false;
                return;
            }

            centers.Clear();
            uvs.Clear();
            offsets.Clear();
            colors.Clear();
            foreach (var channel in materialChannels) channel.Clear();
            materialIndices.Clear();
            var extraCount = Math.Max(0, (definition.materialCustomSlots?.Length ?? 0) - 16);
            if (proceduralMaterial != null && extraCount > 0)
            {
                extraSlots ??= definition.materialCustomSlots.Skip(16).ToArray();
                extraBatch ??= new float[checked(256 * extraCount)];
                if (Native.libera_particle_custom_texture_layout(count, (uint)extraCount, (uint)SystemInfo.maxTextureSize,
                    out var width, out var height, out _) != NativeResult.Ok)
                    throw new InvalidOperationException("Particle custom data exceeds this graphics device's texture limits.");
                if (!extraTexture || extraTexture.width != (int)width || extraTexture.height != (int)height)
                {
                    if (extraTexture) DestroyOwned(extraTexture);
                    extraTexture = new Texture2D((int)width, (int)height, TextureFormat.RGBAFloat, false, true)
                        { hideFlags = HideFlags.DontSave, filterMode = FilterMode.Point, wrapMode = TextureWrapMode.Clamp };
                    extraPixels = new float[checked((int)(width * height * 4))];
                }
                Array.Clear(extraPixels, 0, extraPixels.Length);
            }
            proceduralMaterial?.BindFragment(material);
            indices.Clear();
            // Effect world (the Render Graph outputs) to Unity world, and the simulation-to-effect-world
            // draw Matrix the Render Graph applies: the host world under an authored Matrix, else the
            // scope's local space.
            Matrix4x4 effectToWorld, drawMatrix;
            if (definition.drawRows != null)
            {
                effectToWorld = host.CoordinateBasis.EffectToHostMatrix();
                drawMatrix = LiberaFxRenderScope.ReadDrawTransform(host, containerId == null, containerId, instanceId, definition.drawRows);
            }
            else
            {
                effectToWorld = parent.localToWorldMatrix;
                drawMatrix = Matrix4x4.identity;
            }
            if (effectToWorld.determinant == 0)
                throw new InvalidOperationException("CPU particle batch cannot use a singular owner transform.");
            var total = (int)count;
            var customStride = renderGraph.CustomSlotCount;
            if (renderParticles.Length < total)
            {
                renderParticles = new NativeRenderParticle[total];
                renderOutputs = new double[checked(total * renderGraph.Stride)];
                renderCustom = new double[checked(total * customStride)];
                if (proceduralMaterial != null) materialValues = new NativeCpuParticleMaterialValues[total];
            }
            if (proceduralMaterial != null && materialValues.Length < total) materialValues = new NativeCpuParticleMaterialValues[total];
            if (renderCustom.Length < total * customStride) renderCustom = new double[checked(total * customStride)];
            for (var first = 0; first < total; first += 256)
            {
                var chunk = Math.Min(256, total - first);
                result = host.CpuParticleReadRender(containerId, instanceId, definition.nodeIdBytes, (uint)first,
                    renderParticles, first, chunk, renderCustom, (uint)customStride, out var written);
                if (result != NativeResult.Ok || written != chunk)
                    throw new InvalidOperationException("Could not read CPU particle Render Graph inputs: " + result);
                if (proceduralMaterial == null) continue;
                result = host.CpuParticleReadMaterial(containerId, instanceId, definition.nodeIdBytes, (uint)first, materialBatch, out written, definition.materialCustomSlots);
                if (result != NativeResult.Ok || written != chunk)
                    throw new InvalidOperationException("Could not read CPU particle material attributes: " + result);
                Array.Copy(materialBatch, 0, materialValues, first, chunk);
                if (extraCount > 0)
                {
                    result = host.CpuParticleReadMaterialCustom(containerId, instanceId, definition.nodeIdBytes, (uint)first, extraSlots, extraBatch, out written);
                    if (result != NativeResult.Ok || written != chunk)
                        throw new InvalidOperationException("Could not read CPU particle custom data: " + result);
                    Array.Copy(extraBatch, 0, extraPixels, checked(first * extraCount), checked((int)written * extraCount));
                }
            }
            var cam = definition.billboardCamera ? definition.billboardCamera : Camera.main;
            renderGraph.SetContext(drawMatrix, definition.drawScale);
            renderGraph.SetView(LiberaGpuParticleRuntime.RenderView(cam, effectToWorld));
            renderGraph.Evaluate(renderParticles, total, renderCustom, customStride, renderOutputs);
            var stride = renderGraph.Stride;
            // Part-major submission preserves the Sprite editor's layer order.
            for (var part=0;part<(definition.spriteAnimation?.partCount ?? 1);++part)
            for (var index = 0; index < total; ++index)
            {
                if (renderParticles[index].id == 0)
                    throw new InvalidOperationException("Could not read a live CPU particle snapshot.");
                var row = index * stride;
                var center = Vector3At(row + positionSlot);
                var right = Vector3At(row + rightSlot).normalized;
                var up = Vector3At(row + upSlot).normalized;
                var x = ToFloat(0.5 * renderOutputs[row + sizeSlot]);
                var y = ToFloat(0.5 * renderOutputs[row + sizeSlot + 1]);
                var color = new Color(ToFloat(renderOutputs[row + colorSlot]), ToFloat(renderOutputs[row + colorSlot + 1]),
                    ToFloat(renderOutputs[row + colorSlot + 2]), ToFloat(renderOutputs[row + colorSlot + 3]));
                var first = centers.Count;
                float u0=0, v0=0, u1=1, v1=1;
                var sprite=default(ParticleSpriteSample);
                if (definition.spriteAnimation!=null)
                {
                    sprite=definition.spriteAnimation.Sample(part,renderParticles[index].age);
                    u0=(float)sprite.u; v0=(float)(1-sprite.v-sprite.height);
                    u1=u0+(float)sprite.width; v1=v0+(float)sprite.height;
                }
                void Vertex(float u,float v,float ox,float oy)
                {
                    if (definition.spriteAnimation!=null)
                    {
                        var px=ox*sprite.scaleX; var py=oy*sprite.scaleY;
                        var c=Math.Cos(sprite.rotation); var s=Math.Sin(sprite.rotation);
                        ox=ToFloat(px*c-py*s+2*x*sprite.x); oy=ToFloat(px*s+py*c+2*y*sprite.y);
                    }
                    // Final effect-world corners: the builtin shader adds no view-space offset.
                    AddVertex(center + right * ox + up * oy,color,u,v,0,0);
                    if (proceduralMaterial != null)
                    {
                        var values = materialValues[index];
                        materialIndices.Add(new Vector2(index, 0));
                        materialChannels[0].Add(Vector(values.standard));
                        materialChannels[1].Add(Vector(values.custom0));
                        materialChannels[2].Add(Vector(values.custom1));
                        materialChannels[3].Add(Vector(values.custom2));
                        materialChannels[4].Add(Vector(values.custom3));
                    }
                }
                Vertex(u0,v0,-x,-y); Vertex(u1,v0,x,-y);
                Vertex(u1,v1,x,y); Vertex(u0,v1,-x,y);
                indices.Add(first);
                indices.Add(first + 2);
                indices.Add(first + 1);
                indices.Add(first);
                indices.Add(first + 3);
                indices.Add(first + 2);
            }
            mesh.SetVertices(centers);
            mesh.SetUVs(0, uvs);
            mesh.SetUVs(1, offsets);
            mesh.SetColors(colors);
            if (proceduralMaterial != null)
            {
                for (var channel = 0; channel < materialChannels.Length; ++channel)
                    mesh.SetUVs(channel + 2, materialChannels[channel]);
                mesh.SetUVs(7, materialIndices);
                material.SetInt("_ParticleExtraCount", extraCount);
                if (extraCount > 0)
                {
                    extraTexture.SetPixelData(extraPixels, 0); extraTexture.Apply(false, false);
                    material.SetTexture("_ParticleExtraValues", extraTexture);
                    material.SetInt("_ParticleExtraWidth", extraTexture.width);
                }
            }
            mesh.SetTriangles(indices, 0, true);
            submission.layer = parent.gameObject.layer;
            submission.SetMatrix(effectToWorld);
            submission.enabled = true;
            statistics?.GeometryUpload(centers.Count);
        }

        private void AddVertex(Vector3 center, Color color, float u, float v, float x, float y)
        {
            centers.Add(center);
            colors.Add(color);
            uvs.Add(new Vector2(u, v));
            offsets.Add(new Vector2(x, y));
        }

        private Vector3 Vector3At(int offset) =>
            new Vector3(ToFloat(renderOutputs[offset]), ToFloat(renderOutputs[offset + 1]), ToFloat(renderOutputs[offset + 2]));

        private static float ToFloat(double value)
        {
            if (double.IsNaN(value) || double.IsInfinity(value) ||
                value < -float.MaxValue || value > float.MaxValue)
                throw new InvalidOperationException(
                    "CPU particle snapshot cannot be represented as finite Unity floats.");
            return (float)value;
        }
        private static Vector4 Vector(NativeParticleFloat4 value) => new Vector4(value.x, value.y, value.z, value.w);

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            modelRenderer?.Dispose();
            modelRenderer = null;
            if (submission != null) submission.Dispose();
            submission = null;
            renderGraph?.Dispose();
            renderGraph = null;
            if (mesh) DestroyOwned(mesh);
            if (extraTexture) DestroyOwned(extraTexture);
            if (ownsMaterial && material) DestroyOwned(material);
        }

        private static void DestroyOwned(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
