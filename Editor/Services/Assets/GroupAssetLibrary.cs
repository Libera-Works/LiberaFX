using System.Text.Json;
using System.Text.Json.Serialization;
using System.Collections.Concurrent;
using LiberaFx.Converter.Language;
using LiberaFx.Models;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Assets;

public enum GroupAssetOrigin
{
    Project,
    Standard
}

public sealed record GroupAsset(int FormatVersion, Guid Id, string Name, long Revision, bool Locked, GraphSnapshot Graph) : ILibraryAsset
{
    [JsonIgnore]
    public GroupAssetOrigin Origin { get; init; } = GroupAssetOrigin.Project;
}

public sealed class GroupAssetLibrary
{
    public const string FileExtension = ".lfxgroup";
    public const int CurrentFormatVersion = FormatVersions.GroupAsset;
    private const long MaxFileBytes = 16 * 1024 * 1024;
    private static readonly ConcurrentDictionary<Guid, byte> StandardAssetIds = new();
    private static readonly LibraryAssetForm<GroupAsset> Form = new("group", SerializeAsset, ReadAsset);
    private readonly LibraryAssetStore<GroupAsset> _store;

    public GroupAssetLibrary(string directory) => _store = new(directory, FileExtension, Validate, (asset, revision, locked) =>
        asset with { FormatVersion = CurrentFormatVersion, Revision = revision, Locked = locked }, Form);

    /// <summary>The library folder (#227: Sprite Animation and Point Set library assets live here too).</summary>
    public string LibraryDirectory => _store.LibraryDirectory;

    public IReadOnlyList<GroupAsset> LoadAll(out IReadOnlyList<string> warnings) => _store.LoadAll(out warnings);

    public GroupAsset Load(Guid id) => _store.Load(id);

    public GroupAsset LoadRevision(Guid id, long revision) => _store.LoadRevision(id, revision);

    public GroupAsset Create(string name, GraphSnapshot graph)
    {
        ArgumentNullException.ThrowIfNull(name);
        ArgumentNullException.ThrowIfNull(graph);
        var id = Guid.NewGuid();
        EnsureProjectOwnedId(id);
        return _store.Create(new(CurrentFormatVersion, id, name.Trim(), 1, false, graph));
    }

    public static byte[] SerializeAsset(GroupAsset asset)
    {
        ArgumentNullException.ThrowIfNull(asset);
        Validate(asset);
        var bytes = Project.ProjectDocumentWriter.Module(asset);
        if (bytes.LongLength > MaxFileBytes) throw new InvalidDataException("Group asset is too large.");
        return bytes;
    }

    public GroupAsset Save(Guid id, long expectedRevision, string name, GraphSnapshot graph)
    {
        EnsureProjectOwnedId(id);
        ArgumentNullException.ThrowIfNull(name);
        ArgumentNullException.ThrowIfNull(graph);
        return _store.Save(new(CurrentFormatVersion, id, name.Trim(), expectedRevision, false, graph), expectedRevision,
            (current, next) => next with { Graph = graph with { Lines = graph.Lines ?? current.Graph.Lines } });
    }

    public GroupAsset SetLocked(Guid id, bool locked)
    {
        EnsureProjectOwnedId(id);
        return _store.SetLocked(id, locked);
    }

    internal static GroupAsset ReadAsset(Stream stream) => ReadAsset(stream, out _);

    internal static GroupAsset ReadAsset(Stream stream, out LiberaFx.Conversion.ConvertedFile conversion)
    {
        if (stream.Length > MaxFileBytes) throw new InvalidDataException("Group asset is too large.");
        GroupAsset asset;
        var bytes = new byte[stream.Length];
        stream.ReadExactly(bytes);
        try { (asset, conversion) = ReadText(bytes); }
        catch (JsonException ex) { throw new InvalidDataException("Group asset contains invalid JSON.", ex); }
        Validate(asset);
        return asset;
    }

    private static (GroupAsset, LiberaFx.Conversion.ConvertedFile) ReadText(byte[] bytes)
    {
        var file = EffectFile.Read(bytes);
        if (file.Module is not { } module || file.AssetId is not { } id) throw new InvalidDataException("This is no module of a library.");
        string? name;
        long revision;
        bool locked;
        try { (name, revision, locked) = ((string?)module["name"], (long?)module["revision"] ?? 0, (bool?)module["locked"] ?? false); }
        catch (Exception error) when (error is InvalidOperationException or FormatException) { throw new InvalidDataException("Invalid group asset metadata.", error); }
        var read = EffectReader.ReadToOpen(file);
        var (graph, conversion) = (read.Graph, new LiberaFx.Conversion.ConversionResult(false, []));
        if (Project.GraphSteps.Run(graph) is { } steps) (graph, conversion) = steps;
        Project.GpuParticleCards.Refuse(graph);
        return (new(CurrentFormatVersion, id, name ?? "", revision, locked, graph with { AssetId = null }), new(bytes, CurrentFormatVersion, conversion));
    }

    private static void Validate(GroupAsset asset)
    {
        if (asset.FormatVersion != CurrentFormatVersion || asset.Id == Guid.Empty || asset.Revision < 1 ||
            string.IsNullOrWhiteSpace(asset.Name) || asset.Name.Length > 200 || asset.Graph is null)
            throw new InvalidDataException("Invalid group asset metadata.");
        // #117: a group that uses a node whose definition is missing still opens; its unknown nodes are kept whole.
        UnknownNodes.Register([], [], [asset.Graph]);
        try { GraphValidator.Validate(asset.Graph); }
        catch (ArgumentNullException ex) { throw new InvalidDataException("Incomplete group graph.", ex); }
    }

    internal string PathFor(Guid id) => _store.PathFor(id);

    private static void EnsureProjectOwnedId(Guid id)
    {
        if (StandardGroupAssetLibrary.IsRegisteredId(id))
            throw new InvalidOperationException("Standard group assets are read-only; clone the asset into a project library first.");
    }

    internal static void RegisterStandardAssetId(Guid id) => StandardAssetIds.TryAdd(id, 0);

    internal static bool IsRegisteredStandardAssetId(Guid id) => StandardAssetIds.ContainsKey(id);
}
