using System;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    // #139 liberafx/Renderer.h: the Render View rules (LbRenderViews.h, #128) through Core. Strings are UTF-8
    // with an explicit length. Which camera draws what: LiberaFxRenderViewFilter, by the numbers of the names.
    internal static unsafe class NativeRenderViews
    {
        private static byte[] nameBytes;

        /// <summary>1 to 32 ASCII letters, digits or '_'.</summary>
        internal static bool ValidName(string name)
        {
            if (string.IsNullOrEmpty(name)) return false;
            LiberaFxReusedArrays.Grow(ref nameBytes, Encoding.UTF8.GetMaxByteCount(name.Length));
            var length = Encoding.UTF8.GetBytes(name, 0, name.Length, nameBytes, 0);
            fixed (byte* pointer = nameBytes)
            {
                return LiberaNative.libera_render_view_valid_name(pointer, (ulong)length, out var valid) == NativeResult.Ok && valid != 0;
            }
        }
    }
}
