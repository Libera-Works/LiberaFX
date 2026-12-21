using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #117 (docs/design/missing-assets.md): a missing asset keeps its reference; the node and the Problems window say so,
// and the reference can be reassigned in one place or for every use of the path, as one undoable edit.
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>
    /// Points every use of <paramref name="oldPath"/> in the document (child graphs and Spawnable Groups included) at
    /// <paramref name="newPath"/>, or only the uses on one node (<paramref name="nodeId"/>, optionally at
    /// <paramref name="scope"/> and one <paramref name="parameterId"/>). One undoable edit; returns how many values
    /// changed. <paramref name="picked"/> is the engine reference of the new asset when it was picked from an engine.
    /// </summary>
    public int ReassignAsset(string oldPath, string newPath, Guid? nodeId = null, IReadOnlyList<Guid>? scope = null,
        string? parameterId = null, (string Engine, OpaqueBinding Binding)? picked = null)
    {
        if (IsReadOnly) throw new InvalidOperationException("The graph is read-only.");
        var before = CreateSnapshot();
        var after = MissingAssets.Reassign(before, oldPath, newPath, out var replaced, nodeId, scope, parameterId, picked);
        if (replaced == 0) throw new InvalidOperationException($"No value uses '{oldPath}'" + (nodeId is null ? "." : " on that node."));
        ValidateSnapshot(after);
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after,
            LocalizationService.Shared.Get("Editor.MissingAsset.ReassignHistory")));
        return replaced;
    }

    /// <summary>The missing assets of the whole document (for the Problems window, MCP and export).</summary>
    public IReadOnlyList<AssetReferenceState> MissingAssetReferences() => MissingAssets.Missing(CreateSnapshot());

    /// <summary>
    /// Missing-asset problems of <paramref name="level"/> (this workspace's graph): the nodes that use a missing asset,
    /// and the owners whose graphs hold such nodes, so the way to them is visible.
    /// </summary>
    internal IEnumerable<(Guid NodeId, string Message)> MissingAssetProblems(GraphSnapshot level)
    {
        IReadOnlyList<AssetReferenceState> missing;
        try { missing = MissingAssets.Missing(level); }
        catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException or ArgumentException)
        { yield break; }
        foreach (var group in missing.SelectMany(item => item.Uses.Select(use => (item.Path, Use: use)))
                     .GroupBy(item => item.Use.Scope.Count == 0 ? item.Use.NodeId : item.Use.Scope[0]))
        {
            var first = group.First();
            yield return first.Use.Scope.Count == 0
                ? (group.Key, LocalizationService.Shared.Get("Editor.MissingAsset.Problem",
                    string.Join(", ", group.Select(item => $"{item.Use.Slot}: {item.Path}").Distinct())))
                : (group.Key, LocalizationService.Shared.Get("Editor.MissingAsset.Contains", group.Count(), first.Path));
        }
    }
}
