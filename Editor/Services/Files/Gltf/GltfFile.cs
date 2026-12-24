using System.Buffers.Binary;
using System.Text.Json;

namespace LiberaFx.Services.Files;

/// <summary>
/// Reads the parts of glTF 2.0 that hold shapes and movement: buffers, accessors, nodes and meshes, of a .glb or of a .gltf with its side
/// files. The file is untrusted: every count and place is checked before memory is taken, and every fault is an
/// <see cref="InvalidDataException"/> that names the place. Nothing here knows effects: who reads a file takes what it needs.
/// Numbers are in the space of the file: metres, right-handed, up +Y, a model looks along +Z.
/// </summary>
public sealed partial class GltfFile
{
    /// <summary>For the file and for all its side files together.</summary>
    public const long MaxBytes = 256L << 20;
    private const uint Magic = 0x46546C67, JsonChunk = 0x4E4F534A, BinaryChunk = 0x004E4942;

    private readonly JsonDocument _document;
    private readonly byte[] _binary;
    private readonly Func<string, byte[]?>? _sideFile;
    private readonly byte[]?[] _buffers;
    private readonly (string? Uri, long Length)[] _bufferSources;
    private readonly View[] _views;
    private readonly Accessor[] _accessors;
    private readonly System.Numerics.Vector4[] _colors;
    private long _sideBytes;

    private readonly record struct View(int Buffer, long Offset, long Length, int Stride, string? Packed);

    /// <summary>The JSON of the file, for what this class does not read.</summary>
    public JsonElement Root => _document.RootElement;
    public IReadOnlyList<GltfNode> Nodes { get; }
    public IReadOnlyList<GltfMesh> Meshes { get; }
    /// <summary>The nodes of the file's scene, parents before children, always in the same order.</summary>
    public IReadOnlyList<int> SceneNodes { get; }

    /// <summary>Whether the first bytes are those of a binary glTF (.glb).</summary>
    public static bool IsBinary(ReadOnlySpan<byte> bytes) => bytes.Length >= 4 && BinaryPrimitives.ReadUInt32LittleEndian(bytes) == Magic;

    /// <summary>Reads a file and, when it names them, the side files next to it.</summary>
    public static GltfFile Load(string path)
    {
        path = Path.GetFullPath(path);
        return Read(Bytes(path), name => SidePath(path, name) is var side && File.Exists(side) ? Bytes(side) : null);

        static byte[] Bytes(string path)
        {
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            if (stream.Length > MaxBytes) throw TooBig();
            var bytes = new byte[stream.Length];
            stream.ReadExactly(bytes);
            return bytes;
        }
    }

    /// <summary>Where a side file of <paramref name="path"/> lies: in its folder or below it, never elsewhere.</summary>
    public static string SidePath(string path, string name)
    {
        var folder = Path.GetDirectoryName(Path.GetFullPath(path))! + Path.DirectorySeparatorChar;
        var side = Path.GetFullPath(Path.Combine(folder, name));
        return side.StartsWith(folder, StringComparison.Ordinal) ? side : throw GltfJson.Fault("buffers", $"'{name}' lies outside the folder of the file.");
    }

    /// <summary>The names of the files next to a .gltf that hold its buffers, in the order of the file; none for a .glb that has everything.</summary>
    public IReadOnlyList<string> SideNames() => [.. _bufferSources.Select((source, index) => (source.Uri, Where: $"buffers[{index}]"))
        .Where(source => source.Uri is not null && !source.Uri.StartsWith("data:", StringComparison.OrdinalIgnoreCase))
        .Select(source => SideName(source.Uri!, source.Where)).Distinct(StringComparer.Ordinal)];

    /// <summary><paramref name="sideFile"/> gives the bytes of a file next to a .gltf, by a plain relative name, or null when it is not there.</summary>
    public static GltfFile Read(byte[] bytes, Func<string, byte[]?>? sideFile = null)
    {
        if (bytes.LongLength > MaxBytes) throw TooBig();
        var (json, binary) = IsBinary(bytes) ? Chunks(bytes) : (bytes.AsMemory(), []);
        if (json.Span.StartsWith("\uFEFF"u8)) json = json[3..];
        JsonDocument document;
        try { document = JsonDocument.Parse(json); }
        // The message of the exception can quote the whole rest of the file.
        catch (JsonException exception) { throw new InvalidDataException($"glTF: the JSON of the file is damaged in line {exception.LineNumber + 1}, at byte {exception.BytePositionInLine}.", exception); }
        // Text that is no Unicode shows itself only when it is read.
        try { return new(document, binary, sideFile); }
        catch (InvalidOperationException exception) { throw new InvalidDataException("glTF: the JSON of the file holds damaged text.", exception); }
    }

    private GltfFile(JsonDocument document, byte[] binary, Func<string, byte[]?>? sideFile)
    {
        (_document, _binary, _sideFile) = (document, binary, sideFile);
        if (Root.ValueKind != JsonValueKind.Object) throw GltfJson.Fault("the file", "it is not a glTF.");
        var asset = GltfJson.Object(Root, "asset", "the file") ?? throw GltfJson.Fault("the file", "it is not a glTF: 'asset' is missing.");
        var version = GltfJson.Text(asset, "version", "asset") ?? "";
        if (!version.StartsWith("2.", StringComparison.Ordinal) || GltfJson.Text(asset, "minVersion", "asset") is { } least && least != "2.0")
            throw GltfJson.Fault("asset", $"version '{version}' is not read, only 2.0.");
        Extensions();
        _bufferSources = [.. GltfJson.Items(Root, "buffers", "the file").Select(item =>
            (GltfJson.Text(item.Value, "uri", item.Where), (long)GltfJson.Int(item.Value, "byteLength", item.Where)))];
        _buffers = new byte[]?[_bufferSources.Length];
        _views = [.. GltfJson.Items(Root, "bufferViews", "the file").Select(ReadView)];
        _accessors = [.. GltfJson.Items(Root, "accessors", "the file").Select(ReadAccessor)];
        _colors = [.. GltfJson.Items(Root, "materials", "the file").Select(ReadColor)];
        Meshes = [.. GltfJson.Items(Root, "meshes", "the file").Select(ReadMesh)];
        Nodes = ReadNodes();
        SceneNodes = ReadScene();
    }

    private static (ReadOnlyMemory<byte> Json, byte[] Binary) Chunks(byte[] bytes)
    {
        uint At(long at) => BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan((int)at));
        if (bytes.Length < 20) throw GltfJson.Fault("the head", "the file ends too early.");
        if (At(4) != 2) throw GltfJson.Fault("the head", $"version {At(4)} is not read, only 2.");
        long end = At(8);
        if (end > bytes.Length) throw GltfJson.Fault("the head", $"the file should have {end} bytes and has {bytes.Length}.");
        ReadOnlyMemory<byte> json = default;
        byte[] binary = [];
        var chunk = 0;
        for (long at = 12; at + 8 <= end; chunk++)
        {
            long length = At(at), start = at + 8;
            var kind = At(at + 4);
            if (length > end - start) throw GltfJson.Fault($"chunk {chunk}", "the file ends before the chunk does.");
            if (chunk == 0 != (kind == JsonChunk)) throw GltfJson.Fault($"chunk {chunk}", "the first chunk, and only that one, is the JSON.");
            if (chunk == 0) json = bytes.AsMemory((int)start, (int)length);
            else if (chunk == 1 && kind == BinaryChunk) binary = bytes[(int)start..(int)(start + length)];
            at = start + length;
        }
        return chunk == 0 ? throw GltfJson.Fault("the head", "the file has no JSON.") : (json, binary);
    }

    // What a file needs and nobody here knows would give wrong shapes; what only colours surfaces does no harm.
    private void Extensions()
    {
        foreach (var (item, where) in GltfJson.Items(Root, "extensionsRequired", "the file"))
        {
            var name = item.ValueKind == JsonValueKind.String ? item.GetString()! : throw GltfJson.Fault(where, "a name is text.");
            if (name == "KHR_mesh_quantization" || name == "KHR_lights_punctual" || name.StartsWith("KHR_materials_", StringComparison.Ordinal) ||
                name.StartsWith("KHR_texture_", StringComparison.Ordinal) || name.StartsWith("EXT_texture_", StringComparison.Ordinal)) continue;
            throw Packed(name);
        }
    }

    private static InvalidDataException Packed(string extension) => new(extension is "KHR_draco_mesh_compression" or "EXT_meshopt_compression" or "KHR_meshopt_compression"
        ? $"glTF: the shapes in the file are compressed ({extension}), which is not read. Export the file without compression."
        : $"glTF: the file needs '{GltfJson.Short(extension)}', which is not read.");

    private static InvalidDataException TooBig() => new($"glTF: at most {MaxBytes >> 20} MB are read, side files included.");

    // ---- buffers ----

    private View ReadView((JsonElement Value, string Where) item)
    {
        var (value, where) = item;
        var buffer = GltfJson.Index(value, "buffer", where, _buffers.Length);
        long offset = GltfJson.Int(value, "byteOffset", where, 0), length = GltfJson.Int(value, "byteLength", where);
        var stride = GltfJson.Int(value, "byteStride", where, 0);
        if (offset + length > _bufferSources[buffer].Length) throw GltfJson.Fault(where, $"it ends behind the end of buffer {buffer}.");
        string? packed = null;
        if (GltfJson.Object(value, "extensions", where) is { } extensions)
            foreach (var name in (string[])["EXT_meshopt_compression", "KHR_meshopt_compression"])
                if (extensions.TryGetProperty(name, out _)) packed = name;
        return new(buffer, offset, length, stride, packed);
    }

    private ReadOnlySpan<byte> ViewBytes(int index)
    {
        var view = _views[index];
        return Buffer(view).AsSpan((int)view.Offset, (int)view.Length);
    }

    // A buffer is fetched when somebody needs it: one with pictures only never is.
    private byte[] Buffer(View view)
    {
        if (_buffers[view.Buffer] is { } known) return known;
        var (uri, length) = _bufferSources[view.Buffer];
        var where = $"buffers[{view.Buffer}]";
        byte[] bytes;
        if (uri is null)
        {
            if (view.Buffer != 0 || _binary.Length == 0) throw view.Packed is { } packed ? Packed(packed) : GltfJson.Fault(where, "it has no data.");
            bytes = _binary;
        }
        else if (uri.StartsWith("data:", StringComparison.OrdinalIgnoreCase))
        {
            var comma = uri.IndexOf(',');
            if (comma < 0 || !uri.AsSpan(0, comma).EndsWith(";base64", StringComparison.OrdinalIgnoreCase)) throw GltfJson.Fault(where, "its data is not base64.");
            var text = uri.AsSpan(comma + 1);
            bytes = new byte[text.Length / 4 * 3 + 3];
            if (!Convert.TryFromBase64Chars(text, bytes, out var written)) throw GltfJson.Fault(where, "its base64 is damaged.");
            Array.Resize(ref bytes, written);
        }
        else
        {
            var name = SideName(uri, where);
            bytes = _sideFile?.Invoke(name) ?? throw GltfJson.Fault(where, $"the file '{GltfJson.Short(name)}' is not there. It belongs next to the .gltf.");
            if ((_sideBytes += bytes.LongLength) > MaxBytes) throw TooBig();
        }
        if (bytes.LongLength < length) throw GltfJson.Fault(where, $"it should have {length} bytes and has {bytes.LongLength}.");
        return _buffers[view.Buffer] = bytes;
    }

    // Only a file in the same folder or below it: no address, no drive, no way up.
    private static string SideName(string uri, string where)
    {
        var name = Uri.UnescapeDataString(uri);
        if (name.Length is 0 or > 1024 || name.Any(letter => letter is ':' or '\\' or '?' or '#' or '*' or '|' or '<' or '>' or '"' || char.IsControl(letter)) ||
            name.Split('/').Any(part => part.Length == 0 || part.Trim(' ', '.').Length == 0))
            throw GltfJson.Fault(where, $"'{GltfJson.Short(name)}' is not a file next to the .gltf, and nothing else is read.");
        return name;
    }
}
