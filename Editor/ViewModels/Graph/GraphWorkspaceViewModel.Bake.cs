using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #110 Bake: a Simulation Field bakes its velocity grid into the node (LFBK) and plays it back (Play Baked).
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>The saved project's file key (null until saved); baked textures go next to the project.</summary>
    public string? ProjectFileKey { get; set; }

    public bool CanBakeFlowMap(GraphNodeViewModel? node) =>
        node is not null && Nodes.Contains(node) && !IsReadOnly && FlowMapFieldSchema.Is(node.Definition.Kind);

    /// <summary>
    /// Bakes the Flow Map Field's Bake from World Field into &lt;project folder&gt;/Baked/&lt;node&gt;.png (and .lfxbake), then
    /// sets its Scale, as one undoable edit. Returns the PNG path: import it into the engine and point Texture at it.
    /// </summary>
    public async Task<string> BakeFlowMapAsync(GraphNodeViewModel node, string? folder = null)
    {
        if (!CanBakeFlowMap(node)) throw new InvalidOperationException("Select a Flow Map Field to bake.");
        folder ??= ProjectAssetRootFolder() ?? throw new InvalidOperationException("Save the project first: the baked texture is written next to it.");
        var snapshot = CreateCurrentSnapshot().Nodes.Single(item => item.Id == node.Id);
        var root = CreateSnapshot();
        var native = PreviewNativeLibrary.ResolveLibraryPath();
        var result = await Task.Run(() => FlowMapBaker.Bake(root, snapshot, native));
        var name = string.Concat(snapshot.Name.Select(c => char.IsLetterOrDigit(c) || c is '-' or '_' ? c : '_'));
        Directory.CreateDirectory(folder);
        var png = Path.Combine(folder, (name.Length == 0 ? "FlowMap" : name) + ".png");
        await File.WriteAllBytesAsync(png, result.Png);
        await File.WriteAllBytesAsync(Path.ChangeExtension(png, BakeFile.FileExtension), result.Baked);
        var current = CreateCurrentSnapshot();
        var before = CreateSnapshot();
        var updated = current with
        {
            Nodes = current.Nodes.Select(item => item.Id == node.Id
                ? item with { Parameters = FlowMapBaker.BakedParameters(item, result.Scale) } : item).ToArray()
        };
        var after = ReplaceGraph(before, _graphPath, 0, updated);
        ValidateSnapshot(after);
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, LocalizationService.Shared.Get("Editor.Bake.FlowMapHistory")));
        return png;
    }

    /// <summary>#400: where the pictures of a card go at first; null until the project is saved.</summary>
    public string? PictureFolder() => _document.ProjectAssetRootFolder();

    /// <summary>
    /// #425: where the pictures of this card went the last time, or where they go at first: into the project of the connected
    /// engine (#450), unless the effect itself lies in a project that imports them there.
    /// </summary>
    public string? PictureFolder(GraphNodeSnapshot node, string? engineFolder = null) =>
        PictureCardSettings.Read(node)?.FullFolder(_document.ProjectFolder()) is { } last && Path.IsPathFullyQualified(last) ? last
            : engineFolder is null || PictureFolder() is { } beside && Services.Assets.EngineProjectFile.AssetPath(Path.Combine(beside, "A.png")) is not null
                ? PictureFolder() : engineFolder;

    /// <summary>#425: the settings of a writing stay with the card, as one undo step; nothing happens when they are the same.</summary>
    public void KeepPictureSettings(PictureWriteRequest request)
    {
        if (IsReadOnly) return;
        var kept = new PictureCardSettings(request.Node, PictureCardSettings.StoredFolder(request.Folder, _document.ProjectFolder()), request.View, request.Settings).Parameter();
        EditDocument(LocalizationService.Shared.Get("WritePictures.History"), before => WithParameters(before, request.Node, kept));
    }

    private string? ProjectAssetRootFolder() =>
        Services.Project.ProjectAssetRoot.FromProjectFileKey(ProjectFileKey) is { } project ? Path.Combine(project, "Baked") : null;

    public bool CanBakeField(GraphNodeViewModel? node) =>
        node is not null && Nodes.Contains(node) && !IsReadOnly && node.Definition.Kind.Value is WorldFieldTable.SimulationKind or WorldFieldTable.SdfKind or PointSetTable.OutputKind;

    // SetParameter: an FBX named as the mesh of an SDF Field brings its axes and its unit along (#115).
    private List<NodeParameterSnapshot> WithSdfMesh(GraphNodeViewModel node, List<NodeParameterSnapshot> parameters, string changed) =>
        changed == "bakeMesh" && IsSdf(node) ? SdfBaker.WithMeshStart(node.Parameters, parameters, ProjectFolder()) : parameters;
    private static bool IsSdf(GraphNodeViewModel node) => node.Definition.Kind.Value == WorldFieldTable.SdfKind;
    private static bool IsPointSet(GraphNodeViewModel node) => node.Definition.Kind.Value == PointSetTable.OutputKind;

    // The saved project's folder: an SDF Field's Bake from mesh file is relative to it.
    private string? ProjectFolder() => Services.Project.ProjectAssetRoot.FromProjectFileKey(ProjectFileKey);

    /// <summary>"" when the node holds no bake, otherwise its frame count and whether the source changed since.</summary>
    public string FieldBakeStatus(GraphNodeViewModel node)
    {
        if (!CanBakeField(node) || CreateCurrentSnapshot().Nodes.FirstOrDefault(item => item.Id == node.Id) is not { } snapshot ||
            snapshot.Parameters?.FirstOrDefault(item => item.Id == (IsPointSet(node) ? "frozenData" : "bakedData"))?.Value.GetString() is not { Length: > 0 } text)
            return string.Empty;
        try
        {
            var header = BakeFile.Read(Convert.FromBase64String(text)).Header;
            if (IsPointSet(node))
                return LocalizationService.Shared.Get(PointSetBaker.IsStale(CreateSnapshot(), snapshot) ? "Editor.Bake.PointSetStale" : "Editor.Bake.PointSetReady",
                    header.Dims[0]);
            if (IsSdf(node))
                return LocalizationService.Shared.Get(SdfBaker.IsStale(CreateSnapshot(), snapshot, ProjectFolder()) ? "Editor.Bake.SdfStale" : "Editor.Bake.SdfReady",
                    $"{string.Join("×", header.Dims)}");
            var key = FieldBaker.IsStale(CreateSnapshot(), snapshot) ? "Editor.Bake.Stale" : "Editor.Bake.Ready";
            return LocalizationService.Shared.Get(key, header.Frames, $"{string.Join("×", header.Dims)}");
        }
        catch (Exception exception) when (exception is FormatException or InvalidDataException)
        {
            return LocalizationService.Shared.Get("Editor.Bake.Damaged");
        }
    }

    /// <summary>Bakes the field with the settings on its node and turns Play Baked on, as one undoable edit.</summary>
    public async Task BakeFieldAsync(GraphNodeViewModel node)
    {
        if (!CanBakeField(node)) throw new InvalidOperationException("Select a Simulation Field, an SDF Field or a Point Set Output to bake.");
        var snapshot = CreateCurrentSnapshot().Nodes.Single(item => item.Id == node.Id);
        var root = CreateSnapshot();
        if (IsPointSet(node))
        {
            var library = PreviewNativeLibrary.ResolveLibraryPath();
            var frozen = await Task.Run(() => PointSetBaker.Freeze(root, snapshot, library));
            ApplyFieldBake(node.Id, frozen, "Editor.Bake.PointSetHistory");
            return;
        }
        if (IsSdf(node))
        {
            var folder = ProjectFolder();
            var grid = await Task.Run(() => SdfBaker.Bake(root, snapshot, folder));
            ApplyFieldBake(node.Id, grid, "Editor.Bake.SdfHistory");
            return;
        }
        var settings = FieldBaker.SettingsFrom(snapshot);
        var native = PreviewNativeLibrary.ResolveLibraryPath();
        var bytes = await Task.Run(() => FieldBaker.Bake(root, settings, native));
        ApplyFieldBake(node.Id, bytes, "Editor.Bake.History");
    }

    /// <summary>Removes the baked data and plays the live solver again.</summary>
    public void ClearFieldBake(GraphNodeViewModel node)
    {
        if (!CanBakeField(node)) throw new InvalidOperationException("Select a Simulation Field, an SDF Field or a Point Set Output.");
        ApplyFieldBake(node.Id, null, "Editor.Bake.ClearHistory");
    }

    private void ApplyFieldBake(Guid id, byte[]? bytes, string historyKey)
    {
        var current = CreateCurrentSnapshot();
        var before = CreateSnapshot();
        var updated = current with
        {
            Nodes = current.Nodes.Select(item => item.Id != id ? item : item with
            {
                Parameters = item.Kind.Value == WorldFieldTable.SdfKind ? SdfBaker.BakedParameters(item, bytes)
                    : item.Kind.Value == PointSetTable.OutputKind ? PointSetBaker.FrozenParameters(item, bytes)
                    : FieldBaker.BakedParameters(item, bytes)
            }).ToArray()
        };
        var after = ReplaceGraph(before, _graphPath, 0, updated);
        ValidateSnapshot(after);
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, LocalizationService.Shared.Get(historyKey)));
    }
}
