using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    internal static unsafe class NativeFluid
    {
        /// <summary>Null: an effect that holds this much may take that much more. Otherwise the message for the log.</summary>
        internal static string EffectMemoryRefusal(UnityEngine.Object effect, long held, long wanted)
        {
            NativeDescriptions.Require(LiberaNative.libera_effect_memory_refusal(null, 0, (ulong)held, (ulong)wanted, null, 0, out var bytes), "libera_effect_memory_refusal");
            if (bytes == 0) return null;
            var name = System.Text.Encoding.UTF8.GetBytes(effect ? effect.name + "\0" : "\0");
            byte[] text = null;
            fixed (byte* from = name)
                for (var pass = 0; pass < 2; ++pass) // its size with the name, then the text
                {
                    text = new byte[pass == 0 ? 0 : bytes + 1];
                    fixed (byte* to = text)
                        NativeDescriptions.Require(LiberaNative.libera_effect_memory_refusal(from, (uint)name.Length - 1, (ulong)held, (ulong)wanted, to, (uint)text.Length, out bytes),
                            "libera_effect_memory_refusal");
                }
            return System.Text.Encoding.UTF8.GetString(text, 0, (int)bytes);
        }
    }
}
