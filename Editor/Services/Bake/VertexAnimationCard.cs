using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Files;

namespace LiberaFx.Services.Bake;

/// <summary>What a card remembers of its file beside the frames; small, so that nobody has to decode the frames to show it.</summary>
public sealed record VertexAnimationInfo(string Hash, string Clip, string[] Clips, bool Pieces, int Vertices, int Triangles, int PieceCount,
    int Frames, float FrameRate, bool Loop, float Seconds, long TextureBytes, float[] Size);

/// <summary>
/// The card Vertex Animation (#351): a model that moves, read from a .glb. Its settings and its frames always belong together: whoever
/// changes a setting that the frames depend on reads the file again (<see cref="Read"/>).
/// </summary>
internal static class VertexAnimationCard
{
    public const string NodeKind = VertexAnimationPins.NodeType;
    public const string FileParameter = "file", ClipParameter = "clip", RateParameter = "frameRate", LoopParameter = "loop",
        StartParameter = "start", DataParameter = "animationData", InfoParameter = "animationInfo";
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);

    public static bool Is(GraphNodeKind kind) => VertexAnimationPins.Is(kind);

    /// <summary>Whether a change of this parameter needs the file again. Loop is one: a loop stores its first frame only once.</summary>
    public static bool IsSetting(string parameter) => parameter is FileParameter or ClipParameter or RateParameter or LoopParameter;

    /// <summary>Whether the file decides if the animation is a loop: it is one when it ends as it began.</summary>
    public static bool LoopsByItself(GraphNodeSnapshot node) => Text(node, LoopParameter) == "auto";

    public static string File(GraphNodeSnapshot node) => Text(node, FileParameter).Trim();

    public static VertexAnimationInfo? Info(GraphNodeSnapshot node)
    {
        if (Text(node, InfoParameter) is not { Length: > 0 } text) return null;
        try
        {
            return JsonSerializer.Deserialize<VertexAnimationInfo>(text, Json) is { Hash: not null, Clip: not null, Clips: not null, Size.Length: 3 } info ? info : null;
        }
        catch (JsonException) { return null; }
    }

    /// <summary>The file of the frames (LFBK), or null when none is read.</summary>
    public static byte[]? Data(GraphNodeSnapshot node)
    {
        if (PointSetTable.EffectiveValue(node, DataParameter) is not { ValueKind: JsonValueKind.String } data || data.ValueEquals("")) return null;
        return data.TryGetBytesFromBase64(out var bytes) ? bytes : throw new InvalidDataException($"The frames of '{node.Name}' are damaged. Press Read Again.");
    }

    /// <summary>
    /// The card with the frames of its file, taken with its settings; without a file, the card without frames.
    /// <paramref name="folder"/> is the project's: a path without a drive starts there.
    /// </summary>
    public static GraphNodeSnapshot Read(GraphNodeSnapshot node, string? folder, string library)
    {
        var file = File(node);
        if (file.Length == 0) return With(node, (DataParameter, NodeParameter.BakedDataType, ""), (InfoParameter, "string", ""));
        var (model, hash) = VertexAnimationSource.Get(PointSets.Files.PointFileCard.FullPath(file, folder));
        return With(node, model, hash, library);
    }

    /// <summary>The card with the frames of a model that is read already.</summary>
    public static GraphNodeSnapshot With(GraphNodeSnapshot node, AnimatedModel model, string hash, string library)
    {
        if (model.Clips.Count == 0) throw new InvalidDataException("The file has no animation.");
        var name = Text(node, ClipParameter);
        var clip = name.Length == 0 ? model.Clips[0] : model.Clips.FirstOrDefault(clip => clip.Name == name)
            ?? throw new InvalidDataException($"The file has no animation '{name}'. It has: {string.Join(", ", model.Clips.Take(12).Select(clip => clip.Name))}.");
        var rate = PointSetTable.EffectiveValue(node, RateParameter) is { ValueKind: JsonValueKind.Number } number ? number.GetSingle() : 0;
        bool? loop = Text(node, LoopParameter) switch
        {
            "auto" => null, "on" => true, "off" => false,
            var other => throw new InvalidDataException($"'{other}' is no loop setting. Use auto, on or off.")
        };
        var frames = VertexAnimationSampler.Sample(model, clip, rate, loop);
        var source = SHA256.HashData(Encoding.UTF8.GetBytes(FormattableString.Invariant($"{hash} {rate:R} {loop} {clip.Name}")));
        var bytes = VertexAnimationFile.Make(frames, source, library);
        using var made = VertexAnimationFile.Read(bytes, library);
        var about = made.Info;
        var info = new VertexAnimationInfo(hash, clip.Name, [.. model.Clips.Select(clip => clip.Name)], about.Pieces, about.Vertices, about.Triangles, about.PieceCount,
            about.Frames, about.FrameRate, about.Loop, about.Seconds, about.TextureBytes, [.. about.BoundsMax.Zip(about.BoundsMin, (high, low) => high - low)]);
        return With(node, (DataParameter, NodeParameter.BakedDataType, Convert.ToBase64String(bytes)), (InfoParameter, "string", JsonSerializer.Serialize(info, Json)));
    }

    /// <summary>The card with another file; the animation is the first one of it.</summary>
    public static GraphNodeSnapshot WithFile(GraphNodeSnapshot node, string file) => With(node, (FileParameter, "string", file), (ClipParameter, "string", ""));

    /// <summary>The card whose copies start together, or each at its own place of the loop.</summary>
    public static GraphNodeSnapshot WithStart(GraphNodeSnapshot node, bool random) => With(node, (StartParameter, "string", random ? "random" : "together"));

    /// <summary>
    /// The picture of the card: the frame in the middle of the movement, because the first one of a breaking box shows a whole box.
    /// Null without frames.
    /// </summary>
    public static Procedural.ProceduralMeshPreviewFrame? Picture(GraphNodeSnapshot node, string library)
    {
        if (Data(node) is not { } bytes) return null;
        using var file = VertexAnimationFile.Read(bytes, library);
        return file.Pose((file.Info.Frames - 1) / 2);
    }

    private static string Text(GraphNodeSnapshot node, string id) =>
        PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";

    internal static GraphNodeSnapshot With(GraphNodeSnapshot node, params (string Id, string Type, object Value)[] values)
    {
        var parameters = node.Parameters?.ToList() ?? [];
        foreach (var (id, type, value) in values)
        {
            var updated = new NodeParameterSnapshot(id, type, JsonSerializer.SerializeToElement(value));
            var index = parameters.FindIndex(parameter => parameter.Id == id);
            if (index < 0) parameters.Add(updated);
            else parameters[index] = updated;
        }
        return node with { Parameters = parameters };
    }
}

/// <summary>The last file that was read, so that another frame rate does not read it from the disk again.</summary>
internal static class VertexAnimationSource
{
    public const string Extension = ".glb";
    private static readonly Lock Gate = new();
    private static (string Path, DateTime Written, long Length, AnimatedModel Model, string Hash)? _last;

    public static (AnimatedModel Model, string Hash) Get(string path)
    {
        if (!Path.GetExtension(path).Equals(Extension, StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException($"Only {Extension} files are read.");
        var file = new FileInfo(path);
        if (!file.Exists) throw new FileNotFoundException($"The file '{path}' is not there.", path);
        lock (Gate)
            if (_last is { } last && last.Path == path && last.Written == file.LastWriteTimeUtc && last.Length == file.Length) return (last.Model, last.Hash);
        if (file.Length > GltfFile.MaxBytes) throw new InvalidDataException($"The file has {file.Length >> 20} MB. At most {GltfFile.MaxBytes >> 20} MB are read.");
        var bytes = System.IO.File.ReadAllBytes(path);
        var hash = Convert.ToHexString(SHA256.HashData(bytes));
        var model = GltfAnimatedModel.Read(GltfFile.Read(bytes));
        lock (Gate) _last = (path, file.LastWriteTimeUtc, file.Length, model, hash);
        return (model, hash);
    }

    /// <summary>Whether the file at a path is still the one with this hash; null when it is not there.</summary>
    public static bool? IsSame(string path, string hash)
    {
        try { return Get(path).Hash == hash; }
        catch (InvalidDataException) { return false; } // something else is there now
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException) { return null; }
    }
}
