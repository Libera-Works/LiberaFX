using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #215 (docs/design/shared-libraries.md §6): Point Set libraries in an Attribute graph. Save as Point Set library turns a
// Point Set Output's upstream nodes into a new asset and reads it back through an External Points card (From = Library);
// Use library links an External Points card to an asset's Point Set; Make local puts the library's nodes back in the
// effect in place of the card (to edit them, then save them as a library again).
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>The team profile's library folder's Point Set store, or null when no library folder is set.</summary>
    public LibraryAssetStore<PointSetLibraryAsset>? PointSetLibraryStore()
    {
        try { return GroupAssets?.Library() is { } library ? PointSetLibrary.Store(library.LibraryDirectory) : null; }
        catch (InvalidOperationException) { return null; }
    }

    public bool CanSavePointSetLibrary(GraphNodeViewModel? node) =>
        node is not null && Nodes.Contains(node) && !IsReadOnly && node.Definition.Kind.Value == PointSetTable.OutputKind;

    public bool IsPointSetLibraryCard(GraphNodeViewModel? node) =>
        node is not null && Nodes.Contains(node) && !IsReadOnly && node.Definition.Kind.Value == PointSetTable.ExternalPointsKind;

    /// <summary>The library link of an External Points card, or null when it reads a slot or a shared name.</summary>
    public PointSetLibraryLink? PointSetLibraryLinkOf(GraphNodeViewModel node) =>
        CreateCurrentSnapshot().Nodes.FirstOrDefault(item => item.Id == node.Id) is { } snapshot && PointSetLibrary.IsLibrary(snapshot)
            ? PointSetLibrary.ReadLink(snapshot) : null;

    /// <summary>
    /// Saves the nodes upstream of the Point Set Output as a new library asset named <paramref name="name"/>; the output
    /// then reads it through an External Points card (Hard), as one undoable edit.
    /// </summary>
    public PointSetLibraryAsset SavePointSetLibrary(GraphNodeViewModel output, string name, LibraryAssetStore<PointSetLibraryAsset>? store = null)
    {
        EnsurePathEditable();
        if (!CanSavePointSetLibrary(output)) throw new InvalidOperationException("Select a Point Set Output.");
        store ??= PointSetLibraryStore() ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Editor.GroupNoLibrary"));
        var current = CreateCurrentSnapshot();
        var asset = store.Create(PointSetLibrary.FromOutput(current, output.Id, name.Trim()));
        var outputSnapshot = current.Nodes.Single(item => item.Id == output.Id);
        var upstream = Upstream(current, output.Id);
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(PointSetTable.ExternalPointsKind))!;
        var card = PointSetLibrary.WithLink(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, asset.Name, outputSnapshot.X - 260,
            outputSnapshot.Y, definition.PortType, definition.PortCategory, Parameters: []), asset, PointSetTable.OutputName(outputSnapshot), soft: false);
        var updated = current with
        {
            Nodes = [.. current.Nodes.Where(item => !upstream.Contains(item.Id)), card],
            Connections = [.. current.Connections.Where(edge => !upstream.Contains(edge.TargetNodeId) && !upstream.Contains(edge.SourceNodeId)),
                new GraphConnectionSnapshot(card.Id, output.Id, "model", "points")]
        };
        ReplaceCurrent(updated, HostTexts.Get("PointSet.Library.Save", "Save as Point Set library"));
        return asset;
    }

    /// <summary>Points an External Points card at <paramref name="output"/> of <paramref name="asset"/> (its copy included).</summary>
    public void UsePointSetLibrary(GraphNodeViewModel card, PointSetLibraryAsset asset, string output, bool soft)
    {
        EnsurePathEditable();
        if (!IsPointSetLibraryCard(card)) throw new InvalidOperationException("Select an External Points card.");
        var current = CreateCurrentSnapshot();
        ReplaceCurrent(current with
        {
            Nodes = current.Nodes.Select(item => item.Id == card.Id ? PointSetLibrary.WithLink(item, asset, output, soft) : item).ToArray()
        }, HostTexts.Get("History.UsePointSetLibrary", "Use Point Set library"));
    }

    /// <summary>Replaces a library-reading External Points card with the library's nodes, as the effect's own.</summary>
    public void MakePointSetLibraryLocal(GraphNodeViewModel card)
    {
        EnsurePathEditable();
        var current = CreateCurrentSnapshot();
        if (current.Nodes.FirstOrDefault(item => item.Id == card.Id) is not { } snapshot || !PointSetLibrary.IsLibrary(snapshot))
            throw new InvalidOperationException("Select an External Points card that reads a Point Set library.");
        var lowered = PointSetLibrary.Lower(current with
        {
            Nodes = current.Nodes.Select(item => item.Id == card.Id || !PointSetLibrary.IsLibrary(item) ? item : PointSetLibrary.WithoutLink(item)).ToArray()
        });
        // The effect's own nodes now: fresh ids and no library marker; other library cards keep their links.
        var others = current.Nodes.Where(item => item.Id != card.Id && PointSetLibrary.IsLibrary(item)).ToDictionary(item => item.Id);
        var known = current.Nodes.Select(item => item.Id).ToHashSet();
        var ids = lowered.Nodes.Where(item => !known.Contains(item.Id)).ToDictionary(item => item.Id, _ => Guid.NewGuid());
        Guid Map(Guid id) => ids.TryGetValue(id, out var mapped) ? mapped : id;
        // The copies keep their layout, their right edge where the card was.
        var copies = lowered.Nodes.Where(item => ids.ContainsKey(item.Id)).ToArray();
        var right = copies.Length == 0 ? 0 : copies.Max(item => item.X);
        var top = copies.Length == 0 ? 0 : copies.Min(item => item.Y);
        var updated = lowered with
        {
            Nodes = lowered.Nodes.Select(item => others.TryGetValue(item.Id, out var original) ? original : item with
            {
                Id = Map(item.Id),
                X = ids.ContainsKey(item.Id) ? snapshot.X + item.X - right : item.X,
                Y = ids.ContainsKey(item.Id) ? snapshot.Y + item.Y - top : item.Y,
                Parameters = item.Parameters?.Where(p => p.Id != PointSetLibrary.MarkerParameter).ToArray()
            }).ToArray(),
            Connections = lowered.Connections.Select(edge => edge with { SourceNodeId = Map(edge.SourceNodeId), TargetNodeId = Map(edge.TargetNodeId) }).ToArray()
        };
        ReplaceCurrent(updated, HostTexts.Get("History.PointSetLibraryLocal", "Make Point Set library local"));
    }

    private static HashSet<Guid> Upstream(GraphSnapshot graph, Guid id)
    {
        var found = new HashSet<Guid>();
        var pending = new Stack<Guid>(graph.Connections.Where(edge => edge.TargetNodeId == id).Select(edge => edge.SourceNodeId));
        while (pending.Count > 0)
        {
            var next = pending.Pop();
            if (!found.Add(next)) continue;
            foreach (var edge in graph.Connections.Where(edge => edge.TargetNodeId == next)) pending.Push(edge.SourceNodeId);
        }
        return found;
    }

    private void ReplaceCurrent(GraphSnapshot updated, string label)
    {
        var before = CreateSnapshot();
        var after = ReplaceGraph(before, _graphPath, 0, updated);
        ValidateSnapshot(after);
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, label) { Canvas = [.. _graphPath] });
    }
}
