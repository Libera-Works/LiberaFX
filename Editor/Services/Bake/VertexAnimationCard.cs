using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Files;

namespace LiberaFx.Services.Bake;

/// <summary>What a card remembers of its file beside the frames; small, so that nobody has to decode the frames to show it.</summary>
public sealed record VertexAnimationInfo(string Hash, string Clip, string[] Clips, bool Pieces, int Vertices, int Triangles, int PieceCount,
    int Frames, float FrameRate, bool Loop, float Seconds, long TextureBytes, float[] Size)
{
    /// <summary>Finished textures: their layout as <see cref="FinishedAnimationLayout.ToString"/> writes it; null for an animated file.</summary>
    public string? Layout { get; init; }
    /// <summary>As in <see cref="FinishedAnimationResult"/>.</summary>
    public bool Unsure { get; init; }
    public bool Scaled { get; init; }
    public bool EitherWay { get; init; }
}

/// <summary>
/// The card Vertex Animation (#351): a model that moves, read from a .glb. Its settings and its frames always belong together: whoever
/// changes a setting that the frames depend on reads the file again (<see cref="Read"/>).
/// </summary>
internal static class VertexAnimationCard
{
    public const string NodeKind = VertexAnimationPins.NodeType;
    public const string FileParameter = "file", ClipParameter = "clip", RateParameter = "frameRate", LoopParameter = "loop",
        StartParameter = "start", DataParameter = "animationData", InfoParameter = "animationInfo";
    /// <summary>Finished textures of another tool (docs/design/vat-model.md, section 4): the .exr of the places, and of the normals or rotations.</summary>
    public const string PlacesParameter = "textureFile", SecondParameter = "textureSecond", MovementParameter = "textureMovement", FramesParameter = "textureFrames",
        LowParameter = "textureLow", HighParameter = "textureHigh", LayoutParameter = "textureLayout";
    private static readonly string[] Settings = [FileParameter, ClipParameter, RateParameter, LoopParameter, PlacesParameter, SecondParameter, MovementParameter,
        FramesParameter, LowParameter, HighParameter, LayoutParameter];
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);

    public static bool Is(GraphNodeKind kind) => VertexAnimationPins.Is(kind);

    /// <summary>Whether a change of this parameter needs the file again. Loop is one: a loop stores its first frame only once.</summary>
    public static bool IsSetting(string parameter) => Settings.Contains(parameter);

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
        if (Text(node, PlacesParameter).Trim().Length > 0) return Finished(node, folder, library);
        var (model, hash) = VertexAnimationSource.Get(PointSets.Files.PointFileCard.FullPath(file, folder));
        return With(node, model, hash, library);
    }

    /// <summary>The card with the frames of a model that is read already.</summary>
    public static GraphNodeSnapshot With(GraphNodeSnapshot node, AnimatedModel model, string hash, string library)
    {
        if (model.Clips.Count == 0) throw new InvalidDataException("The file has no animation. When its movement is in .exr textures, choose them together with it.");
        var name = Text(node, ClipParameter);
        var clip = name.Length == 0 ? model.Clips[0] : model.Clips.FirstOrDefault(clip => clip.Name == name)
            ?? throw new InvalidDataException($"The file has no animation '{name}'. It has: {string.Join(", ", model.Clips.Take(12).Select(clip => clip.Name))}.");
        var rate = Number(node, RateParameter);
        var loop = Loop(node);
        var frames = VertexAnimationSampler.Sample(model, clip, rate, loop);
        var source = SHA256.HashData(Encoding.UTF8.GetBytes(FormattableString.Invariant($"{hash} {rate:R} {loop} {clip.Name}")));
        return Made(node, frames, source, library, about => About(about, hash, clip.Name, [.. model.Clips.Select(clip => clip.Name)]));
    }

    // The mesh of the .glb with the frames of the textures.
    private static GraphNodeSnapshot Finished(GraphNodeSnapshot node, string? folder, string library)
    {
        var files = Files(node, folder);
        var movement = Text(node, MovementParameter);
        if (movement is not ("vertices" or "pieces")) throw new InvalidDataException($"'{movement}' is no movement. Use vertices or pieces.");
        float low = Number(node, LowParameter), high = Number(node, HighParameter);
        var frames = Number(node, FramesParameter);
        var layout = Text(node, LayoutParameter).Trim();
        var answers = new FinishedAnimationAnswers(movement == "pieces", Number(node, RateParameter), frames > 0 ? (int)frames : null, Loop(node),
            low == 0 && high == 0 ? null : (low, high), layout is "" or "auto" ? null : FinishedAnimationLayout.Parse(layout));
        var mesh = VertexAnimationSampler.Resting(VertexAnimationSource.Get(files[0]).Model);
        var result = FinishedAnimation.Read(mesh, VertexAnimationSource.Picture(files[1]), files.Length > 2 ? VertexAnimationSource.Picture(files[2]) : null, answers);
        var hash = VertexAnimationSource.Hash(files);
        var source = SHA256.HashData(Encoding.UTF8.GetBytes(FormattableString.Invariant($"{hash} {answers}")));
        return Made(node, result.Animation, source, library, about => About(about, hash, "", []) with
        { Layout = result.Layout.ToString(), Unsure = !result.Sure, Scaled = result.Scaled, EitherWay = result.EitherWay });
    }

    /// <summary>The files of the card with their full paths: the model, then its textures.</summary>
    public static string[] Files(GraphNodeSnapshot node, string? folder) =>
        [.. new[] { File(node), Text(node, PlacesParameter).Trim(), Text(node, PlacesParameter).Trim().Length > 0 ? Text(node, SecondParameter).Trim() : "" }
            .Where(file => file.Length > 0).Select(file => PointSets.Files.PointFileCard.FullPath(file, folder))];

    private static bool? Loop(GraphNodeSnapshot node) => Text(node, LoopParameter) switch
    {
        "auto" => null, "on" => true, "off" => false,
        var other => throw new InvalidDataException($"'{other}' is no loop setting. Use auto, on or off.")
    };

    private static float Number(GraphNodeSnapshot node, string id) =>
        PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.Number } number ? number.GetSingle() : 0;

    private static VertexAnimationInfo About(VertexAnimationFile.Details about, string hash, string clip, string[] clips) => new(hash, clip, clips, about.Pieces,
        about.Vertices, about.Triangles, about.PieceCount, about.Frames, about.FrameRate, about.Loop, about.Seconds, about.TextureBytes,
        [.. about.BoundsMax.Zip(about.BoundsMin, (high, low) => high - low)]);

    private static GraphNodeSnapshot Made(GraphNodeSnapshot node, VertexAnimationFrames frames, byte[] source, string library, Func<VertexAnimationFile.Details, VertexAnimationInfo> describe)
    {
        var bytes = VertexAnimationFile.Make(frames, source, library);
        using var made = VertexAnimationFile.Read(bytes, library);
        var info = describe(made.Info);
        return With(node, (DataParameter, NodeParameter.BakedDataType, Convert.ToBase64String(bytes)), (InfoParameter, "string", JsonSerializer.Serialize(info, Json)));
    }

    /// <summary>The card with another file; the animation is the first one of it, and textures of the old file do not belong to it.</summary>
    public static GraphNodeSnapshot WithFile(GraphNodeSnapshot node, string file) => WithTextures(With(node, (FileParameter, "string", file), (ClipParameter, "string", "")), []);

    /// <summary>
    /// The card with the finished textures of its model, none to two. The name tells which one holds the rotations or normals; the author
    /// can swap them. Everything that was said about other textures starts again.
    /// </summary>
    public static GraphNodeSnapshot WithTextures(GraphNodeSnapshot node, IReadOnlyList<string> textures)
    {
        if (textures.Count > 2) throw new InvalidDataException("Choose one or two .exr files: the places, and the normals or rotations.");
        static bool Has(string file, params string[] words) => words.Any(word => Path.GetFileNameWithoutExtension(file).Contains(word, StringComparison.OrdinalIgnoreCase));
        static bool Turns(string file) => Has(file, "rot", "quat", "orient");
        var sorted = textures.Order(StringComparer.OrdinalIgnoreCase).OrderBy(file => Turns(file) || Has(file, "norm", "nrm")).ToArray();
        // An empty card stays as it was made.
        if (sorted.Length == 0 && Text(node, PlacesParameter).Length == 0) return node;
        return With(node, (PlacesParameter, "string", sorted.ElementAtOrDefault(0) ?? ""), (SecondParameter, "string", sorted.ElementAtOrDefault(1) ?? ""),
            (MovementParameter, "string", sorted.Length == 2 && Turns(sorted[1]) ? "pieces" : "vertices"), (FramesParameter, "int", 0),
            (LowParameter, "float", 0), (HighParameter, "float", 0), (LayoutParameter, "string", "auto"));
    }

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
    public const string Extension = ".glb", TextureExtension = ".exr";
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

    /// <summary>A picture of finished textures. It is not kept: it can be large, and a layout is seldom changed.</summary>
    public static ExrFile Picture(string path)
    {
        var file = Checked(path);
        if (file.Length > ExrFile.MaxBytes) throw new InvalidDataException($"The file has {file.Length >> 20} MB. At most {ExrFile.MaxBytes >> 20} MB are read.");
        return ExrFile.Read(System.IO.File.ReadAllBytes(path));
    }

    private static FileInfo Checked(string path)
    {
        if (!Path.GetExtension(path).Equals(TextureExtension, StringComparison.OrdinalIgnoreCase)) throw new InvalidDataException($"Only {TextureExtension} textures are read.");
        var file = new FileInfo(path);
        return file.Exists ? file : throw new FileNotFoundException($"The file '{path}' is not there.", path);
    }

    private static readonly Dictionary<string, (DateTime Written, long Length, string Hash)> Hashes = [];

    /// <summary>One hash for a model and its textures; that of the model alone when it has none.</summary>
    public static string Hash(string[] files)
    {
        var all = new List<string> { Get(files[0]).Hash };
        foreach (var path in files[1..])
        {
            var file = Checked(path);
            lock (Gate)
                if (Hashes.TryGetValue(path, out var known) && known.Written == file.LastWriteTimeUtc && known.Length == file.Length)
                {
                    all.Add(known.Hash);
                    continue;
                }
            using var stream = file.OpenRead();
            var hash = Convert.ToHexString(SHA256.HashData(stream));
            lock (Gate) Hashes[path] = (file.LastWriteTimeUtc, file.Length, hash);
            all.Add(hash);
        }
        return all.Count == 1 ? all[0] : Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(string.Join(" ", all))));
    }

    /// <summary>Whether the files are still the ones with this hash; null when one is not there.</summary>
    public static bool? IsSame(string[] files, string hash)
    {
        try { return Hash(files) == hash; }
        catch (InvalidDataException) { return false; } // something else is there now
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException) { return null; }
    }
}
