using System;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxEffect
    {
        // #147 (docs/design/time-determinism.md, "Fixed step"): a fixed-step effect's GPU programs run once per step of
        // the advance with the inputs Core recorded after that step (LiberaFxRenderScope.RunSteps).
        private LiberaFxPreparedScope rootDefinition;
        private bool? renderInterpolation;

        /// <summary>#250: a fixed-step effect draws between its last two steps (one step behind, no stutter); false draws
        /// the last step. The simulation is the same either way. Null (the default) keeps the runtime's default.</summary>
        public bool? RenderInterpolation
        {
            get => renderInterpolation;
            set
            {
                if (WrongThread(nameof(RenderInterpolation))) return;
                if (host != null && value is bool on && host.SetRenderInterpolation(on) != NativeResult.Ok)
                    throw new InvalidOperationException("The render interpolation could not be changed.");
                renderInterpolation = value;
            }
        }

        /// <summary>#250: the fraction between the last two steps this frame draws: 0 to &lt; 1 while it interpolates,
        /// else 1.</summary>
        public double RenderBlend => host != null && host.GetRenderBlend(out var blend) == NativeResult.Ok ? blend : 1;

        private void ApplyRenderInterpolation(NativeSpawnableHost current)
        {
            if (renderInterpolation is bool on) NativeInstance.Check(current.SetRenderInterpolation(on));
        }
    }
}
