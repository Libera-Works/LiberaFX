using System;
using UnityEngine;
using UnityEngine.Playables;

namespace LiberaFx.Unity.Timeline
{
    /// <summary>One clip while a director plays it. In Play Mode the effect runs on its own clock between the clip's start
    /// and end; outside it, the effect shows the time the director stands at.</summary>
    internal sealed class LiberaFxEffectPlayable : PlayableBehaviour
    {
        private const double Tolerance = 1e-4, LongestPreviewStep = 1.0 / 30;

        internal LiberaFxEffectClip Clip;
        internal LiberaFxEffect Effect;
        internal PlayableDirector Director;
        internal double Length;

        private bool active, held, previewed;
        private double last; // the clip's time in the last frame
        private double step; // how far a frame of the director goes
        private LiberaFxEffectAsset own; // the component's effect, while it lends its place to the clip's
        private bool lent;

        public override void OnBehaviourPlay(Playable playable, FrameData info)
        {
            if (!Application.isPlaying) return;
            if (active)
            {
                if (held && Effect) Effect.Resume(); // the director goes on
                held = false;
                return;
            }
            if (!Effect || !Effect.isActiveAndEnabled) return;
            active = true;
            held = false;
            last = playable.GetTime();
            step = 0;
            Start();
            Clip.OnEffectStarted(Effect);
        }

        public override void PrepareFrame(Playable playable, FrameData info)
        {
            if (!Application.isPlaying)
            {
                Show(playable.GetTime());
                return;
            }
            GiveBackWhenStarted();
            last = playable.GetTime();
            step = Math.Abs(info.deltaTime * info.effectiveSpeed);
        }

        // Comes when the clip is over, and also when the whole graph pauses or stops; only then the graph would still play it.
        public override void OnBehaviourPause(Playable playable, FrameData info)
        {
            if (!Application.isPlaying)
            {
                if (info.effectivePlayState == PlayState.Paused) EndPreview();
                return;
            }
            if (!active) return;
            if (info.effectivePlayState == PlayState.Paused)
            {
                End(TimeAtEnd(playable.GetTime(), Math.Abs(info.deltaTime * info.effectiveSpeed)));
                return;
            }
            held = true;
            if (Effect) Effect.Pause();
        }

        public override void OnPlayableDestroy(Playable playable)
        {
            EndPreview();
            if (!active)
            {
                GiveBack();
                return;
            }
            var gone = !Effect || !Effect.gameObject.activeInHierarchy || !Director || !Director.gameObject.activeInHierarchy;
            // A director that is over stops by itself: the last frame it showed is less than one step before the end.
            End(gone ? LiberaFxClipEndReason.OwnerGone : last + step >= Length - Tolerance ? LiberaFxClipEndReason.ReachedEnd
                : LiberaFxClipEndReason.Interrupted);
        }

        // Timeline sets the time to the clip's end when the director is past it, however it came there. In a loop the time can
        // already be that of the next round.
        private LiberaFxClipEndReason TimeAtEnd(double time, double frame) =>
            (time >= Length - Tolerance || Director && Director.extrapolationMode == DirectorWrapMode.Loop) &&
            last + Math.Max(step, frame) >= Length - Tolerance
                ? LiberaFxClipEndReason.ReachedEnd : LiberaFxClipEndReason.Jumped;

        private void Start()
        {
            GiveBack();
            if (Clip.Package)
            {
                own = Effect.Package;
                lent = true;
                Effect.Package = Clip.Package;
            }
            Effect.Restart(); // from its start, also while the end of the clip before still fades
            GiveBackWhenStarted();
        }

        // The clip's effect counts for this play only. One that waits for a library reads it again when it starts.
        private void GiveBackWhenStarted()
        {
            if (lent && (!Effect || !Effect.WaitsForLibraries)) GiveBack();
        }

        private void GiveBack()
        {
            // The project may have given the component another effect meanwhile: that one stays.
            if (lent && Effect && Effect.Package == Clip.Package) Effect.Package = own;
            lent = false;
            own = null;
        }

        private void End(LiberaFxClipEndReason reason)
        {
            active = false;
            if (held && Effect) Effect.Resume();
            held = false;
            if (!Effect) return;
            var progress = reason == LiberaFxClipEndReason.ReachedEnd ? 1 : Length > 0 ? Mathf.Clamp01((float)(last / Length)) : 0;
            if (!Clip.OnEffectEnding(Effect, new LiberaFxClipEnd(reason, progress)) && Effect)
            {
                if (Clip.RemoveAtOnce) Effect.Stop();
                else Effect.Finish();
            }
            GiveBack();
        }

        // Outside Play Mode: from the start again when the time goes back, on by the difference when it goes on.
        private void Show(double time)
        {
            if (!Effect || !Effect.isActiveAndEnabled) return;
            time *= Effect.TimeScale; // the preview's own rate is 1, so this is the time the effect has in the game
            if (!previewed || time < Effect.EffectTime - Tolerance)
            {
                Effect.EndClipPreview();
                Effect.BeginClipPreview();
                previewed = true;
                Start();
            }
            GiveBackWhenStarted();
            Effect.StartClipPreview();
            while (time - Effect.EffectTime > Tolerance)
            {
                var from = Effect.EffectTime;
                if (Effect.AdvancePreview(Math.Min(time, from + LongestPreviewStep)) != NativeResult.Ok || Effect.EffectTime <= from) break;
            }
        }

        private void EndPreview()
        {
            if (!previewed) return;
            previewed = false;
            if (Effect) Effect.EndClipPreview();
            GiveBack();
        }
    }
}
