using UnityEngine;
using UnityEngine.Playables;
using UnityEngine.Timeline;

namespace LiberaFx.Unity.Timeline
{
    /// <summary>Plays an effect at its start and finishes it at its end. A project that wants more writes a subclass and
    /// puts it on the same track.</summary>
    public class LiberaFxEffectClip : PlayableAsset, ITimelineClipAsset
    {
        [Tooltip("The effect to play. Empty: the one of the component.")]
        [SerializeField] private LiberaFxEffectAsset package;
        [Tooltip("On: the effect is gone at the end of the clip. Off: it stops emitting, and what is alive fades out.")]
        [SerializeField] private bool removeAtOnce;

        public LiberaFxEffectAsset Package { get => package; set => package = value; }
        public bool RemoveAtOnce { get => removeAtOnce; set => removeAtOnce = value; }

        public ClipCaps clipCaps => ClipCaps.None;

        public override Playable CreatePlayable(PlayableGraph graph, GameObject owner)
        {
            var playable = ScriptPlayable<LiberaFxEffectPlayable>.Create(graph);
            playable.GetBehaviour().Clip = this;
            return playable;
        }

        /// <summary>The effect has just started: set its values here. In Play Mode only.</summary>
        protected internal virtual void OnEffectStarted(LiberaFxEffect effect) { }

        /// <summary>The clip ends. True: this function has ended the effect itself, for example with a Signal. False: the clip
        /// finishes it, or removes it at once. In Play Mode only.</summary>
        protected internal virtual bool OnEffectEnding(LiberaFxEffect effect, LiberaFxClipEnd end) => false;
    }
}
