using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #112 Post Process (docs/design/post-process.md): this effect's Post Process Screens for one drawing camera.
    // The package lowers each Screen to Game I/O ports named __LFX_POST_PROCESS.<n>.*; an effect with such ports
    // registers with LiberaFxPostProcess, which merges every effect's entries once per camera.
    public sealed partial class LiberaFxEffect
    {
        internal const string PostProcessPortPrefix = "__LFX_POST_PROCESS.";
        private bool postProcessPresent;
        private readonly NativePostProcessEntry[] postProcessEntries = new NativePostProcessEntry[16];

        // Called when the Game I/O ports of a new host have been read.
        private void UpdatePostProcessRegistration()
        {
            if (postProcessPresent || screenValuesPresent)
            {
                LiberaFxPostProcess.Register(this);
            }
        }

        /// <summary>#128: the root scope's Render View; Screens merge only into cameras that draw it.</summary>
        internal string RootRenderView => rootRenderScope?.RenderView ?? LiberaFxRenderViewFilter.Game;

        // Appends this effect's Screens as seen by the camera (cameraToWorld: row-major, host convention; projection:
        // the host projection, LiberaGpuParticleRuntime.HostProjection).
        internal bool CollectPostProcess(double[] cameraToWorld, double[] projection, List<NativePostProcessEntry> into)
        {
            var current = host;
            if (!postProcessPresent || current == null || rootFinished || effectForced || !isActiveAndEnabled)
            {
                return false;
            }
            if (current.PostProcessEntries(cameraToWorld, projection, postProcessEntries, out var count) != NativeResult.Ok)
            {
                return false;
            }
            for (var index = 0; index < count && index < postProcessEntries.Length; ++index)
            {
                into.Add(postProcessEntries[index]);
            }
            return count != 0;
        }

        // #526: the package gives values for the engine's post process: Output Properties PostProcess.<module>.<parameter>.
        internal const string ScreenValuePrefix = "PostProcess.";
        private bool screenValuesPresent;
        private readonly NativePostProcessModule[] screenValues = new NativePostProcessModule[LiberaFxPostProcessValues.Modules];

        internal static bool GivesScreenValues(string port) => port != null && port.StartsWith(ScreenValuePrefix, StringComparison.Ordinal);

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

        // Once for the whole game, from the effect's second frame on: a Controller of the same scene has woken up by then.
        private void ReportMissingController()
        {
            if (screenValuesPresent && realElapsed > 0 && Application.isPlaying)
            {
                LiberaFxPostProcessController.ReportMissing(this);
            }
        }
    }
}
