using System.Text.Json;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed record ExpressionInputWire(
    GraphNodeViewModel SourceNode,
    string? SourcePortId,
    GraphNodeViewModel OwnerNode,
    string? OwnerPortId);

public sealed partial class GraphWorkspaceViewModel
{
    private IReadOnlyList<ExpressionInputWire> _expressionInputWires = [];

    /// <summary>Unique (source, source port, owner, owner input) entries for wires from ordinary nodes into marked expression nodes.</summary>
    public IReadOnlyList<ExpressionInputWire> ExpressionInputWires => _expressionInputWires;

    private void RefreshExpressionInputWires()
    {
        if (Connections.Count == 0 || Nodes.Count == 0)
        {
            if (_expressionInputWires.Count == 0) return;
            _expressionInputWires = [];
            OnPropertyChanged(nameof(ExpressionInputWires));
            return;
        }
        var byId = Nodes.ToDictionary(node => node.Id);
        var list = new List<ExpressionInputWire>();
        var seen = new HashSet<ExpressionInputWire>();
        foreach (var connection in Connections)
        {
            if (connection.Source.IsExpressionNode ||
                connection.Target.ExpressionOwner is not { } ownerRef ||
                !byId.TryGetValue(ownerRef.NodeId, out var owner))
            {
                continue;
            }
            var item = new ExpressionInputWire(connection.Source, connection.SourcePortId, owner, ownerRef.PortId);
            if (seen.Add(item))
                list.Add(item);
        }
        if (_expressionInputWires.SequenceEqual(list)) return;
        _expressionInputWires = list.AsReadOnly();
        OnPropertyChanged(nameof(ExpressionInputWires));
    }

    internal void SyncExpressionMarks(GraphSnapshot normalizedLevel)
    {
        var byId = normalizedLevel.Nodes.ToDictionary(node => node.Id, node => node.ExpressionOwner);
        foreach (var node in Nodes)
        {
            if (byId.TryGetValue(node.Id, out var owner))
                node.ExpressionOwner = owner;
        }
    }
    public string? GetExpressionText(GraphNodeViewModel owner, string? portId)
    {
        if (!Nodes.Contains(owner)) return null;
        return ExpressionNodes.ToText(CreateCurrentSnapshot(), owner.Id, portId, CurrentOwnerKind(), Lines?.Names);
    }

    public void SetExpression(GraphNodeViewModel owner, string? portId, string text)
    {
        if (!Nodes.Contains(owner))
            throw new InvalidOperationException("The node is not in this graph.");
        if (IsReadOnly || owner.IsLocked || (portId is not null && owner.IsParameterLocked(portId)))
            throw new InvalidOperationException("The node or input is locked.");

        var snapshot = CreateCurrentSnapshot();
        var converted = ExpressionNodes.ToNodes(snapshot, owner.Id, portId, text, CurrentOwnerKind(), Lines?.Names, CurrentOuterNames());

        var ownedNodes = CollectOwnedExpressionNodes(owner.Id, portId);
        var ownedIds = ownedNodes.Select(node => node.Id).ToHashSet();
        var removedWires = Connections
            .Where(edge => edge.Target == owner && edge.TargetPortId == portId &&
                           !ownedIds.Contains(edge.Source.Id) && !ownedIds.Contains(edge.Target.Id))
            .ToArray();

        var commands = new List<IUndoableCommand>();
        foreach (var wire in removedWires)
            commands.Add(new RemoveGraphConnectionCommand(this, wire));
        foreach (var oldNode in ownedNodes)
            commands.Add(new DeleteGraphNodeCommand(this, oldNode));

        var remainingNodesCount = Nodes.Count - ownedNodes.Length;
        var addedById = new Dictionary<Guid, GraphNodeViewModel>(converted.Nodes.Count);
        for (var index = 0; index < converted.Nodes.Count; index++)
        {
            var spec = converted.Nodes[index];
            var definition = GraphNodeDefinition.All.Single(item => item.Kind == spec.Kind);
            var created = new GraphNodeViewModel(
                this,
                definition,
                spec.Name,
                spec.X,
                spec.Y,
                id: spec.Id,
                curve: spec.Curve,
                childGraph: spec.ChildGraph,
                parameters: spec.Parameters,
                groupAsset: spec.GroupAsset,
                isPolymorphic: spec.IsPolymorphic,
                groupOverrides: spec.GroupOverrides,
                signalKeys: spec.SignalKeys,
                expressionOwner: spec.ExpressionOwner,
                readsParameter: spec.ReadsParameter);
            addedById.Add(created.Id, created);
            commands.Add(new AddGraphNodeCommand(this, created, remainingNodesCount + index));
        }

        GraphNodeViewModel ResolveNode(Guid id) => addedById.TryGetValue(id, out var created) ? created : GetNode(id);

        var removedWireCount = Connections.Count(edge =>
            ownedIds.Contains(edge.Source.Id) || ownedIds.Contains(edge.Target.Id) ||
            (edge.Target == owner && edge.TargetPortId == portId));
        var remainingWiresCount = Connections.Count - removedWireCount;
        for (var index = 0; index < converted.Wires.Count; index++)
        {
            var wire = converted.Wires[index];
            commands.Add(new AddGraphConnectionCommand(
                this,
                ResolveNode(wire.SourceNodeId),
                ResolveNode(wire.TargetNodeId),
                remainingWiresCount + index,
                targetPortId: wire.TargetPortId,
                sourcePortId: wire.SourcePortId));
        }

        if (commands.Count > 0)
        {
            ExecuteEdit(new CompositeUndoableCommand(
                LocalizationService.Shared.Get("Messages.History.SetExpression"), commands));
        }
        RefreshTypeDiagnostics();
        KeepSelected(owner);
    }

    public void RemoveExpression(GraphNodeViewModel owner, string? portId, JsonElement literalValue)
    {
        if (!Nodes.Contains(owner))
            throw new InvalidOperationException("The node is not in this graph.");
        if (IsReadOnly || owner.IsLocked || (portId is not null && owner.IsParameterLocked(portId)))
            throw new InvalidOperationException("The node or input is locked.");

        var parameter = FindInputParameter(owner.Definition, portId);
        if (parameter is not null && !NodeParameter.IsValidValue(parameter.Type, literalValue))
            throw new ArgumentException("The value is invalid for this parameter.", nameof(literalValue));

        var ownedNodes = CollectOwnedExpressionNodes(owner.Id, portId);
        var ownedIds = ownedNodes.Select(node => node.Id).ToHashSet();
        var externalWires = Connections
            .Where(edge => edge.Target == owner && edge.TargetPortId == portId &&
                           !ownedIds.Contains(edge.Source.Id) && !ownedIds.Contains(edge.Target.Id))
            .ToArray();

        var commands = new List<IUndoableCommand>();
        foreach (var wire in externalWires)
            commands.Add(new RemoveGraphConnectionCommand(this, wire));
        foreach (var oldNode in ownedNodes)
            commands.Add(new DeleteGraphNodeCommand(this, oldNode));

        if (parameter is not null && !NodeParameter.ValuesEqual(owner.GetParameterValue(parameter), literalValue))
        {
            var parameters = owner.Parameters?.ToList() ?? [];
            var existingIndex = parameters.FindIndex(item => item.Id == parameter.Id);
            var updated = new NodeParameterSnapshot(parameter.Id, parameter.Type, literalValue.Clone());
            if (existingIndex < 0) parameters.Add(updated);
            else parameters[existingIndex] = updated;
            commands.Add(new SetNodeParametersCommand(owner, owner.Parameters, parameters.AsReadOnly(),
                LocalizationService.Shared.GetNodeLabel(parameter.DisplayNameKey, parameter.Name)));
        }

        if (commands.Count == 0) return;
        ExecuteEdit(new CompositeUndoableCommand(
            LocalizationService.Shared.Get("Messages.History.RemoveExpression"), commands));
        RefreshTypeDiagnostics();
        KeepSelected(owner);
    }

    // Selecting it again would build its rows anew under the hands of who types in one.
    private void KeepSelected(GraphNodeViewModel node)
    {
        if (Nodes.Contains(node) && (SelectedNode != node || _selectedNodes.Count != 1)) SelectNode(node);
    }

    private static NodeParameterDefinition? FindInputParameter(GraphNodeDefinition definition, string? portId)
    {
        if (portId is not null)
            return definition.Parameters.FirstOrDefault(parameter => parameter.Id == portId);
        if (definition.InputPorts is null)
            return definition.Parameters.FirstOrDefault(parameter => !parameter.Hidden);
        return null;
    }

    private GraphNodeViewModel[] CollectOwnedExpressionNodes(Guid ownerId, string? portId)
    {
        var ids = ExpressionNodes.CollectOwnedExpressionIds(Nodes.Select(SnapshotOf), ownerId, portId);
        return ids.Count == 0 ? [] : Nodes.Where(node => ids.Contains(node.Id)).ToArray();
    }
}
