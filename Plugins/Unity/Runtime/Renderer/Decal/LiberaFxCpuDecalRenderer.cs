using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #171 a CPU Decal Renderer (docs/site/decal-renderer.md): every frame the Render Graph gives each live particle
    // a box (position, xAxis, yAxis, zAxis, size, color) in effect world, and LiberaFxDecalProjectors places one URP
    // DecalProjector per particle (shared with the GPU Decal Renderer, #175).
    internal sealed class LiberaFxCpuDecalRenderer : IDisposable
    {
        private readonly LiberaFxPreparedCpuParticleRenderer definition;
        private readonly Transform parent;
        private readonly LiberaFxRenderGraph renderGraph;
        private readonly int positionSlot, xSlot, ySlot, zSlot, sizeSlot, colorSlot;
        private readonly LiberaFxDecalProjectors projectors;
        private NativeRenderParticle[] renderParticles = Array.Empty<NativeRenderParticle>();
        private double[] renderCustom = Array.Empty<double>(), renderOutputs = Array.Empty<double>();
        private bool disposed;

        internal LiberaFxCpuDecalRenderer(Transform parent, LiberaFxPreparedCpuParticleRenderer definition,
            IReadOnlyDictionary<string, LiberaFxProceduralResource> proceduralResources = null,
            Func<string, uint, Texture> resolveGenerated = null)
        {
            this.parent = parent;
            this.definition = definition;
            try
            {
                renderGraph = new LiberaFxRenderGraph(definition.renderGraph);
                positionSlot = renderGraph.Require("position", 3);
                xSlot = renderGraph.Require("xAxis", 3);
                ySlot = renderGraph.Require("yAxis", 3);
                zSlot = renderGraph.Require("zAxis", 3);
                sizeSlot = renderGraph.Require("size", 3);
                colorSlot = renderGraph.Require("color", 4);
                var material = definition.metaballMaterial?.engineMaterial
                    ? new LiberaFxMetaballMaterialInstance(definition.metaballMaterial, proceduralResources, resolveGenerated) : null;
                projectors = new LiberaFxDecalProjectors(parent, definition.nodeId, material, definition.decalMaxAngle);
            }
            catch
            {
                Dispose();
                throw;
            }
        }

        internal int ActiveDecals => projectors?.ActiveDecals ?? 0;

        internal void Update(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            if (disposed || !parent) throw new ObjectDisposedException(nameof(LiberaFxCpuDecalRenderer));
            var result = host.CpuParticleCount(containerId, instanceId, definition.systemIdBytes, out var count);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Could not read CPU particle count for " + definition.nodeId + ": " + result);
            if (count > 65536)
                throw new InvalidOperationException("A CPU Decal Renderer draws at most 65536 decals.");
            var total = (int)count;
            projectors.Begin();
            // #146/#185: decals are scene objects, not per camera: placed while some camera's band draws them.
            if (total > 0 && LiberaFxDecalProjectors.Available && LiberaFxLodViews.DrawnAnywhere(definition.sort, parent))
            {
                LiberaFxLodViews.WarnDecalCameras(definition.viewDependent, definition.sort, parent); // #285
                var effectToWorld = host.EffectToHostMatrix();
                var drawMatrix = definition.drawRows != null
                    ? LiberaFxRenderScope.ReadDrawTransform(host, containerId == null, containerId, instanceId, definition.drawRows)
                    : Matrix4x4.identity;
                var customStride = renderGraph.CustomSlotCount;
                LiberaFxReusedArrays.Grow(ref renderParticles, total);
                LiberaFxReusedArrays.Grow(ref renderOutputs, checked(total * renderGraph.Stride));
                LiberaFxReusedArrays.Grow(ref renderCustom, checked(total * customStride));
                for (var first = 0; first < total; first += 256)
                {
                    var chunk = Math.Min(256, total - first);
                    result = host.CpuParticleReadRender(containerId, instanceId, definition.systemIdBytes, (uint)first,
                        renderParticles, first, chunk, renderCustom, (uint)customStride, out var written);
                    if (result != NativeResult.Ok || written != chunk)
                        throw new InvalidOperationException("Could not read CPU particle Render Graph inputs: " + result);
                }
                renderGraph.SetContext(drawMatrix, 1f);
                renderGraph.SetView(LiberaFxRenderViewFilter.EffectCamera(definition.sort.renderView, parent, definition.viewDependent, once: true), effectToWorld);
                renderGraph.SetHost(host, containerId, instanceId);
                renderGraph.Evaluate(renderParticles, total, renderCustom, customStride, renderOutputs);
                var stride = renderGraph.Stride;
                for (var index = 0; index < total; ++index)
                {
                    if (renderParticles[index].id == 0) continue; // not a live particle
                    var row = index * stride;
                    var color = row + colorSlot;
                    projectors.AddRow(Lanes(row + positionSlot), Lanes(row + xSlot), Lanes(row + ySlot), Lanes(row + zSlot), Lanes(row + sizeSlot),
                        new Color((float)renderOutputs[color], (float)renderOutputs[color + 1], (float)renderOutputs[color + 2], (float)renderOutputs[color + 3]),
                        effectToWorld);
                }
            }
            projectors.End();
        }

        private Vector3 Lanes(int at) => new Vector3((float)renderOutputs[at], (float)renderOutputs[at + 1], (float)renderOutputs[at + 2]);

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            projectors?.Dispose();
            renderGraph?.Dispose();
        }
    }
}
