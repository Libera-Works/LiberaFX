using UnityEngine;

namespace LiberaFx.Unity
{
    // #336: the sprite's or model's work before its draw, in stages with the other systems of a camera (LiberaGpuDrawStages).
    public sealed partial class LiberaGpuParticleRuntime
    {
        // Whether this camera draws the particles at all: LOD per view (#146/#185), and in view or built anyway (#135).
        bool DrawsParticles(Camera camera, Vector3 emitterPosition) =>
            LiberaFxLodViews.Draws(camera, drawSort, transform) && BuildForCamera(camera, emitterPosition);

        LiberaGpuStagedState ILiberaGpuStagedDraw.EvaluateStage(Camera camera, Vector3 emitterPosition, bool slot)
        {
            if (selectedFrame != null || !IsConfigured || gpuProgram.IsDecal || gpuProgram.IsMetaball ||
                (slotSprites != null || slotRenderer != null) != slot || spriteAnimation?.partCount == 0 ||
                (gpuProgram.IsModel ? modelMesh == null : spriteKernel == null || slotSprites == null && spriteMaterial?.material == null))
                return LiberaGpuStagedState.Alone;
            // A slot has asked for its LOD already, and draws whether or not the particles are in view.
            if (!slot && !DrawsParticles(camera, emitterPosition)) return LiberaGpuStagedState.Skipped;
            using var consumer = resources.AcquireLegacyConsumer();
            return EvaluateRenderGraph(consumer.Owner, camera, elapsed, billboardSizeScale, effectToWorld, drawRows)
                ? LiberaGpuStagedState.Ready
                : LiberaGpuStagedState.Skipped;
        }

        void ILiberaGpuStagedDraw.SortStage()
        {
            using var consumer = resources.AcquireLegacyConsumer();
            DispatchSort(consumer.Owner);
        }

        void ILiberaGpuStagedDraw.InstanceStage()
        {
            using var consumer = resources.AcquireLegacyConsumer();
            if (gpuProgram.IsModel) DispatchModel(consumer.Owner, true);
            else DispatchSprites(consumer.Owner, consumer.Draw, effectToWorld, true);
        }
    }
}
