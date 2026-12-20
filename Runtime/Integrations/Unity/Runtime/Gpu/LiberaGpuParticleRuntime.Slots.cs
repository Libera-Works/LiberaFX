using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // A GPU renderer under a Render Texture target (docs/design/post-process.md §1.2, #112, #132): never drawn into the
    // scene. A sprite with a Procedural or default material draws through LiberaFxRenderTargetSprites (PrepareSlotSprites,
    // LiberaGpuParticleRuntime.Sprite.cs); a model, a metaball or an Engine Material sprite draws with its own material
    // through LiberaFxRenderTargetMeshDraw: the slot pass asks for this camera's Render Graph and instances (or surface)
    // when it prepares the slot, then records the indirect draw into the slot texture. Ribbon renderers under a slot have
    // their own slot draws (LiberaGpuParticleRuntime.Topology.cs).
    public sealed partial class LiberaGpuParticleRuntime
    {
        LiberaFxRenderTargetMeshDraw slotRenderer;
        // What PrepareSlotRenderer left for an Engine Material sprite's record: the quad and its indirect arguments.
        LiberaGpuParticleResources.Presentation slotPresentation;

        internal void ConfigureRenderTarget(LiberaFxDrawSort sort)
        {
            RejectSelectedMutation();
            ReleaseRenderTarget();
            if (sort == null || string.IsNullOrEmpty(sort.slot) || !IsConfigured) return;
            if (gpuProgram.IsModel || gpuProgram.IsMetaball || spritePrepared?.engineMaterial)
                slotRenderer = new LiberaFxRenderTargetMeshDraw(sort, transform, PrepareSlotRenderer, RecordSlotRenderer, () => IsConfigured)
                    { gpuSystem = () => billboardSubmission };
            else
                slotSprites = new LiberaFxRenderTargetSprites(sort, transform, proceduralMaterial, true, PrepareSlotSprites)
                    { gpuSystem = () => billboardSubmission };
        }

        void ReleaseRenderTarget()
        {
            slotSprites?.Dispose();
            slotSprites = null;
            slotRenderer?.Dispose();
            slotRenderer = null;
            slotPresentation = null;
        }

        // This camera's Render Graph, then the model instances, the metaball surface or the sprite instances.
        bool PrepareSlotRenderer(Camera camera)
        {
            if (!IsConfigured || selectedFrame != null || billboardSubmission == null || !billboardSubmission.Accepts(camera)) return false;
            if (gpuProgram.IsModel ? modelMesh == null : gpuProgram.IsMetaball ? metaballSurface == null
                    : spriteKernel == null || spriteMaterial?.material == null || spriteAnimation?.partCount == 0)
                return false;
            var staged = billboardSubmission.TakeSlot(camera); // #336
            if (staged == LiberaGpuStagedState.Skipped) return false;
            var ready = staged == LiberaGpuStagedState.Ready;
            using (var consumer = resources.AcquireLegacyConsumer())
            {
                var state = consumer.Owner;
                if (!ready && !EvaluateRenderGraph(state, camera, elapsed, billboardSizeScale, effectToWorld, drawRows)) return false;
                if (gpuProgram.IsModel)
                {
                    if (!ready) DispatchModel(state);
                }
                else if (gpuProgram.IsMetaball)
                {
                    state.MarkSubmitted();
                    metaballSurface.Build(state.particles, renderOutputs, effectToWorld, state.ParticleBase);
                }
                else
                {
                    if (!ready) DispatchSprites(state, consumer.Draw, effectToWorld);
                    BindSpriteProperties(state);
                    slotPresentation = consumer.Draw;
                }
            }
            DrawCount++;
            return true;
        }

        void RecordSlotRenderer(CommandBuffer commands, LiberaFxRenderTargetMeshDraw draw)
        {
            if (gpuProgram.IsModel) RecordModel(commands, draw);
            else if (gpuProgram.IsMetaball) metaballSurface.Record(commands, draw);
            else if (slotPresentation != null)
            {
                var material = spriteMaterial.material;
                commands.DrawMeshInstancedIndirect(slotPresentation.quad, 0, draw.Blended(material), draw.Pass(material),
                    slotPresentation.args, 0, properties);
            }
        }
    }
}
