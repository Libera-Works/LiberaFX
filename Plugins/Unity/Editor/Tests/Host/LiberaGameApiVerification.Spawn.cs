using System.Collections.Generic;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    // #290: an effect from its package alone.
    public static partial class LiberaGameApiVerification
    {
        static IEnumerator<object> Spawns()
        {
            var hand = new GameObject("hand");
            hand.transform.SetPositionAndRotation(new Vector3(5, 1, 0), Quaternion.Euler(0, 90, 0));
            var asset = Asset(gameIo);
            var turned = Quaternion.Euler(0, 0, 30);
            var held = LiberaFxEffect.Spawn(asset, new Vector3(5, 1, 2), turned, hand.transform);
            var still = LiberaFxEffect.Spawn(asset, new Vector3(1, 2, 3), play: false);
            for (var frame = 0; frame < 2; ++frame) yield return null;
            Require(held.IsPlaying && held.Package == asset && held.transform.parent == hand.transform, "It plays, below its parent: " + held.LastError);
            Require((held.transform.position - new Vector3(5, 1, 2)).magnitude < 1e-4f && Quaternion.Angle(held.transform.rotation, turned) < .01f,
                "Its place is one of the world: " + held.transform.position);
            hand.transform.position += Vector3.up;
            Require((held.transform.position - new Vector3(5, 2, 2)).magnitude < 1e-4f, "It follows its parent: " + held.transform.position);
            Require(!still.IsPlaying && still.State == LiberaFxEffectState.Idle && !still.transform.parent && still.transform.position == new Vector3(1, 2, 3),
                "With play off it waits at its place.");
            Require(Ok(still.Play()) && still.IsPlaying, "Then it plays: " + still.LastError);
            Object.DestroyImmediate(hand);
            Require(!held && still, "It goes with its parent, and the other one stays.");
            Object.DestroyImmediate(still.gameObject);
        }
    }
}
