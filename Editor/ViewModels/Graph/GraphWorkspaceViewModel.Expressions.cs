using System.Text.Json;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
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
        var converted = ExpressionNodes.ToNodes(snapshot, owner.Id, portId, text, CurrentOwnerKind(), Lines?.Names);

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
                expressionOwner: spec.ExpressionOwner);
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
            ExecuteEdit(commands.Count == 1
                ? commands[0]
                : new CompositeUndoableCommand("Set expression", commands));
        }
        RefreshTypeDiagnostics();
        if (Nodes.Contains(owner)) SelectNode(owner);
    }

    public void ChangeExpression(GraphNodeViewModel owner, string? portId, string text) =>
        SetExpression(owner, portId, text);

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
            commands.Add(new SetNodeParametersCommand(owner, owner.Parameters, parameters.AsReadOnly(), parameter.Name));
        }

        if (commands.Count == 0) return;
        ExecuteEdit(commands.Count == 1
            ? commands[0]
            : new CompositeUndoableCommand("Remove expression", commands));
        RefreshTypeDiagnostics();
        if (Nodes.Contains(owner)) SelectNode(owner);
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
