using System;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    // #139 liberafx/Renderer.h: the Render View rules (LbRenderViews.h, #128) through Core. Strings are UTF-8
    // with an explicit length. Results are LiberaResult codes (0 = Ok).
    internal static unsafe class NativeRenderViews
    {
        private static byte[] nameBytes;

        internal static byte[] Utf8(string text) => string.IsNullOrEmpty(text) ? Array.Empty<byte>() : Encoding.UTF8.GetBytes(text);

        /// <summary>1 to 32 ASCII letters, digits or '_'.</summary>
        internal static bool ValidName(string name)
        {
            if (string.IsNullOrEmpty(name)) return false;
            LiberaFxReusedArrays.Grow(ref nameBytes, Encoding.UTF8.GetMaxByteCount(name.Length)); // asked in each frame (#388)
            var length = Encoding.UTF8.GetBytes(name, 0, name.Length, nameBytes, 0);
            fixed (byte* pointer = nameBytes)
            {
                return LiberaNative.libera_render_view_valid_name(pointer, (ulong)length, out var valid) == NativeResult.Ok && valid != 0;
            }
        }

        /// <summary>#580: whether a scope of scopeView draws into playView, which the game chose for the play, and not into its own view.</summary>
        internal static bool OfPlay(string scopeView, string playView)
        {
            byte[] scopeBytes = Utf8(scopeView), playBytes = Utf8(playView);
            fixed (byte* scope = scopeBytes)
            fixed (byte* play = playBytes)
            {
                var result = LiberaNative.libera_render_view_of_play(scope, (ulong)scopeBytes.Length, play, (ulong)playBytes.Length, out var of);
                if (result != NativeResult.Ok) throw new InvalidOperationException("libera_render_view_of_play failed: " + result);
                return of != 0;
            }
        }

        /// <summary>
        /// Whether a camera whose view list is cameraViews (names separated by ',', empty = no list: Game only) draws a
        /// scope whose Render View is scopeView (empty = Game).
        /// </summary>
        internal static bool CameraDraws(byte[] scopeView, byte[] cameraViews)
        {
            scopeView ??= Array.Empty<byte>();
            cameraViews ??= Array.Empty<byte>();
            fixed (byte* scope = scopeView)
            fixed (byte* camera = cameraViews)
            {
                var result = LiberaNative.libera_render_view_camera_draws(scope, (ulong)scopeView.Length, camera, (ulong)cameraViews.Length,
                    out var draws);
                if (result != NativeResult.Ok) throw new InvalidOperationException("libera_render_view_camera_draws failed: " + result);
                return draws != 0;
            }
        }
    }
}
