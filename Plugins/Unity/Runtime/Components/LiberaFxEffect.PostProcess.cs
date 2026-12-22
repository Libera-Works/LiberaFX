using System.Collections.Generic;

namespace LiberaFx.Unity
{
    // #112 Post Process (docs/design/post-process.md): this effect's Post Process Screens for one drawing camera.
    // The package lowers each Screen to Game I/O ports named __LFX_POST_PROCESS.<n>.*; an effect with such ports
    // registers with LiberaFxPostProcess, which merges every effect's entries once per camera.
    public sealed partial class LiberaFxSpawnableComponent
    {
        internal const string PostProcessPortPrefix = "__LFX_POST_PROCESS.";
        private bool postProcessPresent;
        private readonly NativePostProcessEntry[] postProcessEntries = new NativePostProcessEntry[16];

        // Called when the Game I/O ports of a new host have been read.
        private void UpdatePostProcessRegistration()
        {
            if (postProcessPresent)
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
    }
}
