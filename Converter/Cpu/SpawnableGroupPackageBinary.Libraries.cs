using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// #215/#227 (shared-libraries.md §3): the library block. Content that several renderers, templates or sets carry is
// stored once, keyed by the first 16 bytes of SHA-256(kind ‖ payload); a renderer's sprite timeline in a render
// configuration is written as {"$library":"<32 hex>"}, one in a GPU block as the key, and both are expanded again when the package is read.
public static partial class SpawnableGroupPackageBinary
{
    // #215/#227: header flag: the library block follows the dependency table, before the seeds.
    private const uint HeaderLibraries = 64;
    internal const byte LibrarySpriteAnimation = 1;
    // #215: a Point Set table source (table kind 17 + key). Soft: flag byte 1; the payload is the slot (#244: u8 point kind,
    // u8[3] 0, 16-byte library id, u32 + UTF-8 library name, u32 + UTF-8 output name); the .lfxpts file holds the source.
    internal const byte LibraryPointSet = 2;
    // #351: the frames of a Vertex Animation: the bytes of its LFBK file. In the JSON they are {"base64":"..."}.
    internal const byte LibraryVertexAnimation = 3;
    // #589: the values of a sprite animation in a GPU block: numbers of 8 bytes.
    internal const byte LibrarySpriteValues = 4;
    private const byte LibrarySoft = 1;
    internal const int MaximumLibraryEntries = 4096;
    private const int MaximumLibraryPayloadBytes = 64 * 1024 * 1024;
    private static readonly byte[] SpriteAnimationKey = "\"spriteAnimation\""u8.ToArray();
    private static readonly byte[] VertexAnimationKey = "\"animationFrames\""u8.ToArray();
    private static readonly byte[] ReferenceStart = "{\"$library\":\""u8.ToArray();

    internal sealed record LibraryEntry(byte Kind, byte[] Key, byte[] Payload, bool Soft = false);

    /// <summary>The key of a library entry: the first 16 bytes of SHA-256(kind ‖ payload).</summary>
    internal static byte[] LibraryKey(byte kind, ReadOnlySpan<byte> payload)
    {
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData([kind]);
        hash.AppendData(payload);
        return hash.GetHashAndReset()[..16];
    }

    private sealed record FramesText([property: JsonPropertyName("base64")] byte[] Base64);

    /// <summary>A render configuration as an engine gives it to Core: a loaded package has its sprite timelines in place again,
    /// and a Vertex Animation (#351) stays the key of its library entry.</summary>
    public static byte[] AsLoaded(byte[] renderConfiguration) => new LibraryCollector().Extract(renderConfiguration, onlyVertexAnimations: true);

    internal sealed class LibraryCollector
    {
        private readonly Dictionary<string, LibraryEntry> _entries = new(StringComparer.Ordinal);
        public IReadOnlyList<LibraryEntry> Entries => _entries.Values.OrderBy(entry => Convert.ToHexString(entry.Key), StringComparer.Ordinal).ToArray();

        // Every "spriteAnimation": {...} and "animationFrames": {...} object outside a string becomes a reference to its entry.
        public byte[] Extract(byte[] json, bool onlyVertexAnimations = false)
        {
            if (json.Length == 0 || json.AsSpan().IndexOf(SpriteAnimationKey) < 0 && json.AsSpan().IndexOf(VertexAnimationKey) < 0) return json;
            var output = new MemoryStream(json.Length);
            var copied = 0;
            var index = 0;
            while (index < json.Length)
            {
                if (json[index] != (byte)'"') { index++; continue; }
                var end = StringEnd(json, index);
                var name = json.AsSpan(index, end - index);
                var kind = name.SequenceEqual(SpriteAnimationKey) ? LibrarySpriteAnimation : name.SequenceEqual(VertexAnimationKey) ? LibraryVertexAnimation : (byte)0;
                index = end;
                if (kind == 0 || onlyVertexAnimations && kind != LibraryVertexAnimation) continue;
                var colon = SkipSpace(json, index);
                if (colon >= json.Length || json[colon] != (byte)':') continue;
                var open = SkipSpace(json, colon + 1);
                if (open >= json.Length || json[open] != (byte)'{') continue;
                var close = ObjectEnd(json, open);
                var payload = kind == LibrarySpriteAnimation ? json.AsSpan(open, close - open).ToArray() : JsonSerializer.Deserialize<FramesText>(json.AsSpan(open, close - open))!.Base64;
                if (payload.Length > MaximumLibraryPayloadBytes)
                    throw new InvalidDataException(kind == LibrarySpriteAnimation ? "A sprite timeline is too large." : $"A Vertex Animation has more than {MaximumLibraryPayloadBytes >> 20} MB. Use fewer frames a second or a simpler model.");
                var hex = Convert.ToHexString(Add(kind, payload)).ToLowerInvariant();
                output.Write(json, copied, open - copied);
                output.Write(ReferenceStart);
                output.Write(Encoding.ASCII.GetBytes(hex + "\"}"));
                copied = close;
                index = close;
            }
            if (copied == 0) return json;
            output.Write(json, copied, json.Length - copied);
            return output.ToArray();
        }

        /// <summary>Keeps the payload, and gives its key.</summary>
        public byte[] Add(byte kind, byte[] payload)
        {
            var key = LibraryKey(kind, payload);
            _entries.TryAdd(Convert.ToHexString(key).ToLowerInvariant(), new(kind, key, payload));
            if (_entries.Count > MaximumLibraryEntries)
                throw new InvalidDataException($"A package holds at most {MaximumLibraryEntries} library entries.");
            return key;
        }
    }

    private static SpawnableGroupPackage ExtractLibraries(SpawnableGroupPackage package, out IReadOnlyList<LibraryEntry> entries)
    {
        var collector = new LibraryCollector();
        var templates = package.Templates.Select(template => template with
        {
            RenderConfiguration = collector.Extract(template.RenderConfiguration),
            GpuPrograms = GpuBlock(template.GpuContainers, template.GpuPrograms, collector)
        }).ToArray();
        var result = package with
        {
            RootRenderConfiguration = collector.Extract(package.RootRenderConfiguration),
            RootGpuPrograms = GpuBlock(package.RootGpuContainers, package.RootGpuPrograms, collector),
            Templates = Array.AsReadOnly(templates)
        };
        // #215: the Point Set library sources the CPU programs name by key.
        var all = collector.Entries.ToList();
        foreach (var points in package.PointSetLibraries)
        {
            if (!(points.Soft && points.Payload.Length == 0) && !LibraryKey(LibraryPointSet, points.Payload).AsSpan().SequenceEqual(points.Key))
                throw new InvalidDataException($"Point Set library '{points.Name}': its key does not match its content.");
            all.Add(new(LibraryPointSet, points.Key, points.Soft ? WriteSlot(points) : points.Payload, points.Soft));
        }
        if (all.Count > MaximumLibraryEntries)
            throw new InvalidDataException($"A package holds at most {MaximumLibraryEntries} library entries.");
        entries = all;
        return result;
    }

    private static void WriteLibraries(BinaryWriter writer, IReadOnlyList<LibraryEntry> entries)
    {
        WriteCount(writer, entries.Count);
        foreach (var entry in entries)
        {
            writer.Write(entry.Kind);
            writer.Write(entry.Soft ? LibrarySoft : (byte)0);
            writer.Write((byte)0);
            writer.Write((byte)0);
            writer.Write(entry.Key);
            WriteBlob(writer, entry.Payload);
        }
    }

    private static Dictionary<string, LibraryEntry> ReadLibraries(BinaryReader reader)
    {
        var count = reader.ReadUInt32();
        if (count is 0 or > MaximumLibraryEntries) throw new InvalidDataException("Invalid package library block.");
        var entries = new Dictionary<string, LibraryEntry>(StringComparer.Ordinal);
        for (var index = 0u; index < count; index++)
        {
            var kind = reader.ReadByte();
            var flags = reader.ReadByte();
            if (kind is not (LibrarySpriteAnimation or LibraryPointSet or LibraryVertexAnimation or LibrarySpriteValues) || flags > (kind == LibraryPointSet ? LibrarySoft : 0) ||
                reader.ReadByte() != 0 || reader.ReadByte() != 0)
                throw new InvalidDataException("Invalid package library entry.");
            var soft = flags == LibrarySoft;
            var key = reader.ReadBytes(16);
            var payload = ReadBlob(reader);
            if (key.Length != 16 || payload.Length == 0 || payload.Length > MaximumLibraryPayloadBytes ||
                (soft ? ReadSlot(payload, key) is null : !LibraryKey(kind, payload).AsSpan().SequenceEqual(key)) ||
                !entries.TryAdd(Convert.ToHexString(key).ToLowerInvariant(), new(kind, key, payload, soft)))
                throw new InvalidDataException("Invalid package library entry.");
        }
        return entries;
    }

    private static SpawnableGroupPackage ExpandLibraries(SpawnableGroupPackage package, Dictionary<string, LibraryEntry> entries)
    {
        var used = new HashSet<string>(StringComparer.Ordinal);
        byte[] Expand(byte[] json) => ExpandReferences(json, entries, used);
        byte[] Values(byte[] id)
        {
            var hex = Convert.ToHexString(id).ToLowerInvariant();
            if (!entries.TryGetValue(hex, out var entry) || entry.Kind != LibrarySpriteValues) throw new InvalidDataException("A package library reference names no entry.");
            used.Add(hex);
            return entry.Payload;
        }
        var templates = package.Templates.Select(template =>
        {
            var (containers, programs) = ReadGpuBlock(template.GpuPrograms, Values);
            return template with { RenderConfiguration = Expand(template.RenderConfiguration), GpuContainers = containers, GpuPrograms = programs };
        }).ToArray();
        var (rootContainers, rootPrograms) = ReadGpuBlock(package.RootGpuPrograms, Values);
        var result = package with
        {
            RootRenderConfiguration = Expand(package.RootRenderConfiguration),
            RootGpuContainers = rootContainers,
            RootGpuPrograms = rootPrograms,
            Templates = Array.AsReadOnly(templates)
        };
        if (used.Count != entries.Values.Count(entry => entry.Kind != LibraryPointSet))
            throw new InvalidDataException("A package library entry is not used.");
        // #215: Point Set sources stay keyed (the CPU programs name them); ids and names are in the dependency table.
        return result with
        {
            PointSetLibraries = entries.Values.Where(entry => entry.Kind == LibraryPointSet)
                .Select(entry => entry.Soft ? ReadSlot(entry.Payload, entry.Key)!
                    : new PointSetLibraryPayload(Guid.Empty, "", 0, false, entry.Key, entry.Payload)).ToArray()
        };
    }

    // #244: a soft library slot: what the effect reads (output, point kind, the library's attribute columns it reads) and
    // the library it was built with: u8 point kind, u8[3] 0, 16-byte id, u32 + name, u32 + output, the columns
    // (PointSetLibraryColumns encoding).
    private static byte[] WriteSlot(PointSetLibraryPayload points)
    {
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, Encoding.UTF8, true))
        {
            writer.Write(points.PointKind);
            writer.Write((byte)0);
            writer.Write((byte)0);
            writer.Write((byte)0);
            writer.Write(points.Id.ToByteArray(bigEndian: true));
            foreach (var text in new[] { points.Name, points.Output })
            {
                var bytes = Encoding.UTF8.GetBytes(text);
                if (bytes.Length is 0 or > 1024)
                    throw new InvalidDataException($"Point Set library '{points.Name}': a soft library needs a name and an output of 1 to 1024 bytes.");
                writer.Write((uint)bytes.Length);
                writer.Write(bytes);
            }
            Services.PointSets.PointSetLibraryColumns.Write(writer, points.Reads);
        }
        return stream.ToArray();
    }

    // The slot as a payload record (Payload empty: the .lfxpts file holds the source); null when malformed.
    private static PointSetLibraryPayload? ReadSlot(byte[] slot, byte[] key)
    {
        if (slot.Length < 28 || slot[0] is not (1 or 2) || slot[1] != 0 || slot[2] != 0 || slot[3] != 0) return null;
        var id = new Guid(slot.AsSpan(4, 16), bigEndian: true);
        var at = 20;
        string? Text()
        {
            if (slot.Length - at < 4) return null;
            var length = BitConverter.ToUInt32(slot, at);
            at += 4;
            if (length is 0 or > 1024 || slot.Length - at < length) return null;
            var text = Encoding.UTF8.GetString(slot, at, (int)length);
            at += (int)length;
            return text;
        }
        var name = Text();
        var output = Text();
        if (name is null || output is null || at >= slot.Length) return null;
        using var reader = new BinaryReader(new MemoryStream(slot, at, slot.Length - at));
        IReadOnlyList<PointAttributeColumns.Column> reads;
        try { reads = Services.PointSets.PointSetLibraryColumns.Read(reader); }
        catch (Exception error) when (error is InvalidDataException or EndOfStreamException) { return null; }
        if (reader.BaseStream.Position != reader.BaseStream.Length) return null;
        return new PointSetLibraryPayload(id, name, 0, true, key, []) { Output = output, PointKind = slot[0], Reads = reads };
    }

    internal static byte[] ExpandReferences(byte[] json, Dictionary<string, LibraryEntry> entries, HashSet<string> used)
    {
        if (json.Length == 0 || json.AsSpan().IndexOf(ReferenceStart) < 0) return json;
        var output = new MemoryStream(json.Length * 2);
        var copied = 0;
        var index = 0;
        while (index < json.Length)
        {
            var at = json.AsSpan(index).IndexOf(ReferenceStart);
            if (at < 0) break;
            var start = index + at;
            var hexStart = start + ReferenceStart.Length;
            if (hexStart + 34 > json.Length || json[hexStart + 32] != (byte)'"' || json[hexStart + 33] != (byte)'}')
                throw new InvalidDataException("Invalid package library reference.");
            var hex = Encoding.ASCII.GetString(json, hexStart, 32);
            if (!entries.TryGetValue(hex, out var entry) || entry.Kind is LibraryPointSet or LibrarySpriteValues)
                throw new InvalidDataException("A package library reference names no entry.");
            used.Add(hex);
            output.Write(json, copied, start - copied);
            output.Write(entry.Kind == LibraryVertexAnimation ? JsonSerializer.SerializeToUtf8Bytes(new FramesText(entry.Payload)) : entry.Payload);
            copied = index = hexStart + 34;
        }
        output.Write(json, copied, json.Length - copied);
        return output.ToArray();
    }

    private static int StringEnd(byte[] json, int quote)
    {
        for (var index = quote + 1; index < json.Length; index++)
        {
            if (json[index] == (byte)'\\') { index++; continue; }
            if (json[index] == (byte)'"') return index + 1;
        }
        throw new InvalidDataException("Unterminated JSON string.");
    }

    private static int SkipSpace(byte[] json, int index)
    {
        while (index < json.Length && json[index] is (byte)' ' or (byte)'\t' or (byte)'\r' or (byte)'\n') index++;
        return index;
    }

    private static int ObjectEnd(byte[] json, int open)
    {
        var depth = 0;
        for (var index = open; index < json.Length; index++)
        {
            switch (json[index])
            {
                case (byte)'"': index = StringEnd(json, index) - 1; break;
                case (byte)'{' or (byte)'[': depth++; break;
                case (byte)'}' or (byte)']':
                    if (--depth == 0) return index + 1;
                    break;
            }
        }
        throw new InvalidDataException("Unterminated JSON object.");
    }
}
