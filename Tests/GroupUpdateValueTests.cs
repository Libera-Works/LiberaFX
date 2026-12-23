using Avalonia.Controls;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Windows;
using System.Text.Json;

/// <summary>#389: the update of a linked group keeps the values of a use when the new version still has a place for each.</summary>
internal static class GroupUpdateValueTests
{
    /// <param name="graph">Holds one linked use with a value for <paramref name="item"/> (7) and a curve for <paramref name="curveItem"/>.</param>
    /// <param name="saved">The same project as it was saved.</param>
    public static void Run(GroupAssetLibrary library, GroupAssetCatalog catalog, GroupAsset asset, GraphWorkspaceViewModel graph, Guid use,
        GraphSnapshot saved, GroupExposedItem item, GroupExposedItem curveItem, Guid scalarId)
    {
        var revision = asset.Revision;
        GroupUpdateCandidate Publish(GraphSnapshot content)
        {
            revision = library.Save(asset.Id, revision, asset.Name, content).Revision;
            catalog.Refresh();
            return graph.FindGroupUpdates().Single(candidate => candidate.NodeId == use);
        }
        GraphSnapshot With(Func<GroupExposedItem, GroupExposedItem?> change) =>
            asset.Graph with { ExposedItems = asset.Graph.ExposedItems!.Select(change).OfType<GroupExposedItem>().ToArray() };
        void Conflict(GraphSnapshot content, string lost, string what)
        {
            var kept = Publish(content);
            Require(kept.HasLocalChanges && kept.LostValues == lost && graph.ApplyGroupUpdates([kept]) == 0 &&
                graph.GetNode(use).GroupAsset?.Revision == asset.Revision, $"{what}: the use must be kept and '{lost}' named, not '{kept.LostValues}'.");
        }

        // One value has no place in the new version: a conflict that names it.
        Conflict(With(old => old.Id == item.Id ? null : old), "Strength", "A setting that is gone");
        Conflict(With(old => old.Id == item.Id ? old with { Maximum = 6 } : old), "Strength", "A range without the value");
        Conflict(With(old => old.Id == curveItem.Id ? null : old), "Curve", "A curve that is gone");
        Conflict(With(old => old.Id == item.Id || old.Id == curveItem.Id ? null : old), "Strength, Curve", "Two values without a place");
        var whole = new GraphNodeSnapshot(Guid.NewGuid(), GraphNodeKind.Int32, "Whole", 0, 0,
            GraphNodeDefinition.Find(GraphNodeKind.Int32)!.PortType, GraphNodeDefinition.Find(GraphNodeKind.Int32)!.PortCategory);
        Conflict(With(old => old.Id == item.Id ? old with { Targets = [new(whole.Id, "value")] } : old) with { Nodes = [.. asset.Graph.Nodes, whole] },
            "Strength", "A setting of another type");

        var window = new GroupUpdatesWindow(graph.FindGroupUpdates());
        Require(window.FindControl<TextBlock>("Details")!.Text!.Contains("Strength", StringComparison.Ordinal) &&
            !window.FindControl<Button>("ApplyButton")!.IsEnabled, "The window must name the value without a place and offer nothing.");

        // Everything has its place: the content is the new one, the values and the curve are the use's own.
        var before = graph.CreateSnapshot();
        var values = graph.GetNode(use).GroupOverrides;
        var added = new GraphNodeSnapshot(Guid.NewGuid(), GraphNodeKind.Time, "Time", 0, 0,
            GraphNodeDefinition.Find(GraphNodeKind.Time)!.PortType, GraphNodeDefinition.Find(GraphNodeKind.Time)!.PortCategory);
        var update = Publish(asset.Graph with { Nodes = [added, .. asset.Graph.Nodes] });
        Refused(() => new GroupCompilationResolver([library]).Resolve(saved), "Group updates available");
        Require(!update.HasLocalChanges && update.LostValues.Length == 0, "A use whose values all have a place must be offered.");
        Require(graph.ApplyGroupUpdates([update]) == 1, "The offered use was not updated.");
        var updated = graph.CreateSnapshot().Nodes.Single(node => node.Id == use);
        Require(updated.GroupAsset?.Revision == revision && updated.ChildGraph!.Nodes.Count == asset.Graph.Nodes.Count + 1 &&
            GroupExposedItems.OverridesEqual(values, updated.GroupOverrides), "The update must bring the new content and keep the use's values.");
        var number = GroupExposedItems.Materialize(graph.CreateSnapshot()).Nodes.Single(node => node.Id == use).ChildGraph!.Nodes
            .Single(node => node.Kind == GraphNodeKind.Float).Parameters!.Single().Value.GetDouble();
        Require(number == 7, $"The kept value must reach the new content, not {number}.");
        _ = new GroupCompilationResolver([library]).Resolve(graph.CreateSnapshot());
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo must bring the old version back.");

        // A changed inside is kept, also when every value would fit.
        var changed = new GraphWorkspaceViewModel(new UndoRedoManager(), catalog);
        changed.InitializeFromSnapshot(before with
        {
            Nodes = before.Nodes.Select(node => node.Id != use ? node : node with
            { ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Select(child => child.Id == scalarId ? child with { Name = "Changed" } : child).ToArray() } }).ToArray()
        });
        var inside = changed.FindGroupUpdates().Single();
        Require(inside.HasLocalChanges && inside.LostValues.Length == 0 && changed.ApplyGroupUpdates([inside]) == 0, "A use with a changed inside must be kept.");
        Wires(library, catalog);
        Console.WriteLine("PASS group updates keep the values of a use");
    }

    // A use with a value and a wire: the pins have new ids in the new content, and the wire goes to the same pin.
    private static void Wires(GroupAssetLibrary library, GroupAssetCatalog catalog)
    {
        var module = new StandardGroupAssetLibrary().Load(CpuParticleModuleLibrary.DragId);
        var asset = library.Create("Drag copy", module.Graph);
        catalog.Refresh();
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager(), catalog);
        var use = graph.CreateGroupAssetNode(asset.Id, 300, 0);
        var useId = use.Id;
        var drag = asset.Graph.ExposedItems!.Single(item => item.Name == "Drag");
        graph.SetGroupInstanceValue(use, new(drag.Id, [new(JsonSerializer.SerializeToElement(5d))]));
        var source = new GraphNodeSnapshot(Guid.NewGuid(), GraphNodeKind.Float, "Delta source", 0, 0, "Float", GraphPortCategory.Parameter);
        string Pin(GraphSnapshot content, string name) => GroupBoundarySchema.InputPortId(content.Nodes.Single(node =>
            node.Name == name && GroupBoundarySchema.IsInput(node.Kind)).Id);
        var start = graph.CreateSnapshot();
        graph = new(new UndoRedoManager(), catalog);
        graph.InitializeFromSnapshot(start with
        {
            Nodes = [.. start.Nodes, source],
            Connections = [new(source.Id, useId, Pin(start.Nodes.Single().ChildGraph!, "Delta"),
                GraphNodeDefinition.Find(GraphNodeKind.Float)!.OutputPorts?.FirstOrDefault()?.Id)]
        });
        library.Save(asset.Id, asset.Revision, asset.Name, asset.Graph with { Nodes = asset.Graph.Nodes.Select(node =>
            node.Id == drag.Targets[0].NodeId ? node with { X = node.X + 5 } : node).ToArray() });
        catalog.Refresh();
        Require(graph.ApplyGroupUpdates(graph.FindGroupUpdates()) == 1, "The module with a value and a wire was not updated.");
        var after = graph.CreateSnapshot();
        var node = after.Nodes.Single(item => item.Id == useId);
        Require(node.GroupAsset?.Revision == asset.Revision + 1 && node.GroupOverrides?.Single().ItemId == drag.Id &&
            after.Connections.Single().TargetPortId == Pin(node.ChildGraph!, "Delta"), "The wire and the value must stay on the updated module.");
    }

    private static void Refused(Action action, string part)
    {
        try { action(); }
        catch (InvalidDataException error) when (error.Message.Contains(part, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"The build must refuse the old version with own values and say '{part}'.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
