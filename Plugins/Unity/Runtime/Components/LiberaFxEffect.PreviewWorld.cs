using System;
using System.Collections.Generic;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxEffect
    {
        // #179 one step of a manual preview instance inside a LiberaFxPreviewWorld frame. Shared: the instance publishes
        // its frame inputs and joins the world's frame (time, delta). Alone: it cannot share (a debugger is attached),
        // so it advances on its own. Done: nothing to step, or the step failed (result).
        internal enum PreviewStep { Done, Shared, Alone }

        internal PreviewStep BeginPreviewStep(double time, out double delta, out NativeResult result)
        {
            UnityInstanceSession.RequireMainThread();
            delta = 0;
            result = NativeResult.Ok;
            if (scriptActionDepth != 0) { result = NativeResult.Busy; return PreviewStep.Done; }
            if (!manualPreviewTime || host == null || debugging || sourceInitialAdvancePending)
            {
                result = NativeResult.NotReady;
                return PreviewStep.Done;
            }
            if (double.IsNaN(time) || double.IsInfinity(time) || time < realElapsed)
            {
                result = NativeResult.InvalidArgument;
                return PreviewStep.Done;
            }
            if (rootFinished) DeliverAfterFinish(host); // a handler may have started the effect again
            else if (time != realElapsed) return ShareStep(time, out delta, out result);
            return PreviewStep.Done;
        }

        private PreviewStep ShareStep(double time, out double delta, out NativeResult result)
        {
            delta = 0;
            result = NativeResult.Ok;
            if (!SharedFrameIsCurrent(host) ||
                PreparedNative.libera_spawnable_host_execution_capabilities(host.RuntimeHandle, out var capabilities) != NativeResult.Ok ||
                (capabilities & 1) == 0)
                return PreviewStep.Alone;
            if (!PublishFrameInputs(host)) { result = NativeResult.NotReady; return PreviewStep.Done; }
            result = host.SetHostQuality(ReadHostQuality());
            if (result != NativeResult.Ok)
            {
                FailPlayback(result, "Publishing host quality failed: " + result + ".", host);
                return PreviewStep.Done;
            }
            delta = time - realElapsed;
            return PreviewStep.Shared;
        }

        // #370: a Timeline outside Play Mode moves the effect with AdvancePreview, on the scene's own component.
        internal void BeginClipPreview() => manualPreviewTime = true;

        /// <summary>Nobody calls LateUpdate for a preview: an effect with skeletal pose inputs begins here, with the poses as they
        /// are now.</summary>
        internal void StartClipPreview()
        {
            if (manualPreviewTime && host != null && sourceInitialAdvancePending && !debugging) StartWithPoses(host);
        }

        internal void EndClipPreview()
        {
            if (!manualPreviewTime) return;
            Stop();
            manualPreviewTime = false;
        }

        internal NativeSpawnableHost PreviewHost => host;
        /// <summary>#261: the host the budget reads the hidden state of (null while none plays).</summary>
        internal NativeSpawnableHost BudgetHost => host;
        // #289 (LiberaFxGameTags): the playing host (null once the effect has finished), and the release after a Stop that killed it.
        internal NativeSpawnableHost GameTagHost => rootFinished || effectForced ? null : host;
        internal void ReleaseStoppedPlayback(NativeSpawnableHost stopped)
        {
            if (host == stopped) ReleasePlayback(stopped);
        }
    }

    // #179 the editor preview's instances (the previewed effect and its Random scatter copies) step in one effect world,
    // as LiberaFxSharedSimulation steps game instances, so they write and read World Fields together. The preview
    // scene is not the game: it has its own world, so play mode effects and the preview never mix.
    internal sealed unsafe class LiberaFxPreviewWorld : IDisposable
    {
        private const int MaximumEffects = 64;
        private ulong world;
        private readonly SharedEffectFrame[] frames = new SharedEffectFrame[MaximumEffects];
        private readonly LiberaFxEffect[] shared = new LiberaFxEffect[MaximumEffects];
        private readonly NativeSpawnableHost[] hosts = new NativeSpawnableHost[MaximumEffects];
        private readonly List<LiberaFxEffect> alone = new List<LiberaFxEffect>();
        private readonly List<double> aloneTimes = new List<double>();

        /// <summary>Advances every instance that is behind <paramref name="target"/> by at most <paramref name="step"/>
        /// seconds, all in one world frame. False when nothing was behind.</summary>
        internal bool Step(IReadOnlyList<LiberaFxEffect> instances, double target, double step, out NativeResult result)
        {
            result = NativeResult.Ok;
            var count = 0;
            alone.Clear();
            aloneTimes.Clear();
            foreach (var instance in instances)
            {
                if (!instance || instance.State == LiberaFxEffectState.Finished || instance.SteppedSeconds >= target) continue;
                var time = Math.Min(target, instance.SteppedSeconds + step);
                switch (instance.BeginPreviewStep(time, out var delta, out var begun))
                {
                    case LiberaFxEffect.PreviewStep.Shared when count < MaximumEffects:
                        shared[count] = instance;
                        hosts[count] = instance.PreviewHost;
                        frames[count++] = new SharedEffectFrame { host = instance.PreviewHost.RuntimeHandle, time = time, delta = delta };
                        break;
                    case LiberaFxEffect.PreviewStep.Done:
                        if (begun != NativeResult.Ok) { result = begun; Clear(count); return true; }
                        break;
                    default:
                        alone.Add(instance);
                        aloneTimes.Add(time);
                        break;
                }
            }
            if (count == 0 && alone.Count == 0) return false;
            if (count > 0)
            {
                if (world == 0)
                {
                    result = PreparedNative.libera_effect_world_create(MaximumEffects, LiberaFxWorkerThreads.Handle, out world);
                    if (result != NativeResult.Ok) { world = 0; Clear(count); return true; }
                }
                NativeResult status;
                var worldDelta = 0d;
                for (var index = 0; index < count; ++index) worldDelta = Math.Max(worldDelta, frames[index].delta);
                fixed (SharedEffectFrame* data = frames)
                    status = PreparedNative.libera_effect_world_advance(world, data, (uint)count, worldDelta);
                LiberaGpuPool.BeginScope(); // #278: one GPU pool scope around the completions
                try
                {
                    for (var i = 0; i < count; ++i)
                    {
                        var instance = shared[i];
                        var host = hosts[i];
                        if (!instance || !instance.SharedFrameIsCurrent(host)) continue;
                        var frame = frames[i];
                        // Preflight errors execute nothing: each instance advances on its own then.
                        instance.CompleteSharedFrame(host, frame.time, frame.delta,
                            status == NativeResult.Ok ? frame.result : host.Advance(frame.time, frame.delta), count);
                    }
                }
                finally { LiberaGpuPool.EndScope(); }
                Clear(count);
            }
            for (var i = 0; i < alone.Count; ++i)
            {
                var advanced = alone[i].AdvancePreview(aloneTimes[i]);
                if (advanced != NativeResult.Ok && result == NativeResult.Ok) result = advanced;
            }
            foreach (var instance in instances)
                if (instance && !string.IsNullOrEmpty(instance.LastError) && result == NativeResult.Ok) result = NativeResult.NotReady;
            return true;
        }

        private void Clear(int count)
        {
            Array.Clear(shared, 0, count);
            Array.Clear(hosts, 0, count);
        }

        public void Dispose()
        {
            if (world != 0) PreparedNative.libera_effect_world_release(world);
            world = 0;
        }
    }
}
