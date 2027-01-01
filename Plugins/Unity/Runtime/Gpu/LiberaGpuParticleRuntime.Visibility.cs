using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #135 visibility skip of a GPU program's sprite, model or metaball card (docs/design/sort-order.md §4). Each
    // camera hook tests the box Unity culls the draw with against its frustum; once per step the Core tracker decides
    // whether the Render Graph and instance kernels run. A skipped card is still evaluated for a camera that sees it
    // (Unity evaluates per camera), so it never shows stale instances; the simulation always runs.
    internal sealed partial class LiberaGpuParticleRuntime
    {
        internal bool SkipUnseenDraws { get; set; } = true;
        readonly LiberaFxDrawVisibility drawVisibility = new LiberaFxDrawVisibility();
        bool seenSinceStep, buildRender = true;
        ulong visibilitySteps;

        // The cards are asked about once a step, and what the cameras of every frame since the last step saw is the answer.
        void BeginVisibilityStep() => drawVisibility.BeginFrame(++visibilitySteps, SkipUnseenDraws);

        public IReadOnlyList<LiberaFxDrawVisibility.Entry> InspectDrawVisibility() => drawVisibility.Inspect();
        public void GetDrawVisibility(out ulong builtFrames, out ulong skippedFrames, out uint skippingDraws) =>
            drawVisibility.Totals(out builtFrames, out skippedFrames, out skippingDraws);

        // Once per step, before the cameras of this frame draw.
        void DecideVisibility()
        {
            if (gpuProgram?.HasRenderGraph != true) return; // #562: no renderer, only its ribbons
            var kind = gpuProgram?.IsModel == true ? "gpuModel" : gpuProgram?.IsMetaball == true ? "gpuMetaball" : "gpuSprite";
            // Slot draws are drawn by Libera's own pass: always build.
            var seen = seenSinceStep || slotSprites != null || slotRenderer != null;
            // #236: nothing is built while no camera draws the card at its quality tier and LOD band.
            // Decals and lights are scene objects that follow LOD themselves (LiberaFxLodViews.DrawnAnywhere).
            MarkLodFade();
            if (gpuProgram?.LandsOnScene != true && !LiberaFxLodViews.Builds(drawSort, transform))
            {
                drawVisibility.MarkOff(1, kind, nodeId);
                buildRender = false;
                seenSinceStep = false;
                return;
            }
            buildRender = drawVisibility.Build(1, seen, kind, nodeId);
            seenSinceStep = false;
        }

        // #285: a material that reads LOD Fade keeps its draw in the transition window, also before its first draw.
        void MarkLodFade()
        {
            if (gpuProgram == null || gpuProgram.LandsOnScene) return;
            if (gpuProgram.IsModel)
            {
                if (modelMaterials != null)
                    foreach (var material in modelMaterials) LiberaFxLodFade.Mark(material, drawSort);
            }
            else LiberaFxLodFade.Mark(gpuProgram.IsMetaball ? metaballSurface?.Material : spriteMaterial?.material, drawSort);
        }

        // In the camera hook: false when this camera neither sees the draw nor needs it built.
        bool BuildForCamera(Camera camera, Vector3 emitterPosition)
        {
            var engineBounds = drawTransformConnected
                ? TransformBounds(new Bounds(Vector3.zero, boundsSize), effectToWorld * drawRows)
                : new Bounds(emitterPosition, boundsSize);
            var box = ReferenceEquals(drawSort, LiberaFxDrawSort.None) ? engineBounds
                : drawSort.TrueBounds(engineBounds, transform, effectToWorld, camera);
            var inView = LiberaFxDrawVisibility.InFrustum(camera, box);
            seenSinceStep |= inView;
            return buildRender || inView;
        }

        void ReleaseVisibility() => drawVisibility.Dispose();
    }
}
