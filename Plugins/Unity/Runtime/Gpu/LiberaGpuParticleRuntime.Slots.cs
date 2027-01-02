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
    internal sealed partial class LiberaGpuParticleRuntime
    {
        LiberaFxRenderTargetMeshDraw slotRenderer;
        // What PrepareSlotRenderer left for an Engine Material sprite's record: the quad and its indirect arguments.
        LiberaGpuParticleResources.Presentation slotPresentation;
        Mesh slotCopies; // and of a sprite or a model whose shader does not read our rows (LiberaGpuParticleRuntime.Copies.cs)

        internal void ConfigureRenderTarget(LiberaFxDrawSort sort)
        {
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
            slotCopies = null;
        }

        // This camera's Render Graph, then the model instances, the metaball surface or the sprite instances.
        bool PrepareSlotRenderer(Camera camera)
        {
            if (!IsConfigured || billboardSubmission == null || !billboardSubmission.Accepts(camera)) return false;
            if (gpuProgram.IsModel ? modelMesh == null : gpuProgram.IsMetaball ? metaballSurface == null
                    : spriteInstances == null || spriteMaterial?.material == null || spriteAnimation?.partCount == 0)
                return false;
            var staged = billboardSubmission.TakeSlot(camera); // #336
            if (staged == LiberaGpuStagedState.Skipped) return false;
            var ready = staged == LiberaGpuStagedState.Ready;
            using (var consumer = resources.AcquireConsumer())
            {
                var state = consumer.Owner;
                if (gpuProgram.IsModel)
                {
                    if (!ready && !DispatchModel(state, camera)) return false;
                    slotCopies = ModelIsEmpty ? null : ModelCopies();
                }
                else if (gpuProgram.IsMetaball)
                {
                    if (!EvaluateRenderGraph(state, camera)) return false;
                    state.MarkSubmitted();
                    metaballSurface.Build(state.particles, program.particleLayout, work.Rows, effectToWorld, state.ParticleBase);
                }
                else
                {
                    if (!ready && !DispatchSprites(state, consumer.Draw, camera)) return false;
                    BindSpriteProperties(state);
                    slotPresentation = consumer.Draw;
                    if (!spriteMaterial.ReadsInstances &&
                        (slotCopies = Copies(slotPresentation.quad, spriteInstances, SpriteInstanceCount, spriteMaterial.material)) == null) return false;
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
                if (slotCopies) commands.DrawMesh(slotCopies, Matrix4x4.identity, draw.Blended(material), 0, draw.Pass(material), properties);
                else commands.DrawMeshInstancedIndirect(slotPresentation.quad, 0, draw.Blended(material), draw.Pass(material),
                    slotPresentation.args, 0, properties);
            }
        }
    }
}
