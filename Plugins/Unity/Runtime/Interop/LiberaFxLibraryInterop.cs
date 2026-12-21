using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

namespace LiberaFx.Unity
{
    // #244 (liberafx/LbInteropPackage.h): one soft library slot of a package.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeLibrarySlot
    {
        public uint structSize;
        public byte pointKind, reserved0, reserved1, reserved2;
        public fixed byte id[16];
        public fixed byte key[16];
        public uint nameLength;
        public fixed byte name[1028];
        public uint outputLength;
        public fixed byte output[1028];
    }

    // #244: the attribute column a library file lacks or types otherwise (LIBERA_LIBRARY_OTHER_ATTRIBUTES).
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeLibraryColumn
    {
        public uint structSize;
        public byte width, reserved0, reserved1, reserved2;
        public uint nameLength;
        public fixed byte name[68];
    }

    // #244: one file of a .lfxbundle.
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal unsafe struct NativeBundleEntry
    {
        public uint structSize;
        public byte kind, reserved0, reserved1, reserved2;
        public uint slot;
        public uint nameLength;
        public fixed byte name[1028];
        public ulong offset;
        public ulong byteCount;
    }

    /// <summary>#244: what a package's soft Point Set library slot reads (docs/design/shared-libraries.md §5.3).</summary>
    public readonly struct LiberaFxLibrarySlot
    {
        internal LiberaFxLibrarySlot(Guid id, string name, string output, int pointKind)
        {
            Id = id; Name = name; Output = output; PointKind = pointKind;
        }

        /// <summary>The library the effect was built with.</summary>
        public Guid Id { get; }
        public string Name { get; }
        /// <summary>The Point Set Output it reads; any library file with this output and point kind fits.</summary>
        public string Output { get; }
        /// <summary>1: points, 2: a curve.</summary>
        public int PointKind { get; }
        /// <summary>"'Rocks' (id) output 'Surface'": how messages name the slot.</summary>
        public override string ToString() => $"'{Name}' ({Id:D}) output '{Output}'";
    }

    /// <summary>#244: one file of a .lfxbundle: the effect (kind 1, first) or a library (kind 2) for Slot.</summary>
    public readonly struct LiberaFxBundleFile
    {
        internal LiberaFxBundleFile(int kind, int slot, string name, byte[] bytes)
        {
            Kind = kind; Slot = slot; Name = name; Bytes = bytes;
        }

        public int Kind { get; }
        public int Slot { get; }
        public string Name { get; }
        public byte[] Bytes { get; }
    }

    public static partial class LiberaFxPackage
    {
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "libera_package_read_library_slot")]
        private static extern unsafe NativeResult ReadLibrarySlot(byte* bytes, ulong count, uint index, NativeLibrarySlot* slot);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "libera_package_bind_library")]
        private static extern unsafe NativeResult BindLibrary(byte* bytes, ulong count, uint index, byte* library, ulong libraryCount,
            byte* output, ulong capacity, uint* fit, NativeLibraryColumn* column);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "libera_bundle_read_info")]
        private static extern unsafe NativeResult ReadBundleInfo(byte* bytes, ulong count, uint* entries);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl, EntryPoint = "libera_bundle_read_entry")]
        private static extern unsafe NativeResult ReadBundleEntry(byte* bytes, ulong count, uint index, NativeBundleEntry* entry);

        private static Guid BigEndianGuid(byte[] raw)
        {
            Array.Reverse(raw, 0, 4); Array.Reverse(raw, 4, 2); Array.Reverse(raw, 6, 2);
            return new Guid(raw);
        }

        /// <summary>#244: the package's soft library slots (slot i = SoftLibraries[i]); throws when it is not a package.</summary>
        public static unsafe LiberaFxLibrarySlot[] ReadLibrarySlots(byte[] bytes)
        {
            var info = ReadInfo(bytes);
            var slots = new LiberaFxLibrarySlot[info.SoftLibraryCount];
            for (var index = 0u; index < info.SoftLibraryCount; ++index)
            {
                var slot = new NativeLibrarySlot { structSize = (uint)sizeof(NativeLibrarySlot) };
                NativeResult result;
                fixed (byte* data = bytes) result = ReadLibrarySlot(data, (ulong)bytes.LongLength, index, &slot);
                if (result != NativeResult.Ok) throw new InvalidOperationException("liberafx_native refused library slot " + index + ": " + result);
                var raw = new byte[16];
                for (var i = 0; i < 16; ++i) raw[i] = slot.id[i];
                slots[index] = new LiberaFxLibrarySlot(BigEndianGuid(raw), Encoding.UTF8.GetString(slot.name, (int)Math.Min(slot.nameLength, 1024u)),
                    Encoding.UTF8.GetString(slot.output, (int)Math.Min(slot.outputLength, 1024u)), slot.pointKind);
            }
            return slots;
        }

        /// <summary>#244: the package with slot `slot` bound to the library file, or null with why when it does not fit.</summary>
        public static unsafe byte[] BindLibrary(byte[] bytes, int slot, byte[] library, out string error)
        {
            error = "";
            if (bytes == null || bytes.Length == 0 || library == null || library.Length == 0 || slot < 0)
            {
                error = "No package or library.";
                return null;
            }
            var output = new byte[bytes.Length];
            uint fit = 0;
            var column = new NativeLibraryColumn { structSize = (uint)sizeof(NativeLibraryColumn) };
            NativeResult result;
            fixed (byte* data = bytes) fixed (byte* file = library) fixed (byte* written = output)
                result = BindLibrary(data, (ulong)bytes.LongLength, (uint)slot, file, (ulong)library.LongLength, written, (ulong)output.LongLength,
                    &fit, &column);
            if (result == NativeResult.Ok) return output;
            var slots = ReadLibrarySlots(bytes);
            if (slot >= slots.Length)
            {
                error = $"The effect has {slots.Length} soft library slot(s); there is no slot {slot}.";
                return null;
            }
            ReadLibrary(library, out _, out var name, out _, out var holds, out var kind);
            error = fit switch
            {
                1 => $"'{name}' holds the Point Set output '{holds}'; the slot for {slots[slot]} needs output '{slots[slot].Output}'.",
                2 => $"'{name}' holds {(kind == 2 ? "a curve" : "points")}; the slot for {slots[slot]} reads {(slots[slot].PointKind == 2 ? "a curve" : "points")}.",
                3 => "Not a valid .lfxpts library.",
                4 => $"'{name}' has no attribute '{Encoding.ASCII.GetString(column.name, (int)Math.Min(column.nameLength, 64u))}' of type " +
                     $"{ColumnType(column.width)}; the effect reads it from the slot for {slots[slot]}.",
                _ => $"Binding the slot for {slots[slot]} failed: {result}."
            };
            return null;
        }

        private static string ColumnType(byte width) => width switch { 1 => "Float", 2 => "Float2", 3 => "Float3", _ => "Float4" };

        /// <summary>#244: the files of a .lfxbundle (the effect first); null when the bytes are not a valid bundle.</summary>
        public static unsafe LiberaFxBundleFile[] ReadBundle(byte[] bytes)
        {
            if (bytes == null || bytes.Length == 0) return null;
            uint count = 0;
            NativeResult result;
            fixed (byte* data = bytes) result = ReadBundleInfo(data, (ulong)bytes.LongLength, &count);
            if (result != NativeResult.Ok) return null;
            var files = new LiberaFxBundleFile[count];
            for (var index = 0u; index < count; ++index)
            {
                var entry = new NativeBundleEntry { structSize = (uint)sizeof(NativeBundleEntry) };
                fixed (byte* data = bytes) result = ReadBundleEntry(data, (ulong)bytes.LongLength, index, &entry);
                if (result != NativeResult.Ok) return null;
                var content = new byte[entry.byteCount];
                Buffer.BlockCopy(bytes, (int)entry.offset, content, 0, content.Length);
                files[index] = new LiberaFxBundleFile(entry.kind, entry.kind == 1 ? -1 : (int)entry.slot,
                    Encoding.UTF8.GetString(entry.name, (int)Math.Min(entry.nameLength, 1024u)), content);
            }
            return files;
        }
    }
}
