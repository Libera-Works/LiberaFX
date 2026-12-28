using System;
using System.Collections.Generic;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxEffect
    {
        internal LiberaFxStage Stage => stage;
        internal bool CanStep => manualPreviewTime && host != null && !debugging;
        internal NativeResult LastResult => PlayState.lastResult;
        internal ulong PrepareStep()
        {
            UpdateHeard();
            return player;
        }

        // #370: a Timeline outside Play Mode moves the effect with AdvancePreview, on the scene's own component.
        internal void BeginClipPreview() => manualPreviewTime = true;

        internal void EndClipPreview()
        {
            if (!manualPreviewTime) return;
            Stop();
            manualPreviewTime = false;
        }

        /// <summary>The host that plays or has finished; null when none does.</summary>
        internal NativeSpawnableHost PlayingHost => host;
        // #289 (LiberaFxGameTags): the playing host (null once the effect has finished), and the release after a Stop that killed it.
        internal NativeSpawnableHost GameTagHost => rootFinished || effectForced ? null : host;
        internal void ReleaseStoppedPlayback(NativeSpawnableHost stopped)
        {
            if (host == stopped) StopPlayback();
        }
    }

    // #179 the editor preview's instances (the previewed effect and its Random scatter copies) step in one effect world,
    // as LiberaFxSharedSimulation steps game instances, so they write and read World Fields together. The preview
    // scene is not the game: it has its own world, so play mode effects and the preview never mix.
    internal sealed unsafe class LiberaFxPreviewWorld : IDisposable
    {
        /// <summary>Core adds up the steps: a time that differs by less than this is reached.</summary>
        internal const double SameTime = 1e-9;
        private readonly uint maximumEffects;
        private ulong world;
        private readonly List<LiberaFxEffect> behind = new List<LiberaFxEffect>();
        private ulong[] players = new ulong[1];

        internal LiberaFxPreviewWorld(uint maximumEffects = 64) => this.maximumEffects = maximumEffects;

        /// <summary>Advances every instance that is behind <paramref name="target"/> by at most <paramref name="step"/>
        /// seconds, those that are at the same time in one world frame. False when nothing was behind.</summary>
        internal bool Step(IReadOnlyList<LiberaFxEffect> instances, double target, double step, out NativeResult result)
        {
            result = NativeResult.Ok;
            behind.Clear();
            foreach (var instance in instances)
            {
                if (!instance || instance.State == LiberaFxEffectState.Finished || instance.SteppedSeconds >= target - SameTime) continue;
                behind.Add(instance);
            }
            if (behind.Count == 0) return false;
            while (behind.Count != 0 && result == NativeResult.Ok)
            {
                var delta = Math.Min(target - behind[0].SteppedSeconds, step);
                var count = 0;
                var left = 0;
                if (players.Length < behind.Count) players = new ulong[behind.Count];
                foreach (var instance in behind)
                {
                    if (!instance.CanStep) { result = NativeResult.NotReady; return true; }
                    if (Math.Abs(Math.Min(target - instance.SteppedSeconds, step) - delta) < SameTime) players[count++] = instance.PrepareStep();
                    else behind[left++] = instance;
                }
                behind.RemoveRange(left, behind.Count - left);
                result = Step(LiberaFxStage.Preview, count, delta);
            }
            foreach (var instance in instances)
                if (instance && !string.IsNullOrEmpty(instance.LastError) && result == NativeResult.Ok) result = NativeResult.NotReady;
            return true;
        }

        internal NativeResult Step(LiberaFxEffect effect, double delta)
        {
            players[0] = effect.PrepareStep();
            if (effect.Player == 0) return NativeResult.NotReady;
            var result = Step(effect.Stage, 1, delta);
            return result == NativeResult.Ok && effect && effect.State == LiberaFxEffectState.Failed ? effect.LastResult : result;
        }

        private NativeResult Step(LiberaFxStage stage, int count, double delta)
        {
            if (world == 0)
            {
                var made = PreparedNative.libera_effect_world_create(maximumEffects, LiberaFxWorkerThreads.Handle, out world);
                if (made != NativeResult.Ok) { world = 0; return made; }
            }
            fixed (ulong* chosen = players) return stage.Step(world, chosen, (uint)count, delta);
        }

        public void Dispose()
        {
            if (world != 0) PreparedNative.libera_effect_world_release(world);
            world = 0;
        }
    }
}
