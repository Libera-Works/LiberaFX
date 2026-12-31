using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity.Editor
{
    internal static unsafe class NativePreview
    {
        internal static NativePreviewStep TimeStep(ref NativePreviewClock clock, double target, double current, bool playing)
        {
            var step = new NativePreviewStep { structSize = (uint)sizeof(NativePreviewStep) };
            var result = LiberaNative.libera_preview_time_step(ref clock, target, current, playing ? 1u : 0u, ref step);
            if (result != NativeResult.Ok) throw new InvalidOperationException("The preview clock failed: " + result);
            return step;
        }
    }
}
