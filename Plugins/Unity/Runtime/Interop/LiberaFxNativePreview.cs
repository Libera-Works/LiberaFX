using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    // liberafx/Live.h: the clock of a preview, which says when the editor's time went back and the effect starts again. The
    // connection itself is liberafx_live_preview (Editor/Preview/LiberaFxLivePreviewNative.cs).
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativePreviewClock
    {
        public double lastEditorTime;
        public uint hasEditorTime, reserved;
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativePreviewStep
    {
        public uint structSize, needsRestart;
        public double stepDelta;
        public uint stepCount, reserved;
    }

    internal static unsafe class NativePreview
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_preview_time_step(ref NativePreviewClock clock, double targetTimeSeconds,
            double currentHostTimeSeconds, uint playing, ref NativePreviewStep step);

        internal static NativePreviewStep TimeStep(ref NativePreviewClock clock, double target, double current, bool playing)
        {
            var step = new NativePreviewStep { structSize = (uint)sizeof(NativePreviewStep) };
            var result = libera_preview_time_step(ref clock, target, current, playing ? 1u : 0u, ref step);
            if (result != NativeResult.Ok) throw new InvalidOperationException("The preview clock failed: " + result);
            return step;
        }

        static NativePreview()
        {
            if (sizeof(NativePreviewClock) != 16 || sizeof(NativePreviewStep) != 24)
                throw new InvalidOperationException("The preview clock is not the C layout.");
        }
    }
}
