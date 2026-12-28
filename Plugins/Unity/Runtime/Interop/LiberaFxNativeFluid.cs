using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    internal static unsafe class NativeFluid
    {
        // LIBERA_FLUID_FIELD_*.
        internal const int FieldVelocity = 0, FieldVelocityScratch = 1, FieldState = 2, FieldStateScratch = 3, FieldDivergence = 4,
            FieldPressure = 5, FieldPressureScratch = 6, FieldPublished = 7;
        // LIBERA_FLUID_GRID_* and the pool outcomes.
        internal const uint Grid2D = 0, Grid3D = 1;
        internal const uint GridReused = 0, GridAllocated = 1, GridDropped = 2, GridFailed = 3;

        /// <summary>Null: an effect that holds this much may take that much more. Otherwise the message for the log.</summary>
        internal static string EffectMemoryRefusal(UnityEngine.Object effect, long held, long wanted)
        {
            Require(LiberaNative.libera_effect_memory_refusal(null, 0, (ulong)held, (ulong)wanted, null, 0, out var bytes), "libera_effect_memory_refusal");
            if (bytes == 0) return null;
            var name = System.Text.Encoding.UTF8.GetBytes(effect ? effect.name + "\0" : "\0");
            var text = new byte[bytes + name.Length + 1];
            fixed (byte* from = name)
            fixed (byte* to = text)
                Require(LiberaNative.libera_effect_memory_refusal(from, (uint)name.Length - 1, (ulong)held, (ulong)wanted, to, (uint)text.Length, out bytes),
                    "libera_effect_memory_refusal");
            return System.Text.Encoding.UTF8.GetString(text, 0, (int)bytes);
        }

        internal static void Require(NativeResult result, string call)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException(call + " failed: " + result);
        }
    }
}
