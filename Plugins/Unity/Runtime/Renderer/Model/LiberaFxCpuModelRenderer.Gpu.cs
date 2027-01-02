using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #285 stage 2 (docs/design/render-graph-compute.md §1.1): a CPU Model Renderer with a GPU program draws through the
    // GPU chain. The live CPU particles are packed by Core and uploaded with the CPU evaluator's view, projection and draw
    // context; the shared Render Graph interpreter, the sort and the model-instances kernel run on the GPU
    // (LiberaFxCpuSpriteGpu in its model mode), and the instances reach the screen by one of two routes:
    // - BatchRendererGroup, when the project keeps the BRG shader variants (not built yet: the expansion route stands in);
    // - vertex expansion (LiberaFxCpuModelExpansion): the model's copies in one Mesh, drawn with the model's own materials
    //   as they are. The per-instance colour reaches the material as custom data in the last free UV channel, 4 values
    //   as they are (never in vertex colour: it often carries packed data a multiply would destroy).
    // A Procedural Model, a model mesh the expansion cannot read, or a device without compute stays on the CPU path.
    internal sealed partial class LiberaFxCpuModelRenderer
    {
        private LiberaFxCpuSpriteGpu gpu;
        private LiberaFxCpuModelExpansion expansion;
        private LiberaFxRenderSubmission[] gpuSubmissions = Array.Empty<LiberaFxRenderSubmission>();
        private LiberaFxDrawPropertyState[] gpuStates = Array.Empty<LiberaFxDrawPropertyState>();
        private Mesh gpuMesh;
        private readonly double[] gpuProjection = new double[4];

        /// <summary>The route this model draws by: "expanded" (GPU chain, vertex expansion) or "cpu".</summary>
        internal string Route => movement != null || gpu != null && LiberaFxCpuSpriteGpu.Enabled ? "expanded" : "cpu";
        /// <summary>Why the model stays on the CPU path (null on the GPU chain).</summary>
        internal string CpuReason { get; private set; }
        /// <summary>The UV channel that carries the custom data on the expansion route (-1: none or the CPU path).</summary>
        internal int CustomDataChannel => gpu != null || movement != null ? expansion.CustomChannel : -1;
        internal LiberaFxCpuModelExpansion Expansion => expansion;
        internal void ReachForDiagnostics(out double measured, out double reference) =>
            gpu.ReachForDiagnostics(ActiveParticles, out measured, out reference);

        private void CreateGpuRoute()
        {
            if (movement != null)
            {
                expansion = new LiberaFxCpuModelExpansion(mesh, true, movement);
                return;
            }
            if (definition.cpuSpriteGpu == null) { CpuReason = "the Render Graph has no GPU form"; return; }
            if (definition.proceduralModel != null) { CpuReason = "a Procedural Model draws on the CPU path"; return; }
            if (!SystemInfo.supportsComputeShaders) { CpuReason = "the device has no compute shaders"; return; }
            var unsupported = LiberaFxCpuModelExpansion.Unsupported(mesh, readsParameters);
            if (unsupported != null) { CpuReason = unsupported; return; }
            try
            {
                expansion = new LiberaFxCpuModelExpansion(mesh, readsParameters);
                gpu = new LiberaFxCpuSpriteGpu(definition.cpuSpriteGpu, null, false, definition.sortMode, definition.sortMethod,
                    definition.sortResolution, definition.sortBox, definition.sortBoxCenter, definition.sortBoxExtent, true, mesh.bounds,
                    definition.materialParameters, readsParameters);
                if (!readsParameters) LiberaFxMaterialParameters.WarnUnmarked(materials, "Model " + definition.nodeId); // #403
                if (expansion.CustomChannel < 0)
                    Debug.LogWarning("LiberaFX: CPU model " + definition.nodeId +
                        " uses all eight UV channels: its custom data (the Render Graph colour) has no channel on the expansion route.");
            }
            catch (Exception exception) when (exception is InvalidOperationException || exception is NotSupportedException)
            {
                Debug.LogWarning("LiberaFX: CPU model " + definition.nodeId + " stays on the CPU path: " + exception.Message);
                CpuReason = exception.Message;
                DisposeGpuRoute();
            }
        }

        private void UpdateOnGpu(NativeInstance.NativeSpawnableHostBase host, byte[] containerId, ulong instanceId, int total,
            Matrix4x4 effectToWorld, Matrix4x4 meshToEffect, Matrix4x4 drawMatrix)
        {
            // The CPU path's per-particle submissions are not used here.
            for (var index = 0; index < pool.Count; ++index)
                foreach (var submission in pool[index]) submission.enabled = false;
            var program = definition.cpuSpriteGpu;
            var customStride = renderGraph.CustomSlotCount;
            if (total > 0) ReadParticles(host, containerId, instanceId, total, customStride);
            // #285: the camera this copy is built for, when the card is split per camera; else the Render View's (#128).
            var own = LiberaFxLodViews.BuildCamera(definition.sort, parent);
            var camera = own ? own : LiberaFxRenderViewFilter.EffectCamera(definition.sort.renderView, parent, definition.viewDependent,
                    once: !string.IsNullOrEmpty(definition.sort.slot));
            var view = LiberaGpuParticleRuntime.RenderView(camera, effectToWorld);
            LiberaGpuParticleRuntime.RenderProjection(camera, effectToWorld, gpuProjection);
            var quality = host.HostQuality;
            var tier = quality.Availability == HostQualityAvailability.Known ? (int)quality.Tier + 1 : 0;
            gpu.MeshToEffect = meshToEffect;
            // Inspection (Direct Draw model cards, tests): the first particle's placement, evaluated alone on the CPU.
            if (total > 0)
            {
                if (renderOutputs.Length < renderGraph.Stride) renderOutputs = new double[renderGraph.Stride];
                renderGraph.SetContext(drawMatrix, definition.drawScale);
                renderGraph.SetView(camera, effectToWorld);
                renderGraph.SetHost(host, containerId, instanceId);
                renderGraph.Evaluate(renderParticles, 1, renderCustom, customStride, renderOutputs);
                var scale = Vector3At(scaleSlot);
                firstLocal = new Matrix4x4(Vector3At(xSlot) * scale.x, Vector3At(ySlot) * scale.y, Vector3At(zSlot) * scale.z,
                    Vector3At(positionSlot));
                firstLocal.m33 = 1;
                worldMatrix = effectToWorld * firstLocal * meshToEffect;
            }
            var moving = Velocity(host, containerId, instanceId, total);
            gpu.Velocity = moving;
            gpu.PutElsewhere = host.PutElsewhere;
            if (total > 0)
            {
                var clock = renderGraph.ClockOf(host, containerId, instanceId);
                gpu.Draw(renderParticles, total, renderCustom, customStride, view, (float)clock.age,
                    gpuProjection, drawMatrix, definition.drawScale, tier, new LiberaScopeShaderValues(host.FinishState, clock), effectToWorld);
            }
            // Bounds (bounds.md): Fixed and Camera boxes come from the package (the submission resolves them); Auto is this
            // frame's position box grown by how far the drawn models reach past it (measured a frame or two late); else the
            // scene-wide box.
            var mode = definition.sort.mode;
            var measure = total > 0 && (mode == LiberaFxBoundsMode.Auto || mode == LiberaFxBoundsMode.Engine) &&
                program.positionSource != LiberaNative.LIBERA_CPU_SPRITE_GPU_POSITION_NONE;
            Bounds bounds;
            var positions = default(NativeCpuSpriteGpuBox);
            if (measure)
            {
                var toWorld = program.positionSource == LiberaNative.LIBERA_CPU_SPRITE_GPU_POSITION_DRAWN_PARTICLE ? effectToWorld * drawMatrix : effectToWorld;
                positions = gpu.PositionBox(renderParticles, total, toWorld);
                gpu.Measure(total, positions, effectToWorld);
            }
            if (measure && positions.valid != 0 && gpu.ReachMargin(-1, out var margin))
            {
                bounds = new Bounds();
                unsafe
                {
                    bounds.SetMinMax(
                        new Vector3((float)(positions.min[0] - margin), (float)(positions.min[1] - margin), (float)(positions.min[2] - margin)),
                        new Vector3((float)(positions.max[0] + margin), (float)(positions.max[1] + margin), (float)(positions.max[2] + margin)));
                }
            }
            else
            {
                var extent = 1.0e5f * LiberaFxDrawSort.UnitsPerMetre(effectToWorld);
                bounds = new Bounds(Vector3.zero, 2 * new Vector3(extent, extent, extent));
            }
            expansion.Expand(gpu.Instances, total, bounds);
            if (moving != null)
            {
                moving.Submit(parent, definition.sort, mesh, materials, gpu.Instances, bounds, effectToWorld);
                moving.ViewGroup = viewGroup;
            }
            ReadDrivenInputs(host, containerId, instanceId);
            AcquireGpuSubmissions();
            liveSubmissions.Clear();
            for (var slot = 0; slot < gpuSubmissions.Length; ++slot)
            {
                var submission = gpuSubmissions[slot];
                SetDrivenInputs(gpuStates[slot], slot);
                if (gpu.Parameters != null)
                {
                    gpuStates[slot].SetBuffer(LiberaFxMaterialParameters.BufferId, gpu.Parameters.Buffer);
                    gpuStates[slot].SetVector(LiberaFxMaterialParameters.LayoutId, gpu.Parameters.Layout(true));
                    gpuStates[slot].SetBuffer(LiberaFxMaterialParameters.ModelInstancesId, gpu.Instances); // #403
                }
                if (pixelMaterial != null) gpuStates[slot].SetFragment(pixelMaterial);
                submission.layer = parent.gameObject.layer;
                submission.SetMatrix(Matrix4x4.identity); // the copies are in Unity world; worldBounds = the Mesh box
                submission.effectToWorld = effectToWorld;
                submission.enabled = total > 0;
                submission.viewGroup = viewGroup;
                if (total > 0) liveSubmissions.Add(submission);
            }
            if (total > 0) statistics?.CpuModelGpuDraw(true);
            ActiveParticles = total;
        }

        // One submission per material slot over the expanded Mesh (made again when the Mesh grew).
        private void AcquireGpuSubmissions()
        {
            if (gpuMesh == expansion.Mesh && gpuSubmissions.Length == materials.Length) return;
            ReleaseGpuSubmissions(true);
            gpuMesh = expansion.Mesh;
            var slots = Math.Min(materials.Length, expansion.SubmeshCount);
            gpuSubmissions = new LiberaFxRenderSubmission[slots];
            gpuStates = new LiberaFxDrawPropertyState[slots];
            for (var slot = 0; slot < slots; ++slot)
            {
                var state = new LiberaFxDrawPropertyState(6 + model.inputs.Length + model.textures.Length + generatedTextures.Length);
                foreach (var texture in model.textures)
                    if (texture.slot == slot) state.SetTexture(Shader.PropertyToID(texture.name), texture.texture);
                for (var i = 0; i < generatedTextures.Length; ++i)
                    if (definition.generatedTextures[i].slot == slot)
                        state.SetTexture(Shader.PropertyToID(definition.generatedTextures[i].name), generatedTextures[i]);
                for (var input = 0; input < model.inputs.Length; ++input)
                {
                    var parameter = model.inputs[input].materialParameter;
                    if (parameter == null || parameter.slot != slot) continue;
                    var lanes = model.inputs[input].defaults ?? Array.Empty<double>();
                    var id = Shader.PropertyToID(model.materialParameterPropertyNames[input]);
                    if (parameter.kind == "scalar") state.SetFloat(id, lanes.Length > 0 ? ToFloat(lanes[0]) : 0);
                    else state.SetVector(id, new Vector4(Lane(lanes, 0), Lane(lanes, 1), Lane(lanes, 2), Lane(lanes, 3)));
                }
                if (onEngineModel) state.SetFloat(EngineModelId, LiberaFxProceduralResource.EngineModel(mesh));
                var submission = new LiberaFxRenderSubmission(state, statistics)
                    { owner = parent, useMeshRendererLighting = true, castShadows = definition.castShadows, sort = definition.sort };
                submission.Configure(gpuMesh, materials[slot], slot, parent.gameObject.layer, statistics);
                submission.expandedFrom = expansion.Source;
                gpuSubmissions[slot] = submission;
                gpuStates[slot] = state;
            }
        }

        private void ReleaseGpuSubmissions(bool dispose = false)
        {
            foreach (var submission in gpuSubmissions)
            {
                if (dispose) submission.Dispose();
                else submission.enabled = false;
            }
            if (!dispose) return;
            gpuSubmissions = Array.Empty<LiberaFxRenderSubmission>();
            gpuStates = Array.Empty<LiberaFxDrawPropertyState>();
            gpuMesh = null;
        }

        private void DisposeGpuRoute()
        {
            ReleaseGpuSubmissions(true);
            gpu?.Dispose();
            gpu = null;
            expansion?.Dispose();
            expansion = null;
            movingBuffer?.Release();
            movingBuffer = null;
        }
    }
}
