using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // #290 (docs/design/game-api.md §2.3): an effect from its package alone, without a prefab.
    public sealed partial class LiberaFxEffect
    {
        /// <summary>Makes a GameObject with a Libera FX Effect that plays <paramref name="package"/>, as Instantiate does with a prefab:
        /// <paramref name="position"/> and <paramref name="rotation"/> are in the world, and with a <paramref name="parent"/> it
        /// follows that from there. Without one it belongs to the active scene. With <paramref name="play"/> false it waits for
        /// <see cref="Play"/>, so that you can set values first. It stays after its end, unless you choose
        /// <see cref="WhenFinished"/>. An effect that needs engine bindings or values of its own belongs in a prefab.</summary>
        public static LiberaFxEffect Spawn(LiberaFxEffectAsset package, Vector3 position, Quaternion rotation, Transform parent = null, bool play = true)
        {
            if (!package) throw new ArgumentNullException(nameof(package));
            var owner = new GameObject(package.name);
            owner.SetActive(false); // it starts when it has its package and its place
            owner.transform.SetParent(parent, false);
            owner.transform.SetPositionAndRotation(position, rotation);
            var effect = owner.AddComponent<LiberaFxEffect>();
            effect.package = package;
            effect.playOnEnable = play;
            owner.SetActive(true);
            return effect;
        }

        /// <summary>The same, not turned, and with no parent.</summary>
        public static LiberaFxEffect Spawn(LiberaFxEffectAsset package, Vector3 position, bool play = true) =>
            Spawn(package, position, Quaternion.identity, null, play);
    }
}
