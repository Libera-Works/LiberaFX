using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #526 (docs/design/post-process.md §3): what this effect asks for on the screen, as one camera sees it. An effect whose package has Output
    // Properties PostProcess.<module>.<parameter> registers with LiberaFxPostProcess, which asks once per camera.
    public sealed partial class LiberaFxEffect
    {
        // Called when the Game I/O ports of a new host have been read.
        private void UpdatePostProcessRegistration()
        {
            if (screenValuesPresent)
            {
                LiberaFxPostProcess.Register(this);
            }
        }

        /// <summary>#128: the root scope's Render View; what it asks for reaches only cameras that draw it.</summary>
        internal LiberaFxName RootRenderView => rootRenderScope?.RenderView ?? LiberaFxRenderViewFilter.Game;

        // #526: the package gives values for the engine's post process: Output Properties PostProcess.<module>.<parameter>.
        internal const string ScreenValuePrefix = "PostProcess.";
        private bool screenValuesPresent;
        private readonly NativePostProcessModule[] screenValues = new NativePostProcessModule[LiberaFxPostProcessValues.Modules];

        internal static bool GivesScreenValues(string port) => port != null && port.StartsWith(ScreenValuePrefix, StringComparison.Ordinal);

        // cameraToWorld: row-major, host convention; projection: the host projection, LiberaGpuParticleRuntime.HostProjection.
        internal void CollectScreenValues(double[] cameraToWorld, double[] projection, List<NativePostProcessModule> into)
        {
            var current = host;
            if (!screenValuesPresent || current == null || rootFinished || effectForced || !isActiveAndEnabled ||
                current.PostProcessModules(cameraToWorld, projection, screenValues, out var count) != NativeResult.Ok)
            {
                return;
            }
            for (var index = 0; index < count; ++index)
            {
                into.Add(screenValues[index]);
            }
        }

        private static NativeRadialBlurPoint[] radialBlurPoints = new NativeRadialBlurPoint[16];

        // #556: the places of the radial blur; arguments as above.
        internal void CollectRadialBlur(double[] cameraToWorld, double[] projection, List<NativeRadialBlurPoint> into)
        {
            var current = host;
            if (!screenValuesPresent || current == null || rootFinished || effectForced || !isActiveAndEnabled)
            {
                return;
            }
            var result = current.RadialBlurPoints(cameraToWorld, projection, radialBlurPoints, out var count);
            if (result == NativeResult.InsufficientWork)
            {
                radialBlurPoints = new NativeRadialBlurPoint[Mathf.NextPowerOfTwo((int)count)];
                result = current.RadialBlurPoints(cameraToWorld, projection, radialBlurPoints, out count);
            }
            for (var index = 0; result == NativeResult.Ok && index < count; ++index)
            {
                into.Add(radialBlurPoints[index]);
            }
        }

        // Once for the whole game, from the effect's second frame on: a Controller of the same scene has woken up by then.
        private void ReportMissingController()
        {
            if (screenValuesPresent && Application.isPlaying && SteppedSeconds > 0 && !LiberaFxGraphics.DrawsNothing)
            {
                LiberaFxPostProcessController.ReportMissing(this);
            }
        }
    }
}
