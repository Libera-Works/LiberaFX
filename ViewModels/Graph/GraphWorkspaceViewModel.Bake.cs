using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #110 Bake: a Simulation Field bakes its velocity grid into the node (LFBK) and plays it back (Play Baked).
public sealed partial class GraphWorkspaceViewModel
{
    public bool CanBakeField(GraphNodeViewModel? node) =>
        node is not null && Nodes.Contains(node) && !IsReadOnly && node.Definition.Kind.Value == WorldFieldTable.SimulationKind;

    /// <summary>"" when the node holds no bake, otherwise its frame count and whether the source changed since.</summary>
    public string FieldBakeStatus(GraphNodeViewModel node)
    {
        if (!CanBakeField(node) || CreateCurrentSnapshot().Nodes.FirstOrDefault(item => item.Id == node.Id) is not { } snapshot ||
            snapshot.Parameters?.FirstOrDefault(item => item.Id == "bakedData")?.Value.GetString() is not { Length: > 0 } text)
            return string.Empty;
        try
        {
            var header = BakeFile.Read(Convert.FromBase64String(text)).Header;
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
        if (!CanBakeField(node)) throw new InvalidOperationException("Select a Simulation Field to bake.");
        var snapshot = CreateCurrentSnapshot().Nodes.Single(item => item.Id == node.Id);
        var root = CreateSnapshot();
        var settings = FieldBaker.SettingsFrom(snapshot);
        var native = PreviewNativeLibrary.ResolveLibraryPath();
        var bytes = await Task.Run(() => FieldBaker.Bake(root, settings, native));
        ApplyFieldBake(node.Id, bytes, "Editor.Bake.History");
    }

    /// <summary>Removes the baked data and plays the live solver again.</summary>
    public void ClearFieldBake(GraphNodeViewModel node)
    {
        if (!CanBakeField(node)) throw new InvalidOperationException("Select a Simulation Field.");
        ApplyFieldBake(node.Id, null, "Editor.Bake.ClearHistory");
    }

    private void ApplyFieldBake(Guid id, byte[]? bytes, string historyKey)
    {
        var current = CreateCurrentSnapshot();
        var before = CreateSnapshot();
        var updated = current with
        {
            Nodes = current.Nodes.Select(item => item.Id == id ? item with { Parameters = FieldBaker.BakedParameters(item, bytes) } : item).ToArray()
        };
        var after = ReplaceGraph(before, _graphPath, 0, updated);
        ValidateSnapshot(after);
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, LocalizationService.Shared.Get(historyKey)));
    }
}
