using System;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    // #139 liberafx/Renderer.h: the Render View rules (LbRenderViews.h, #128) through Core. Strings are UTF-8
    // with an explicit length. Results are LiberaResult codes (0 = Ok).
    internal static unsafe class NativeRenderViews
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_render_view_valid_name(byte* name, ulong length, out uint valid);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        private static extern NativeResult libera_render_view_camera_draws(byte* scopeView, ulong scopeViewLength,
            byte* cameraViews, ulong cameraViewsLength, out uint draws);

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
                return libera_render_view_valid_name(pointer, (ulong)length, out var valid) == NativeResult.Ok && valid != 0;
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
                var result = libera_render_view_camera_draws(scope, (ulong)scopeView.Length, camera, (ulong)cameraViews.Length,
                    out var draws);
                if (result != NativeResult.Ok) throw new InvalidOperationException("libera_render_view_camera_draws failed: " + result);
                return draws != 0;
            }
        }
    }
}
