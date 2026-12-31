using LiberaFx.ViewModels.Graph;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Models.Commands;

public sealed class SetNodeParametersCommand(
    GraphNodeViewModel node,
    IReadOnlyList<NodeParameterSnapshot>? oldValues,
    IReadOnlyList<NodeParameterSnapshot> newValues,
    string parameterName) : IUndoableCommand
{
    public string Description => $"Edit {node.Name}: {parameterName}";
    public void Execute() => node.SetParametersValue(newValues);
    public void Undo() => node.SetParametersValue(oldValues);
}

public sealed class SetFCurveCommand(
    GraphNodeViewModel node,
    FCurveSnapshot oldCurve,
    FCurveSnapshot newCurve,
    string description) : IUndoableCommand
{
    public string Description { get; } = description;
    public void Execute() => node.SetCurveValue(newCurve);
    public void Undo() => node.SetCurveValue(oldCurve);
}

public sealed class SetGroupAssetCommand(
    GraphNodeViewModel node,
    GroupAssetReference? previous,
    GroupAssetReference? current) : IUndoableCommand
{
    public string Description => $"Link {node.Name} to group asset";
    public void Execute() => node.SetGroupAssetValue(current);
    public void Undo() => node.SetGroupAssetValue(previous);
}

public sealed class SetGroupOverridesCommand(
    GraphNodeViewModel node,
    IReadOnlyList<GroupInstanceValue>? previous,
    IReadOnlyList<GroupInstanceValue>? current) : IUndoableCommand
{
    public string Description => $"Edit {node.Name}: group instance value";
    public void Execute() => node.SetGroupOverridesValue(current);
    public void Undo() => node.SetGroupOverridesValue(previous);
}

public sealed class ReplaceGraphSnapshotCommand(
    GraphWorkspaceViewModel graph,
    GraphSnapshot before,
    GraphSnapshot after,
    string? description = null,
    IReadOnlySet<Guid>? allowRemovingHidden = null) : IUndoableCommand
{
    private bool _executed;

    /// <summary>The work of the check of the hidden graphs, for the test that counts it (#604): nodes read to find lost graphs, and graphs and the nodes in
    /// them whose content was compared.</summary>
    internal sealed class CheckWork
    {
        public int Checks, Read, Graphs, Compared;
        public long Bytes;
    }

    [ThreadStatic] internal static CheckWork? Counted;

    private static int CountNodes(GraphSnapshot graph) => graph.Nodes.Sum(node => 1 + (node.ChildGraph is { } child ? CountNodes(child) : 0));

    public string Description => description ?? "Update linked groups";

    /// <summary>The path of the canvas that this edit belongs to. The inside of a hidden graph elsewhere must then stay as it is (#604). Null: the
    /// edit may change the whole document, as a rename that its readers follow or the update of a group does.</summary>
    public IReadOnlyList<Guid>? Canvas { get; init; }

    public void Execute()
    {
        if (!_executed)
        {
            var bytes = Counted is null ? 0 : GC.GetAllocatedBytesForCurrentThread();
            if (FindLostHiddenContainers(before, after, allowRemovingHidden) is { Count: > 0 } lost)
            {
                var names = string.Join(", ", lost.Distinct(StringComparer.Ordinal));
                graph.ReportHiddenGraphRemoved(names);
                throw new InvalidOperationException(
                    LocalizationService.Shared?.Get("Messages.HiddenGraphRemoved", names)
                    ?? $"The edit was refused because {names} would be lost.");
            }
            if (Canvas is { } canvas && FindChangedHiddenContainers(before, after, canvas) is { Count: > 0 } changed)
            {
                var names = string.Join(", ", changed.Distinct(StringComparer.Ordinal));
                graph.SetConnectionStatus("Messages.HiddenGraphChanged", names);
                if (!ReferenceEquals(graph.Document, graph)) graph.Document.SetConnectionStatus("Messages.HiddenGraphChanged", names);
                throw new InvalidOperationException(LocalizationService.Shared?.Get("Messages.HiddenGraphChanged", names)
                    ?? $"The edit was refused because {names} would change.");
            }
            if (Counted is { } work) (work.Checks, work.Bytes) = (work.Checks + 1, work.Bytes + GC.GetAllocatedBytesForCurrentThread() - bytes);
            _executed = true;
        }
        graph.RestoreSnapshotForCommand(after);
    }

    public void Undo() => graph.RestoreSnapshotForCommand(before);

    private static List<string> FindLostHiddenContainers(
        GraphSnapshot before,
        GraphSnapshot after,
        IReadOnlySet<Guid>? allowRemovingHidden)
    {
        var afterAllIds = new HashSet<Guid>();
        var afterHiddenIds = new HashSet<Guid>();
        CollectAfter(after, afterAllIds, afterHiddenIds);
        if (Counted is { } work) work.Read += afterAllIds.Count;

        var lost = new List<string>();
        CheckBefore(before, ownerId: null, ownerName: null, afterAllIds, afterHiddenIds, allowRemovingHidden, lost);
        return lost;
    }

    private static void CollectAfter(GraphSnapshot snapshot, HashSet<Guid> allIds, HashSet<Guid> hiddenIds)
    {
        foreach (var node in snapshot.Nodes)
        {
            allIds.Add(node.Id);
            if (GraphLayers.IsHidden(node.Kind)) hiddenIds.Add(node.Id);
            if (node.ChildGraph is { } child) CollectAfter(child, allIds, hiddenIds);
        }
    }

    private static void CheckBefore(
        GraphSnapshot snapshot,
        Guid? ownerId,
        string? ownerName,
        HashSet<Guid> afterAllIds,
        HashSet<Guid> afterHiddenIds,
        IReadOnlySet<Guid>? allowRemovingHidden,
        List<string> lost)
    {
        foreach (var node in snapshot.Nodes)
        {
            if (Counted is { } work) work.Read++;
            var hidden = GraphLayers.IsHidden(node.Kind);
            if (hidden &&
                !afterHiddenIds.Contains(node.Id) &&
                allowRemovingHidden?.Contains(node.Id) != true &&
                (ownerId is null || afterAllIds.Contains(ownerId.Value)))
            {
                lost.Add(DescribeHiddenContainer(node, ownerName));
            }
            if (node.ChildGraph is { } child)
            {
                CheckBefore(child, node.Id, hidden ? ownerName : node.Name, afterAllIds, afterHiddenIds, allowRemovingHidden, lost);
            }
        }
    }

    /// <summary>
    /// The hidden graphs away from <paramref name="canvas"/> (owner ids from the document root) whose inside differs. The graphs that the canvas lies
    /// in, and those of the nodes that it shows, belong to it. What an edit leaves alone is the same object, so this reads next to nothing.
    /// </summary>
    internal static List<string> FindChangedHiddenContainers(GraphSnapshot before, GraphSnapshot after, IReadOnlyList<Guid> canvas)
    {
        var changed = new List<string>();
        string? ownerName = null;
        for (var depth = 0; ; depth++)
        {
            var shown = depth == canvas.Count;
            foreach (var node in before.Nodes)
            {
                if (!shown && node.Id == canvas[depth] || shown && !GraphLayers.IsHidden(node.Kind)) continue;
                if (after.Nodes.FirstOrDefault(other => other.Id == node.Id) is { } now) Compare(node, now, ownerName, changed);
            }
            if (shown || before.Nodes.FirstOrDefault(node => node.Id == canvas[depth]) is not { ChildGraph: { } inside } owner ||
                after.Nodes.FirstOrDefault(node => node.Id == canvas[depth])?.ChildGraph is not { } insideNow) return changed;
            if (!GraphLayers.IsHidden(owner.Kind)) ownerName = owner.Name;
            (before, after) = (inside, insideNow);
        }
    }

    private static void Compare(GraphNodeSnapshot node, GraphNodeSnapshot now, string? ownerName, List<string> changed)
    {
        if (ReferenceEquals(node, now) || node.ChildGraph is not { } graph || now.ChildGraph is not { } graphNow || ReferenceEquals(graph, graphNow)) return;
        if (GraphLayers.IsHidden(node.Kind))
        {
            if (Counted is { } work) (work.Graphs, work.Compared) = (work.Graphs + 1, work.Compared + CountNodes(graph));
            if (!GraphSnapshot.ContentEquals(graph, graphNow)) changed.Add(DescribeHiddenContainer(node, ownerName));
            return;
        }
        foreach (var item in graph.Nodes)
            if (item.ChildGraph is not null && graphNow.Nodes.FirstOrDefault(other => other.Id == item.Id) is { } other) Compare(item, other, node.Name, changed);
    }

    private static string DescribeHiddenContainer(GraphNodeSnapshot node, string? ownerName)
    {
        var label = LocalizationService.Shared is { } localization
            ? HiddenContainerLabel(localization, node.Kind)
            : node.Name;
        return string.IsNullOrWhiteSpace(ownerName) ? label : $"{ownerName}: {label}";
    }

    private static string HiddenContainerLabel(LocalizationService localization, GraphNodeKind kind)
    {
        var key = kind == GraphLayers.FieldKind ? "Layers.Field"
            : kind == GraphLayers.TopologyKind ? "Layers.Topology"
            : kind == GraphLayers.AttributeKind ? "Layers.Attribute"
            : kind == GraphLayers.LocalFieldKind ? "Layers.LocalField"
            : kind == GraphLayers.LocalTopologyKind ? "Layers.LocalTopology"
            : kind == GraphLayers.ParticleConnectKind ? "Layers.ParticleConnect"
            : kind == GraphLayers.ParticleTopologyKind ? "Layers.ParticleTopology"
            : kind == GraphLayers.ParticleConstraintKind ? "Layers.ParticleConstraint"
            : PreviewMotionGraph.Is(kind) ? "Layers.PreviewMotion"
            : null;
        return key is not null ? localization.Get(key) : kind.Value;
    }
}

public sealed class AddGraphNodeCommand : IUndoableCommand
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly GraphNodeViewModel _node;
    private readonly int _index;

    public string Description => $"Add {_node.Definition.Name} node";

    public AddGraphNodeCommand(GraphWorkspaceViewModel graph, GraphNodeViewModel node, int index)
    {
        _graph = graph;
        _node = node;
        _index = index;
    }

    public void Execute()
    {
        _graph.AddNode(_node, _index);
    }

    public void Undo()
    {
        _graph.RemoveNode(_node);
    }
}

public sealed class DeleteGraphNodeCommand : IUndoableCommand
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly GraphNodeViewModel _node;
    private int _nodeIndex;
    private List<(GraphConnectionViewModel Connection, int Index)> _connections = [];

    public string Description => $"Delete {_node.Name} node";

    public DeleteGraphNodeCommand(GraphWorkspaceViewModel graph, GraphNodeViewModel node)
    {
        _graph = graph;
        _node = node;
    }

    public void Execute()
    {
        _nodeIndex = _graph.Nodes.IndexOf(_node);
        if (_nodeIndex < 0)
        {
            throw new InvalidOperationException("The node is no longer in the graph.");
        }

        _connections = _graph.Connections
            .Select((connection, index) => (Connection: connection, Index: index))
            .Where(item => item.Connection.Source == _node || item.Connection.Target == _node)
            .ToList();

        foreach (var item in _connections.OrderByDescending(item => item.Index))
        {
            _graph.RemoveConnection(item.Connection);
        }

        _graph.RemoveNode(_node);
    }

    public void Undo()
    {
        _graph.AddNode(_node, _nodeIndex);
        foreach (var item in _connections.OrderBy(item => item.Index))
        {
            _graph.AddConnection(item.Connection, item.Index);
        }
    }
}

public sealed class MoveGraphNodeCommand : IUndoableCommand
{
    private readonly GraphNodeViewModel _node;
    private readonly double _oldX;
    private readonly double _oldY;
    private readonly double _newX;
    private readonly double _newY;

    public string Description => $"Move {_node.Name} node";

    public MoveGraphNodeCommand(
        GraphNodeViewModel node,
        double oldX,
        double oldY,
        double newX,
        double newY)
    {
        _node = node;
        _oldX = oldX;
        _oldY = oldY;
        _newX = newX;
        _newY = newY;
    }

    public void Execute()
    {
        _node.SetPosition(_newX, _newY);
    }

    public void Undo()
    {
        _node.SetPosition(_oldX, _oldY);
    }
}

public sealed class RenameGraphNodeCommand : IUndoableCommand
{
    private readonly GraphNodeViewModel _node;
    private readonly string _oldName;
    private readonly string _newName;

    public string Description => $"Rename {_oldName} node";

    public RenameGraphNodeCommand(GraphNodeViewModel node, string oldName, string newName)
    {
        _node = node;
        _oldName = oldName;
        _newName = newName;
    }

    public void Execute()
    {
        _node.SetNameValue(_newName);
    }

    public void Undo()
    {
        _node.SetNameValue(_oldName);
    }
}

public sealed class AddGraphConnectionCommand : IUndoableCommand
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly GraphConnectionViewModel _connection;
    private int _index;

    public string Description => $"Connect {_connection.Source.Name} to {_connection.Target.Name}";

    public AddGraphConnectionCommand(
        GraphWorkspaceViewModel graph,
        GraphNodeViewModel source,
        GraphNodeViewModel target,
        int? index = null,
        string? targetPortId = null,
        string? sourcePortId = null)
    {
        _graph = graph;
        _connection = new GraphConnectionViewModel(source, target, targetPortId, sourcePortId);
        _index = index ?? graph.Connections.Count;
    }

    public void Execute()
    {
        _index = _graph.AddConnection(_connection, _index);
    }

    public void Undo()
    {
        _graph.RemoveConnection(_connection);
    }
}

public sealed class RemoveGraphConnectionCommand : IUndoableCommand
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly GraphConnectionViewModel _connection;
    private int _index;

    public string Description => $"Disconnect {_connection.Source.Name} from {_connection.Target.Name}";

    public RemoveGraphConnectionCommand(GraphWorkspaceViewModel graph, GraphConnectionViewModel connection)
    {
        _graph = graph;
        _connection = connection;
    }

    public void Execute()
    {
        _index = _graph.RemoveConnection(_connection);
        if (_index < 0)
        {
            throw new InvalidOperationException("The connection is no longer in the graph.");
        }
    }

    public void Undo() => _graph.AddConnection(_connection, _index);
}
