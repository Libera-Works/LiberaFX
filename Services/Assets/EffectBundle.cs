using System.Text;
using LiberaFx.Services.PointSets;

namespace LiberaFx.Services.Assets;

/// <summary>
/// #244 (docs/design/shared-libraries.md §5.4): one effect package and the soft Point Set libraries it reads, in one file
/// (<c>Name.&lt;engine&gt;.lfxbundle</c>). Dropped into an engine, it becomes the effect asset (in the drop folder) and one
/// library asset per .lfxpts (in the project's library folder, as <c>&lt;Library&gt;.&lt;Output&gt;.&lt;id&gt;.lfxpts</c>),
/// and the effect is bound to them. An existing library file of that name is reused, or replaced when the bundle's
/// revision is newer; nothing is searched.
/// Format: "LFXB", u32 version 1, u32 entry count, then per entry u8 kind (1 the effect, first and once; 2 a library),
/// u8[3] 0, u32 slot (the effect's soft library slot the library fills; 0xFFFFFFFF for the effect), u32 + UTF-8 file name
/// (1..1024 bytes, no folders), u32 + the file's bytes.
/// </summary>
public static class EffectBundle
{
    public const string FileExtension = ".lfxbundle";
    public const byte EffectKind = 1, LibraryKind = 2;
    public const uint NoSlot = uint.MaxValue;
    private static readonly byte[] Signature = "LFXB"u8.ToArray();
    private const uint Version = 1;
    private const int MaximumEntries = 4097;
    private const int MaximumNameBytes = 1024;

    public sealed record Entry(byte Kind, uint Slot, string FileName, byte[] Bytes);

    /// <summary>The bundle of one exported package: the effect, then each soft library in slot order.</summary>
    public static byte[] Write(EnginePackageExport.EnginePackage package) =>
        Write([new Entry(EffectKind, NoSlot, package.FileName, package.Bytes),
            .. package.Libraries.Select((library, slot) => new Entry(LibraryKind, (uint)slot, library.BundleName, library.Bytes))]);

    public static byte[] Write(IReadOnlyList<Entry> entries)
    {
        Validate(entries);
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, Encoding.UTF8, true))
        {
            writer.Write(Signature);
            writer.Write(Version);
            writer.Write((uint)entries.Count);
            foreach (var entry in entries)
            {
                writer.Write(entry.Kind);
                writer.Write((byte)0);
                writer.Write((byte)0);
                writer.Write((byte)0);
                writer.Write(entry.Slot);
                var name = Encoding.UTF8.GetBytes(entry.FileName);
                writer.Write((uint)name.Length);
                writer.Write(name);
                writer.Write((uint)entry.Bytes.Length);
                writer.Write(entry.Bytes);
            }
        }
        return stream.ToArray();
    }

    public static IReadOnlyList<Entry> Read(byte[] bytes)
    {
        using var reader = new BinaryReader(new MemoryStream(bytes), Encoding.UTF8);
        try
        {
            if (!reader.ReadBytes(4).AsSpan().SequenceEqual(Signature) || reader.ReadUInt32() != Version)
                throw new InvalidDataException("Not a LIBERA FX bundle (.lfxbundle).");
            var count = reader.ReadUInt32();
            if (count is 0 or > MaximumEntries) throw new InvalidDataException("Invalid bundle entry count.");
            var entries = new List<Entry>();
            for (var index = 0u; index < count; index++)
            {
                var kind = reader.ReadByte();
                if (reader.ReadByte() != 0 || reader.ReadByte() != 0 || reader.ReadByte() != 0)
                    throw new InvalidDataException("Invalid bundle entry.");
                var slot = reader.ReadUInt32();
                var nameLength = reader.ReadUInt32();
                if (nameLength is 0 or > MaximumNameBytes) throw new InvalidDataException("Invalid bundle file name.");
                var name = Encoding.UTF8.GetString(reader.ReadBytes((int)nameLength));
                var length = reader.ReadUInt32();
                if (length == 0 || length > reader.BaseStream.Length - reader.BaseStream.Position)
                    throw new InvalidDataException("Invalid bundle file.");
                entries.Add(new Entry(kind, slot, name, reader.ReadBytes((int)length)));
            }
            if (reader.BaseStream.Position != reader.BaseStream.Length) throw new InvalidDataException("Invalid bundle: trailing bytes.");
            Validate(entries);
            return entries;
        }
        catch (EndOfStreamException)
        {
            throw new InvalidDataException("Truncated bundle.");
        }
    }

    private static void Validate(IReadOnlyList<Entry> entries)
    {
        if (entries.Count is 0 or > MaximumEntries || entries[0].Kind != EffectKind || entries[0].Slot != NoSlot)
            throw new InvalidDataException("A bundle starts with its one effect.");
        var slots = new HashSet<uint>();
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        for (var index = 0; index < entries.Count; index++)
        {
            var entry = entries[index];
            if ((index == 0) != (entry.Kind == EffectKind) || entry.Kind is not (EffectKind or LibraryKind) ||
                (entry.Kind == LibraryKind && (entry.Slot == NoSlot || !slots.Add(entry.Slot))) || entry.Bytes.Length == 0)
                throw new InvalidDataException("Invalid bundle entry: one effect first, then one library per slot.");
            var bytes = Encoding.UTF8.GetByteCount(entry.FileName);
            if (bytes is 0 or > MaximumNameBytes || entry.FileName != Path.GetFileName(entry.FileName) || !names.Add(entry.FileName) ||
                !entry.FileName.EndsWith(entry.Kind == EffectKind ? Converter.Cpu.EffectBinary.FileExtension : PointSetLibrary.ContainerExtension,
                    StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException($"Invalid bundle file name '{entry.FileName}'.");
        }
    }
}
