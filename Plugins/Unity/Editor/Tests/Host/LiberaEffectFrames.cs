namespace LiberaFx.Unity.Editor
{
    // #574: frames of one effect outside Play Mode, where Unity calls no LateUpdate. The game hears its events with a frame, never
    // inside the call that caused them.
    internal static class LiberaEffectFrames
    {
        /// <summary>One frame that ends <paramref name="time"/> seconds after the start, by the clock before the Time Scale.</summary>
        internal static NativeResult To(LiberaFxEffect effect, double time) => effect.StepAlone(time - effect.SteppedSeconds);

        /// <summary>A frame in which no time passes: it tells what waits.</summary>
        internal static NativeResult Now(LiberaFxEffect effect) => effect.StepAlone(0);
    }
}
