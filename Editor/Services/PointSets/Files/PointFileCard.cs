using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;

namespace LiberaFx.Services.PointSets.Files;

/// <summary>What a card remembers of its file beside the points; small, so that nobody has to decode the points to show it.</summary>
public sealed record PointFileInfo(string Hash, int Points, int InFile, int Dropped, int Triangles, int Lines, string Ability, float[] Size, string[] Unread,
    PointFileInfoValue[] Values, int UnsureFaces = 0);

/// <summary>A value of the file that can become an attribute, with how many numbers it has.</summary>
public sealed record PointFileInfoValue(string Name, int Width);

/// <summary>
/// The card Point File (#115): a source of the Attribute Graph that holds the points of an OBJ or PLY. Its settings and its points
/// always belong together: whoever changes a setting reads the file again (<see cref="Read"/>).
/// </summary>
public sealed class PointFileCard : IBakedPointSource
{
    public const string NodeKind = "PointSetFile";
    public const string FileParameter = "file", UpParameter = "up", FrontParameter = "front", UnitParameter = "metresPerUnit", MirrorParameter = "mirror",
        OriginParameter = "origin", MostPointsParameter = "mostPoints", ValuesParameter = "values", DataParameter = "fileData", InfoParameter = "fileInfo";
    private static readonly HashSet<string> Settings = new(StringComparer.Ordinal)
        { FileParameter, UpParameter, FrontParameter, UnitParameter, MirrorParameter, OriginParameter, MostPointsParameter, ValuesParameter };
    private const int MaxUnread = 24;
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);

    public static bool Is(GraphNodeKind kind) => kind.Value == NodeKind;

    /// <summary>Whether a change of this parameter needs the file again.</summary>
    public static bool IsSetting(string parameter) => Settings.Contains(parameter);

    // ---- IBakedPointSource ----

    public string Kind => NodeKind;

    public ShapeAbility Ability(GraphNodeSnapshot node) =>
        Info(node) is { } info && Enum.TryParse<ShapeAbility>(info.Ability, out var ability) && Enum.IsDefined(ability) ? ability : ShapeAbility.Points;

    public BakedPoints Points(GraphNodeSnapshot node, string set)
    {
        if (Info(node) is not { } info || PointSetTable.EffectiveValue(node, DataParameter) is not { ValueKind: JsonValueKind.String } data || data.ValueEquals(""))
            throw new InvalidDataException(File(node).Length == 0
                ? $"Point Set '{set}': choose the file of '{node.Name}'."
                : $"Point Set '{set}': the file of '{node.Name}' has not been read. Press Read Again.");
        var settings = ReadSettings(node);
        var columns = settings.Picks.Select(pick => new PointAttributeColumns.Column(pick.Name, info.Values.FirstOrDefault(value => value.Name == pick.Value)?.Width
            ?? throw new InvalidDataException($"Point Set '{set}': the value '{pick.Value}' of '{node.Name}' has not been read. Press Read Again."))).ToArray();
        return new(columns, () =>
        {
            if (!data.TryGetBytesFromBase64(out var bytes)) throw Damaged();
            BakeFile.Data points;
            try { points = BakeFile.Read(bytes); }
            catch (InvalidDataException) { throw Damaged(); }
            if (points.Header.Kind != BakeFile.BakeKind.PointSet) throw Damaged();
            // The settings of a project that was changed by hand, or by a tool that did not read the file.
            if (!points.Header.SourceHash.AsSpan().SequenceEqual(PointFileImport.SourceHash(info.Hash, settings)))
                throw new InvalidDataException($"Point Set '{set}': the settings of '{node.Name}' were changed without its file. Press Read Again.");
            if (!points.Columns.Select(column => (column.Name, column.Width)).SequenceEqual(columns.Select(column => (column.Name, column.Width)))) throw Damaged();
            return bytes;
        });
        InvalidDataException Damaged() => new($"Point Set '{set}': the points of '{node.Name}' are damaged. Press Read Again.");
    }

    // ---- the card ----

    public static string File(GraphNodeSnapshot node) => Text(node, FileParameter).Trim();

    public static PointFileInfo? Info(GraphNodeSnapshot node)
    {
        if (Text(node, InfoParameter) is not { Length: > 0 } text) return null;
        try
        {
            return JsonSerializer.Deserialize<PointFileInfo>(text, Json) is { Hash: not null, Size.Length: 3, Unread: not null, Ability: not null } info
                && (info.Values ?? []).All(value => value is { Name: not null, Width: >= 1 and <= 4 }) ? info with { Values = info.Values ?? [] } : null;
        }
        catch (JsonException) { return null; }
    }

    public static PointFileSettings ReadSettings(GraphNodeSnapshot node)
    {
        double Number(string id) => PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : double.NaN;
        var most = Number(MostPointsParameter);
        var settings = new PointFileSettings(PointFileSettings.Axis(Text(node, UpParameter)), PointFileSettings.Axis(Text(node, FrontParameter)), Number(UnitParameter),
            PointSetTable.EffectiveValue(node, MirrorParameter).ValueKind == JsonValueKind.True, Origin(Text(node, OriginParameter)),
            most is >= int.MinValue and <= int.MaxValue ? (int)most : 0, Text(node, ValuesParameter));
        settings.Check();
        return settings;
    }

    public static PointFileOrigin Origin(string name) => name switch
    {
        "file" => PointFileOrigin.File, "middle" => PointFileOrigin.Middle, "bottom" => PointFileOrigin.Bottom,
        _ => throw new InvalidDataException($"'{name}' is no origin. Use file, middle or bottom.")
    };

    /// <summary>The card with other settings; its points still belong to the old ones until <see cref="Read"/>.</summary>
    public static GraphNodeSnapshot With(GraphNodeSnapshot node, string file, PointFileSettings settings) => With(node,
        (FileParameter, "string", file), (UpParameter, "string", PointFileSettings.AxisName(settings.Up)), (FrontParameter, "string", PointFileSettings.AxisName(settings.Front)),
        (UnitParameter, "float", settings.MetresPerUnit), (MirrorParameter, "bool", settings.Mirror),
        (OriginParameter, "string", settings.Origin.ToString().ToLowerInvariant()), (MostPointsParameter, "int", settings.MostPoints), (ValuesParameter, "string", PointFilePick.Text(settings.Picks)));

    /// <summary>The card with the up and the front that the format of <paramref name="file"/> usually has.</summary>
    public static GraphNodeSnapshot WithUsualAxes(GraphNodeSnapshot node, string file)
    {
        var usual = PointFileSettings.Usual(file);
        return With(node, (UpParameter, "string", PointFileSettings.AxisName(usual.Up)), (FrontParameter, "string", PointFileSettings.AxisName(usual.Front)));
    }

    /// <summary>
    /// The card after its up or front became <paramref name="changed"/>. When both would lie on one axis, the other one turns along, so that
    /// an author gets from any pair to any other: up +Y and front +Z becomes up +Z and front -Y.
    /// </summary>
    public static GraphNodeSnapshot WithTurnedAxis(GraphNodeSnapshot node, GraphNodeSnapshot before, string changed)
    {
        int Axis(GraphNodeSnapshot card, string id) => PointFileSettings.Axis(Text(card, id));
        var other = changed == UpParameter ? FrontParameter : UpParameter;
        var (now, still, old) = (Axis(node, changed), Axis(node, other), Axis(before, changed));
        return Math.Abs(now) != Math.Abs(still) ? node : With(node, (other, "string", PointFileSettings.AxisName(now == still ? -old : old)));
    }

    /// <summary>
    /// The card with the points of its file, read with its settings; without a file, the card without points.
    /// <paramref name="folder"/> is the project's: a path without a drive starts there. <paramref name="other"/>: the card had another
    /// file before; chosen values that this one does not have are no longer chosen.
    /// </summary>
    public static GraphNodeSnapshot Read(GraphNodeSnapshot node, string? folder, bool other = false)
    {
        var file = File(node);
        if (file.Length == 0) return With(node, (DataParameter, NodeParameter.BakedDataType, ""), (InfoParameter, "string", ""));
        var settings = ReadSettings(node);
        var (data, hash) = PointFileCache.Get(FullPath(file, folder), PointFileImport.Wanted(settings));
        if (other)
        {
            var picks = settings.Picks.Where(pick => data.Values.Any(value => value.Name == pick.Value && (PointFilePick.ReservedWidth(pick.Name) ?? value.Width) == value.Width));
            settings = settings with { Values = PointFilePick.Text(picks) };
            node = With(node, (ValuesParameter, "string", settings.Values));
        }
        return With(node, PointFileImport.Points(data, hash, settings));
    }

    /// <summary>The card with points that are read already.</summary>
    public static GraphNodeSnapshot With(GraphNodeSnapshot node, PointFileResult result)
    {
        var info = new PointFileInfo(result.FileHash, result.Points, result.InFile, result.Dropped, result.Triangles, result.Lines, result.Ability.ToString(), result.Size,
            [.. result.Unread.Take(MaxUnread).Select(name => name.Length > 40 ? name[..40] + "…" : name)],
            [.. result.Values.Select(value => new PointFileInfoValue(value.Name, value.Width))], result.UnsureFaces);
        return With(node, (DataParameter, NodeParameter.BakedDataType, Convert.ToBase64String(result.Bytes)), (InfoParameter, "string", JsonSerializer.Serialize(info, Json)));
    }

    public static string FullPath(string file, string? folder)
    {
        try
        {
            if (Path.IsPathFullyQualified(file)) return Path.GetFullPath(file);
            return Path.GetFullPath(Path.Combine(folder ?? throw new InvalidDataException("Save the project first, or give the file as a full path."), file));
        }
        catch (ArgumentException) { throw new InvalidDataException("The path of the file is not valid."); }
    }

    /// <summary>The path as a card keeps it: from the project's folder when the file lies in it, so that both can move together.</summary>
    public static string StoredPath(string path, string? folder)
    {
        path = Path.GetFullPath(path);
        if (folder is null) return path;
        var relative = Path.GetRelativePath(folder, path);
        return Path.IsPathRooted(relative) || relative == ".." || relative.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal)
            ? path : relative.Replace('\\', '/');
    }

    private static string Text(GraphNodeSnapshot node, string id) =>
        PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";

    private static GraphNodeSnapshot With(GraphNodeSnapshot node, params (string Id, string Type, object Value)[] values)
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

/// <summary>
/// The last file that was read, so that turning an axis does not read it from the disk again. A file with another time or size is
/// another file.
/// </summary>
public static class PointFileCache
{
    // A bigger file is read again each time: its numbers would stay in memory for nothing.
    private const long MaxKept = 64L << 20;
    private static readonly Lock Gate = new();
    private static (string Path, DateTime Written, long Length, PointFileData Data, IReadOnlySet<string> Wanted, string Hash)? _last;
    private static (string Path, DateTime Written, long Length, string Hash)? _hashed;

    public static (PointFileData Data, string Hash) Get(string path, IReadOnlySet<string> wanted)
    {
        var (written, length) = Stamp(path);
        lock (Gate)
            if (_last is { } last && last.Path == path && last.Written == written && last.Length == length && wanted.IsSubsetOf(last.Wanted)) return (last.Data, last.Hash);
        if (!PointFiles.Supports(path)) throw new InvalidDataException($"Only {string.Join(" and ", PointFiles.Extensions)} files are read.");
        var bytes = PointFiles.Load(path);
        var hash = PointFileImport.Hash(bytes);
        var data = PointFiles.Read(path, bytes, wanted);
        lock (Gate)
        {
            _last = length <= MaxKept ? (path, written, length, data, wanted, hash) : null;
            _hashed = (path, written, length, hash);
        }
        return (data, hash);
    }

    /// <summary>The hash of a file, or null when it cannot be read. It is counted once for each time the file was written.</summary>
    public static string? Hash(string path)
    {
        try
        {
            var (written, length) = Stamp(path);
            lock (Gate)
                if (_hashed is { } known && known.Path == path && known.Written == written && known.Length == length) return known.Hash;
            var hash = PointFileImport.Hash(PointFiles.Load(path));
            lock (Gate) _hashed = (path, written, length, hash);
            return hash;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException) { return null; }
    }

    private static (DateTime Written, long Length) Stamp(string path)
    {
        var file = new FileInfo(path);
        return file.Exists ? (file.LastWriteTimeUtc, file.Length) : throw new FileNotFoundException($"The file '{path}' is not there.", path);
    }
}
