using System;
using UnityEngine;
using UnityEngine.Rendering;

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
    // In the shared simulation the models of several effects share one chain and one Mesh (#332, LiberaFxCpuSpriteBatches).
    // A Procedural Model, a model mesh the expansion cannot read, or a device without compute stays on the CPU path.
    internal sealed partial class LiberaFxCpuModelRenderer
    {
        private LiberaFxCpuSpriteGpu gpu;
        private LiberaFxCpuModelCopies copies;
        private LiberaFxCpuSpriteBatches.Member batchMember;
        private readonly double[] gpuProjection = new double[4];

        /// <summary>The route this model draws by: "expanded" (GPU chain, vertex expansion) or "cpu".</summary>
        internal string Route => movement != null || gpu != null && LiberaFxCpuSpriteGpu.Enabled ? "expanded" : "cpu";
        /// <summary>Why the model stays on the CPU path (null on the GPU chain).</summary>
        internal string CpuReason { get; private set; }
        /// <summary>The UV channel that carries the custom data on the expansion route (-1: none or the CPU path).</summary>
        internal int CustomDataChannel => gpu != null || movement != null ? copies.expansion.CustomChannel : -1;
        internal LiberaFxCpuModelExpansion Expansion => copies?.expansion;
        internal void ReachForDiagnostics(out double measured, out double reference) =>
            gpu.ReachForDiagnostics(ActiveParticles, out measured, out reference);

        private void CreateGpuRoute()
        {
            if (movement != null)
            {
                copies = new LiberaFxCpuModelCopies(mesh, true, movement);
                return;
            }
            if (definition.cpuSpriteGpu == null) { CpuReason = "the Render Graph has no GPU form"; return; }
            if (definition.proceduralModel != null) { CpuReason = "a Procedural Model draws on the CPU path"; return; }
            if (!SystemInfo.supportsComputeShaders) { CpuReason = "the device has no compute shaders"; return; }
            var unsupported = LiberaFxCpuModelExpansion.Unsupported(mesh, readsParameters);
            if (unsupported != null) { CpuReason = unsupported; return; }
            try
            {
                copies = NewCopies();
                gpu = new LiberaFxCpuSpriteGpu(definition.cpuSpriteGpu, null, false, definition.sortMode, definition.sortMethod,
                    definition.sortResolution, definition.sortBox, definition.sortBoxCenter, definition.sortBoxExtent, true, mesh.bounds,
                    definition.materialParameters, readsParameters);
                if (!readsParameters) LiberaFxMaterialParameters.WarnUnmarked(materials, "Model " + definition.nodeId); // #403
                if (copies.expansion.CustomChannel < 0)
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
            liveSubmissions.Clear();
            ActiveParticles = total;
            if (total == 0)
            {
                LiberaFxCpuSpriteBatches.Leave(batchMember);
                copies.Hide();
                return;
            }
            var program = definition.cpuSpriteGpu;
            var customStride = renderGraph.CustomSlotCount;
            ReadParticles(host, containerId, instanceId, total, customStride);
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
            if (renderOutputs.Length < renderGraph.Stride) renderOutputs = new double[renderGraph.Stride];
            renderGraph.SetContext(drawMatrix, definition.drawScale);
            renderGraph.SetView(camera, effectToWorld);
            renderGraph.SetHost(host, containerId, instanceId);
            renderGraph.Evaluate(renderParticles, 1, renderCustom, customStride, renderOutputs);
            firstLocal = LocalAt(0);
            worldMatrix = effectToWorld * firstLocal * meshToEffect;
            // Bounds (bounds.md): Fixed and Camera boxes come from the package (the submission resolves them); Auto is this
            // frame's position box grown by how far the drawn models reach past it (measured a frame or two late); else the
            // scene-wide box.
            var mode = definition.sort.mode;
            var positions = default(NativeCpuSpriteGpuBox);
            if ((mode == LiberaFxBoundsMode.Auto || mode == LiberaFxBoundsMode.Engine) &&
                program.positionSource != LiberaNative.LIBERA_CPU_SPRITE_GPU_POSITION_NONE)
                positions = gpu.PositionBox(renderParticles, total,
                    program.positionSource == LiberaNative.LIBERA_CPU_SPRITE_GPU_POSITION_DRAWN_PARTICLE ? effectToWorld * drawMatrix : effectToWorld);
            ReadDrivenInputs(host, containerId, instanceId);
            var clock = renderGraph.ClockOf(host, containerId, instanceId);
            var scope = new LiberaScopeShaderValues(host.FinishState, clock);
            var moving = Velocity(host, containerId, instanceId, total);
            gpu.Velocity = moving;
            gpu.PutElsewhere = host.PutElsewhere;
            // #573: a batch has no motion vectors. With temporal anti-aliasing or motion blur a camera asks for them in every frame, so then
            // nothing is batched here (#332): to be measured.
            if (moving == null && JoinsBatch())
            {
                var member = batchMember ??= new LiberaFxCpuSpriteBatches.Member { sprites = gpu, model = this, material = materials[0] };
                member.SetFrame(definition, parent, statistics, renderParticles, total, renderCustom, customStride, camera, view, gpuProjection,
                    drawMatrix, effectToWorld, tier, scope, (float)clock.age, ViewGroup, positions, -1);
                if (LiberaFxCpuSpriteBatches.Submit(member))
                {
                    copies.Hide(); // the batch draws it
                    return;
                }
            }
            else LiberaFxCpuSpriteBatches.Leave(batchMember);
            gpu.Draw(renderParticles, total, renderCustom, customStride, view, (float)clock.age, gpuProjection, drawMatrix, definition.drawScale, tier,
                scope, effectToWorld);
            gpu.Measure(total, positions, effectToWorld);
            var bounds = gpu.DrawBounds(positions, -1, effectToWorld);
            copies.expansion.Expand(gpu.Instances, total, bounds);
            if (moving != null)
            {
                moving.Submit(parent, definition.sort, mesh, materials, gpu.Instances, bounds, effectToWorld);
                moving.ViewGroup = ViewGroup;
            }
            copies.Show(this, effectToWorld, gpu.Instances, gpu.Parameters, ViewGroup);
            liveSubmissions.AddRange(copies.Submissions);
            statistics?.CpuModelGpuDraw(true);
        }

        // #332: Core says which draws may share (mayShareBatch). A model that is blended and sorted by depth stays alone, as in Unreal: a batch
        // sorts the particles of all its effects together, and overlapping effects would show that.
        private bool JoinsBatch()
        {
            if (!definition.mayShareBatch || !LiberaFxCpuSpriteBatches.Collecting || materials.Length == 0) return false;
            if (definition.sortMode == 0) return true;
            foreach (var material in materials)
                if (!material || material.renderQueue > (int)RenderQueue.AlphaTest) return false;
            return true;
        }

        internal LiberaFxCpuModelCopies NewCopies() => new LiberaFxCpuModelCopies(mesh, readsParameters);

        private const ulong KeyStart = 1469598103934665603UL;
        private static ulong Mix(ulong hash, int value) => (hash ^ (uint)value) * 1099511628211UL;
        private ulong chainKey, staticKey;

        // What a batch has once beside the Render Graph: the Mesh its copies are made of and how they are drawn.
        internal ulong ChainKey => chainKey != 0 ? chainKey : chainKey =
            Mix(Mix(Mix(KeyStart, mesh.GetHashCode()), materials.Length), (readsParameters ? 1 : 0) | (definition.castShadows ? 2 : 0) | (onEngineModel ? 4 : 0));

        // The materials, their textures and the values of this frame: models with one key look the same. A Procedural Material that reads the
        // local time has one time for a draw, so effects of other ages have another key (a sprite has the time of each particle, #300).
        internal ulong MaterialKey()
        {
            if (staticKey == 0)
            {
                staticKey = KeyStart;
                foreach (var material in materials) staticKey = Mix(staticKey, material ? material.GetHashCode() : 0);
                foreach (var texture in model.textures)
                    staticKey = Mix(Mix(Mix(staticKey, texture.slot), Shader.PropertyToID(texture.name)), texture.texture ? texture.texture.GetHashCode() : 0);
                for (var i = 0; i < generatedTextures.Length; ++i)
                    staticKey = Mix(Mix(Mix(staticKey, definition.generatedTextures[i].slot), Shader.PropertyToID(definition.generatedTextures[i].name)),
                        generatedTextures[i] ? generatedTextures[i].GetHashCode() : 0);
            }
            var key = staticKey;
            for (var input = 0; input < model.inputs.Length; ++input)
            {
                var item = model.inputs[input];
                if (item.materialParameter == null) continue;
                key = Mix(Mix(key, item.materialParameter.slot), Shader.PropertyToID(model.materialParameterPropertyNames[input]));
                var value = item.sourceNodeBytes == null ? DefaultInput(input) : drivenInputs[input];
                for (var lane = 0; lane < 4; ++lane) key = Mix(key, BitConverter.SingleToInt32Bits(value[lane]));
            }
            if (pixelMaterial == null) return key;
            var fragment = pixelMaterial.FragmentKey();
            key = Mix(Mix(key, (int)fragment), (int)(fragment >> 32));
            return pixelMaterial.ReadsTime ? Mix(key, BitConverter.SingleToInt32Bits(pixelMaterial.FragmentTime)) : key;
        }

        // This frame's values of the slot's material.
        internal void SetFrame(LiberaFxDrawPropertyState state, int slot)
        {
            SetDrivenInputs(state, slot);
            if (pixelMaterial != null) state.SetFragment(pixelMaterial);
        }

        internal Transform Parent => parent;

        private void DisposeGpuRoute()
        {
            copies?.Dispose();
            copies = null;
            gpu?.Dispose();
            gpu = null;
            movingBuffer?.Release();
            movingBuffer = null;
        }
    }
}
