using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // A CPU Model Renderer: the bound model drawn at every live particle, placed by the Render Graph
    // (position, xAxis, yAxis, zAxis, scale) and tinted by its color. One submission per particle and
    // material slot; opaque submissions of equal tint share instanced draws.
    internal sealed class LiberaFxCpuModelRenderer : IDisposable
    {
        private readonly LiberaFxPreparedCpuParticleRenderer definition;
        private readonly LiberaFxPreparedRenderNode model;
        private readonly Transform parent;
        private readonly LiberaFxRenderStatisticsCounter statistics;
        private readonly LiberaFxRenderGraph renderGraph;
        private readonly int positionSlot, xSlot, ySlot, zSlot, scaleSlot, colorSlot;
        private readonly int[] tintPropertyIds;
        private readonly List<LiberaFxRenderSubmission[]> pool = new List<LiberaFxRenderSubmission[]>();
        private readonly List<LiberaFxDrawPropertyState[]> states = new List<LiberaFxDrawPropertyState[]>();
        private NativeRenderParticle[] renderParticles = Array.Empty<NativeRenderParticle>();
        private double[] renderCustom = Array.Empty<double>(), renderOutputs = Array.Empty<double>();
        private bool disposed;

        internal LiberaFxCpuModelRenderer(Transform parent, LiberaFxPreparedCpuParticleRenderer definition,
            LiberaFxRenderStatisticsCounter statistics)
        {
            this.parent = parent;
            this.definition = definition;
            this.statistics = statistics;
            model = definition.model;
            renderGraph = new LiberaFxRenderGraph(definition.renderGraph);
            positionSlot = renderGraph.Require("position", 3);
            xSlot = renderGraph.Require("xAxis", 3);
            ySlot = renderGraph.Require("yAxis", 3);
            zSlot = renderGraph.Require("zAxis", 3);
            scaleSlot = renderGraph.Require("scale", 3);
            colorSlot = renderGraph.Require("color", 4);
            tintPropertyIds = new int[model.materials.Length];
            for (var slot = 0; slot < tintPropertyIds.Length; ++slot)
                tintPropertyIds[slot] = Shader.PropertyToID(model.tintPropertyNames[slot]);
        }

        internal int ActiveParticles { get; private set; }

        internal void Update(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId)
        {
            if (disposed || !parent) throw new ObjectDisposedException(nameof(LiberaFxCpuModelRenderer));
            var result = host.CpuParticleCount(containerId, instanceId, definition.nodeIdBytes, out var count);
            if (result != NativeResult.Ok)
                throw new InvalidOperationException("Could not read CPU particle count for " + definition.nodeId + ": " + result);
            if (count > 1000000)
                throw new InvalidOperationException("CPU particle count exceeds the native system capacity limit.");
            var total = (int)count;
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
            if (total > 0)
            {
                var customStride = renderGraph.CustomSlotCount;
                if (renderParticles.Length < total)
                {
                    renderParticles = new NativeRenderParticle[total];
                    renderOutputs = new double[checked(total * renderGraph.Stride)];
                }
                if (renderCustom.Length < total * customStride) renderCustom = new double[checked(total * customStride)];
                for (var first = 0; first < total; first += 256)
                {
                    var chunk = Math.Min(256, total - first);
                    result = host.CpuParticleReadRender(containerId, instanceId, definition.nodeIdBytes, (uint)first,
                        renderParticles, first, chunk, renderCustom, (uint)customStride, out var written);
                    if (result != NativeResult.Ok || written != chunk)
                        throw new InvalidOperationException("Could not read CPU particle Render Graph inputs: " + result);
                }
                renderGraph.SetContext(drawMatrix, definition.drawScale);
                renderGraph.SetView(LiberaGpuParticleRuntime.RenderView(Camera.main, effectToWorld));
                renderGraph.Evaluate(renderParticles, total, renderCustom, customStride, renderOutputs);
            }
            var stride = renderGraph.Stride;
            for (var index = 0; index < total; ++index)
            {
                if (renderParticles[index].id == 0)
                    throw new InvalidOperationException("Could not read a live CPU particle snapshot.");
                var row = index * stride;
                var scale = Vector3At(row + scaleSlot);
                var local = new Matrix4x4(Vector3At(row + xSlot) * scale.x, Vector3At(row + ySlot) * scale.y,
                    Vector3At(row + zSlot) * scale.z, Vector3At(row + positionSlot));
                local.m33 = 1;
                var tint = new Vector4(ToFloat(renderOutputs[row + colorSlot]), ToFloat(renderOutputs[row + colorSlot + 1]),
                    ToFloat(renderOutputs[row + colorSlot + 2]), ToFloat(renderOutputs[row + colorSlot + 3]));
                var submissions = Acquire(index);
                for (var slot = 0; slot < submissions.Length; ++slot)
                {
                    states[index][slot].SetVector(tintPropertyIds[slot], tint);
                    submissions[slot].layer = parent.gameObject.layer;
                    submissions[slot].SetMatrix(effectToWorld * local);
                    submissions[slot].enabled = true;
                }
            }
            for (var index = total; index < pool.Count; ++index)
                foreach (var submission in pool[index]) submission.enabled = false;
            ActiveParticles = total;
        }

        // The submissions of the index-th particle, created with the model's static textures and parameters.
        private LiberaFxRenderSubmission[] Acquire(int index)
        {
            while (pool.Count <= index)
            {
                var slots = model.materials.Length;
                var submissions = new LiberaFxRenderSubmission[slots];
                var slotStates = new LiberaFxDrawPropertyState[slots];
                for (var slot = 0; slot < slots; ++slot)
                {
                    var state = new LiberaFxDrawPropertyState(2 + model.inputs.Length + model.textures.Length);
                    foreach (var texture in model.textures)
                        if (texture.slot == slot) state.SetTexture(Shader.PropertyToID(texture.name), texture.texture);
                    for (var input = 0; input < model.inputs.Length; ++input)
                    {
                        var parameter = model.inputs[input].materialParameter;
                        if (parameter == null || parameter.slot != slot) continue;
                        var lanes = model.inputs[input].defaults ?? Array.Empty<double>();
                        var id = Shader.PropertyToID(model.materialParameterPropertyNames[input]);
                        if (parameter.kind == "scalar") state.SetFloat(id, lanes.Length > 0 ? ToFloat(lanes[0]) : 0);
                        else state.SetVector(id, new Vector4(Lane(lanes, 0), Lane(lanes, 1), Lane(lanes, 2), Lane(lanes, 3)));
                    }
                    var submission = new LiberaFxRenderSubmission(state, statistics) { owner = parent, useMeshRendererLighting = true };
                    submission.Configure(model.mesh, model.materials[slot], slot, parent.gameObject.layer, statistics);
                    submissions[slot] = submission;
                    slotStates[slot] = state;
                }
                pool.Add(submissions);
                states.Add(slotStates);
            }
            return pool[index];
        }

        private static float Lane(double[] lanes, int lane) => lanes.Length > lane ? ToFloat(lanes[lane]) : 0;

        private Vector4 Vector3At(int offset) =>
            new Vector4(ToFloat(renderOutputs[offset]), ToFloat(renderOutputs[offset + 1]), ToFloat(renderOutputs[offset + 2]), 0);

        private static float ToFloat(double value)
        {
            if (double.IsNaN(value) || double.IsInfinity(value) || value < -float.MaxValue || value > float.MaxValue)
                throw new InvalidOperationException("CPU model snapshot cannot be represented as finite Unity floats.");
            return (float)value;
        }

        public void Dispose()
        {
            if (disposed) return;
            disposed = true;
            foreach (var submissions in pool)
                foreach (var submission in submissions) submission.Dispose();
            pool.Clear();
            renderGraph?.Dispose();
        }
    }
}
