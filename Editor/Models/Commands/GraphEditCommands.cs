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
    public string Description => HostTexts.Get("History.Edit", "Edit {0}: {1}", node.DisplayName, parameterName);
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
    public string Description => HostTexts.Get("History.LinkGroup", "Link {0} to group asset", node.DisplayName);
    public void Execute() => node.SetGroupAssetValue(current);
    public void Undo() => node.SetGroupAssetValue(previous);
}

public sealed class SetGroupOverridesCommand(
    GraphNodeViewModel node,
    IReadOnlyList<GroupInstanceValue>? previous,
    IReadOnlyList<GroupInstanceValue>? current) : IUndoableCommand
{
    public string Description => HostTexts.Get("History.EditInstanceValue", "Edit {0}: group instance value", node.DisplayName);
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

    public string Description => description ?? HostTexts.Get("History.UpdateLinkedGroups", "Update linked groups");

    /// <summary>The path of the canvas that this edit belongs to. The inside of a hidden graph elsewhere must then stay as it is (#604). Null: the
    /// edit may change the whole document, as a rename that its readers follow or the update of a group does.</summary>
    public IReadOnlyList<Guid>? Canvas { get; init; }

    public void Execute()
    {
        if (!_executed) HiddenGraphCheck.Require(graph, before, after, Canvas, allowRemovingHidden);
        _executed = true;
        graph.RestoreSnapshotForCommand(after);
    }

    public void Undo() => graph.RestoreSnapshotForCommand(before);
}

public sealed class AddGraphNodeCommand : IUndoableCommand
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly GraphNodeViewModel _node;
    private readonly int _index;

    public string Description => HostTexts.Get("History.AddNode", "Add {0} node", _node.OriginalNodeName);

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

    public string Description => HostTexts.Get("History.DeleteNode", "Delete {0} node", _node.DisplayName);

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

    public string Description => HostTexts.Get("History.MoveNode", "Move {0} node", _node.DisplayName);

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
    private readonly string _shownName;
    private readonly string _newName;

    public string Description => HostTexts.Get("History.RenameNode", "Rename {0} node", _shownName);

    public RenameGraphNodeCommand(GraphNodeViewModel node, string oldName, string newName)
    {
        _node = node;
        _oldName = oldName;
        _shownName = node.DisplayName; // still the old one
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

    public string Description => HostTexts.Get("History.Connect", "Connect {0} to {1}", _connection.Source.DisplayName, _connection.Target.DisplayName);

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

    public string Description => HostTexts.Get("History.Disconnect", "Disconnect {0} from {1}", _connection.Source.DisplayName, _connection.Target.DisplayName);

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
