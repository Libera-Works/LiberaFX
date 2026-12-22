using System;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>#290: which global input or output of the project it is. The generated LiberaGlobals.cs has them by name.</summary>
    [Serializable]
    public struct LiberaFxGlobalId : IEquatable<LiberaFxGlobalId>
    {
        [SerializeField] private string id;
        // The same, big-endian; not there in a value that the Inspector made.
        [NonSerialized] private ulong high, low;

        public LiberaFxGlobalId(string guid)
        {
            id = guid;
            high = low = 0;
            Parse(out high, out low);
        }

        public bool IsValid
        {
            get
            {
                Parse(out var first, out var second);
                return (first | second) != 0;
            }
        }

        private void Parse(out ulong first, out ulong second)
        {
            first = high;
            second = low;
            if ((first | second) != 0 || string.IsNullOrEmpty(id) || !Guid.TryParse(id, out var guid)) return;
            var digits = guid.ToString("N");
            first = ulong.Parse(digits.Substring(0, 16), System.Globalization.NumberStyles.HexNumber);
            second = ulong.Parse(digits.Substring(16), System.Globalization.NumberStyles.HexNumber);
        }

        internal unsafe void CopyTo(byte* bytes)
        {
            Parse(out var first, out var second);
            for (var index = 0; index < 8; ++index)
            {
                bytes[index] = (byte)(first >> (56 - index * 8));
                bytes[index + 8] = (byte)(second >> (56 - index * 8));
            }
        }

        internal static unsafe LiberaFxGlobalId From(byte* bytes)
        {
            var text = new System.Text.StringBuilder(36);
            for (var index = 0; index < 16; ++index)
            {
                if (index == 4 || index == 6 || index == 8 || index == 10) text.Append('-');
                text.Append(bytes[index].ToString("x2"));
            }
            return new LiberaFxGlobalId(text.ToString());
        }

        public bool Equals(LiberaFxGlobalId other)
        {
            Parse(out var first, out var second);
            other.Parse(out var otherFirst, out var otherSecond);
            return first == otherFirst && second == otherSecond;
        }

        public override bool Equals(object other) => other is LiberaFxGlobalId value && Equals(value);
        public override int GetHashCode()
        {
            Parse(out var first, out var second);
            return (first ^ second).GetHashCode();
        }
        public override string ToString() => id ?? "";
        public static bool operator ==(LiberaFxGlobalId left, LiberaFxGlobalId right) => left.Equals(right);
        public static bool operator !=(LiberaFxGlobalId left, LiberaFxGlobalId right) => !left.Equals(right);
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeGlobalSignal
    {
        internal uint structSize, width;
        internal fixed byte id[16];
        internal ulong host;
        internal double effectTime;
        internal fixed double values[16];
        internal fixed double position[3];
        internal uint properties, reserved;
    }

    // liberafx/GlobalGameIo.h
    internal static unsafe class NativeGlobals
    {
        internal const uint Numeric = uint.MaxValue; // LIBERA_SIGNAL_VALUE_NUMERIC
        internal const uint OutputSignal = 2, TypeColor = 4;
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_global_io_create(out ulong globals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_global_io_release(ulong globals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_global_io_load_list(ulong globals, byte* json, ulong byteCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_global_io_set_coordinate_basis(ulong globals, ref CoordinateBasis basis);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_global_io_describe(ulong globals, byte* id, out uint kind, out uint type, out uint listed,
            byte* name, ulong capacity, out ulong length);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_global_io_set_property(ulong globals, byte* id, uint kind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_global_io_get_property(ulong globals, byte* id, uint kind, double* values, out uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_global_io_clear_property(ulong globals, byte* id);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_global_io_fire_signal(ulong globals, byte* id, uint kind, double* values, uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_global_io_next_signal(ulong globals, ref NativeGlobalSignal signal, out uint has);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_global_io_signal_property(ulong globals, ref NativeGlobalSignal signal, byte* name, double* values, out uint width);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_set_global_io(ulong world, ulong globals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_effect_world_skip_global_signals(ulong world);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_set_global_io(ulong host, ulong globals);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_hand_over_global_signals(ulong host);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_uses_global_io(ulong host, out uint uses);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_spawnable_host_global_io_mismatches(ulong host, out uint count);
    }
}
