using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>
    /// #466: a plan with values. Everything happens in a copy of the document first, with the same rules as one edit after the other;
    /// this document changes only when nothing was refused, in one undo step. A refusal names every wrong value.
    /// </summary>
    private GraphSnapshot ApplyPlanWithValues(LiberaGraphEditPlan plan)
    {
        if (IsReadOnly) throw new InvalidOperationException("This graph is read-only.");
        plan = plan with { Nodes = [.. plan.Nodes.Select(node => node is null ? throw new ArgumentException("Plan arrays must not contain null entries.") : node with { Id = node.Id ?? Guid.NewGuid() })] };
        var before = CreateSnapshot();
        var known = Nodes.Select(node => node.Id).ToHashSet();

        // The nodes alone, with their values: a value can add the pins that the wires need.
        var first = CopyForPlan(before);
        var refused = new List<string>();
        if (plan.Nodes.Count > 0)
            first.ApplyPlan(new(plan.Nodes.Select(node => node with { X = 0, Y = 0, IsPositionFixed = false, Block = null, Values = null }).ToArray(), []));
        foreach (var value in plan.Nodes.SelectMany(node => (node.Values ?? new Dictionary<string, JsonElement>()).Select(value => new Assignment(node.Id!.Value, $"'{node.Key}'", value.Key, value.Value)))
                     .Concat((plan.Changes ?? []).SelectMany(change => change.Values.Select(value => new Assignment(change.NodeId, known.Contains(change.NodeId)
                         ? $"'{GetNode(change.NodeId).Name}' ({change.NodeId})" : throw new ArgumentException($"Graph node '{change.NodeId}' was not found."), value.Key, value.Value)))))
            if (first.Refuses(value) is { } reason) refused.Add(reason);
        if (refused.Count > 0) throw new ArgumentException("Nothing was changed. " + string.Join(" ", refused));

        // Then the whole plan beside the other nodes, as the values left them.
        var added = plan.Nodes.Select(node => node.Id!.Value).ToHashSet();
        var made = first.CreateCurrentSnapshot().Nodes.Where(node => added.Contains(node.Id)).ToDictionary(node => node.Id);
        var second = first;
        if (plan.Nodes.Count > 0)
        {
            var rest = first.CreateCurrentSnapshot();
            second = CopyForPlan(ReplaceGraph(first._document.CreateSnapshot(), _graphPath, 0, rest with { Nodes = [.. rest.Nodes.Where(node => !added.Contains(node.Id))] }));
            second.ApplyPlan(plan with { Changes = null, Nodes = [.. plan.Nodes.Select(node =>
                node with { Values = null, Parameters = made[node.Id!.Value].Parameters, ChildGraph = made[node.Id!.Value].ChildGraph })] });
        }
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, second._document.CreateSnapshot(), HostTexts.Get("History.GraphPlan", "Apply graph plan")) { Canvas = [.. _graphPath] });
        return CreateCurrentSnapshot();
    }

    /// <summary>#600: one new node with a name and values, as one undo step; like a plan, a wrong value changes nothing.</summary>
    public Guid CreateNodeWithValues(GraphNodeKind kind, double? x, double? y, bool isPolymorphic, string? name, IReadOnlyDictionary<string, JsonElement>? values)
    {
        if (IsReadOnly) throw new InvalidOperationException("This graph is read-only.");
        if (name is not null && string.IsNullOrWhiteSpace(name)) throw new ArgumentException("Node names must not be empty.");
        var before = CreateSnapshot();
        var copy = CopyForPlan(before);
        var node = copy.CreateNode(kind, x, y, isPolymorphic);
        if (name is not null) copy.RenameNode(node, name);
        var refused = (values ?? new Dictionary<string, JsonElement>()).Select(value => copy.Refuses(new(node.Id, $"'{node.Name}'", value.Key, value.Value))).OfType<string>().ToArray();
        if (refused.Length > 0) throw new ArgumentException("Nothing was changed. " + string.Join(" ", refused));
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, copy._document.CreateSnapshot(), HostTexts.Get("History.AddNode", "Add {0} node", node.OriginalNodeName)) { Canvas = [.. _graphPath] });
        return node.Id;
    }

    private sealed record Assignment(Guid Node, string Name, string Parameter, JsonElement Value);

    private GraphWorkspaceViewModel CopyForPlan(GraphSnapshot document)
    {
        var copy = new GraphWorkspaceViewModel(new UndoRedoManager(), GroupAssets, NodeDefinitions)
        {
            ProjectFileKey = ProjectFileKey,
            RegisterGlobalGameIo = _ => throw new InvalidDataException("A Global entry belongs to the project, not to this graph: set it with libera_graph_set_parameter.")
        };
        copy.InitializeFromSnapshot(document);
        return copy.WorkspaceAtPath(_graphPath);
    }

    // The reason why a value cannot be set, or null when it is set.
    private string? Refuses(Assignment value)
    {
        var node = GetNode(value.Node);
        if (node.Definition.Parameters.FirstOrDefault(parameter => parameter.Id == value.Parameter) is not { } parameter)
            return $"{value.Name} ({node.Definition.Kind}) has no parameter '{value.Parameter}'. Its parameters: {string.Join(", ", node.Definition.Parameters.Select(item => item.Id))}.";
        try
        {
            if (IsPointFileSetting(node, value.Parameter)) throw new InvalidOperationException("It reads a file: use libera_point_file or libera_graph_set_parameter.");
            SetParameter(node, value.Parameter, value.Value);
            return null;
        }
        catch (Exception error) when (error is ArgumentException or InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException)
        {
            var text = value.Value.GetRawText();
            var reason = error is ArgumentException { ParamName: { } name } ? error.Message.Replace($" (Parameter '{name}')", "") : error.Message;
            return $"{value.Name}, parameter '{value.Parameter}' ({parameter.Type}), value {(text.Length > 60 ? text[..60] + "..." : text)}: {reason}";
        }
    }
}
