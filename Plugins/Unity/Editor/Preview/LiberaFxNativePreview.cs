using System;

namespace LiberaFx.Unity.Editor
{
    /// <summary>When the previewed effect steps: Core's clock, which follows the editor's times and nothing else.</summary>
    internal sealed class NativePreviewClock : IDisposable
    {
        private ulong handle;

        internal NativePreviewClock() => Check(LiberaNative.libera_preview_clock_create(out handle));

        internal void SetTime(double seconds) => Check(LiberaNative.libera_preview_clock_set_time(handle, seconds));

        /// <summary>LIBERA_PREVIEW_CLOCK_STEP by delta, _RESTART (then ask again with time 0) or _DONE for this frame of the editor.</summary>
        internal uint Next(double effectTime, int steps, double milliseconds, out double delta)
        {
            Check(LiberaNative.libera_preview_clock_next(handle, effectTime, (uint)steps, milliseconds, out var order, out delta));
            return order;
        }

        internal bool IsBehind(double effectTime)
        {
            Check(LiberaNative.libera_preview_clock_is_behind(handle, effectTime, out var behind));
            return behind != 0;
        }

        public void Dispose()
        {
            if (handle != 0) LiberaNative.libera_preview_clock_release(handle);
            handle = 0;
        }

        private static void Check(NativeResult result)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException("The preview clock failed: " + result);
        }
    }
}
