using UnityEngine;
using UnityEngine.Playables;
using UnityEngine.Timeline;

namespace LiberaFx.Unity.Timeline
{
    /// <summary>A Timeline track that plays one <see cref="LiberaFxEffect"/> with its clips (#370, docs/design/clips.md §4).</summary>
    [TrackColor(0.95f, 0.45f, 0.15f)]
    [TrackClipType(typeof(LiberaFxEffectClip))]
    [TrackBindingType(typeof(LiberaFxEffect))]
    public class LiberaFxEffectTrack : TrackAsset
    {
        protected override Playable CreatePlayable(PlayableGraph graph, GameObject owner, TimelineClip clip)
        {
            var playable = base.CreatePlayable(graph, owner, clip);
            if (!playable.IsValid() || !typeof(LiberaFxEffectPlayable).IsAssignableFrom(playable.GetPlayableType())) return playable;
            var director = owner ? owner.GetComponent<PlayableDirector>() : null;
            var behaviour = ((ScriptPlayable<LiberaFxEffectPlayable>)playable).GetBehaviour();
            behaviour.Director = director;
            behaviour.Effect = director ? director.GetGenericBinding(this) as LiberaFxEffect : null;
            behaviour.Length = clip.duration;
            return playable;
        }
    }
}
