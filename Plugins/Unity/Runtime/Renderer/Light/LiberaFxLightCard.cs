using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    internal enum LightMode : uint { None, Fake, Engine }

    // #574 Core's side of one Light Renderer card, of CPU or GPU particles: fake lights, engine lights instead of them, or none.
    internal sealed unsafe class LiberaFxLightCard : IDisposable
    {
        static readonly IntPtr cannotDraw = Marshal.StringToHGlobalAnsi("this graphics card cannot draw them.");
        IntPtr card;
        readonly ulong play;

        internal LiberaFxLightCard(LiberaFxPreparedCpuParticleRenderer definition, Transform owner)
        {
            play = Play(owner);
            NativeInstance.Check(LiberaNative.libera_light_card_create(definition.description.Handle, definition.descriptionDraw, out card));
            GC.KeepAlive(definition);
        }

        internal LiberaFxLightCard(bool engineLights, uint maximum, Transform owner)
        {
            play = Play(owner);
            NativeInstance.Check(LiberaNative.libera_light_card_create_gpu(engineLights ? 1u : 0u, maximum, out card));
        }

        // The number of the effect that plays the object; 0: none.
        internal static ulong Play(Transform owner) => Play(owner ? owner.GetComponentInParent<LiberaFxEffect>(true) : null);

        internal static ulong Play(LiberaFxEffect effect) => effect ? (uint)System.Runtime.CompilerServices.RuntimeHelpers.GetHashCode(effect) : 0ul;

        // What shares lights with the object: all scenes of the game, or one preview scene.
        internal static ulong World(GameObject owner)
        {
#if UNITY_EDITOR
            if (owner && UnityEditor.SceneManagement.EditorSceneManager.IsPreviewScene(owner.scene)) return 2ul + (uint)owner.scene.GetHashCode();
#endif
            return 1;
        }

        // world: World of the effect. The lights are valid until the next update. canFake: this graphics card can draw fake lights of this kind of particle.
        internal NativeLightCardOutput Update(ulong world, bool visible, bool canFake, float unitsPerMetre, ulong host = 0, NativeAdapterScope* scope = null,
            NativeRendererView* view = null, NativeLightRows* rows = null, ulong ticket = 0)
        {
            if (card == IntPtr.Zero) throw new ObjectDisposedException(nameof(LiberaFxLightCard));
            var input = new NativeLightCardInput
            {
                structSize = (uint)sizeof(NativeLightCardInput), visible = visible ? 1u : 0u, noFake = canFake ? null : (byte*)cannotDraw,
                unitsPerMetre = unitsPerMetre, view = view, rows = rows, ticket = ticket, world = world, play = play
            };
            var output = new NativeLightCardOutput { structSize = (uint)sizeof(NativeLightCardOutput) };
            NativeInstance.Check(LiberaNative.libera_light_card_update(card, host, scope, &input, ref output));
            if (output.notice != null) Debug.LogWarning(Marshal.PtrToStringAnsi((IntPtr)output.notice));
            return output;
        }

        public void Dispose()
        {
            if (card != IntPtr.Zero) LiberaNative.libera_light_card_destroy(card);
            card = IntPtr.Zero;
        }
    }
}
