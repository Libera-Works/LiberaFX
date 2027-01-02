using Avalonia;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    public GraphSnapshot ApplyPlan(LiberaGraphEditPlan plan)
    {
        ArgumentNullException.ThrowIfNull(plan);
        ArgumentNullException.ThrowIfNull(plan.Nodes);
        ArgumentNullException.ThrowIfNull(plan.Connections);
        if (!Enum.IsDefined(plan.Layout))
        {
            throw new ArgumentException("Unknown graph layout mode.");
        }
        if (plan.Changes is { Count: > 0 } || plan.Nodes.Any(node => node?.Values is { Count: > 0 })) return ApplyPlanWithValues(plan);

        if (plan.Nodes.Count == 0)
        {
            throw new ArgumentException("A graph plan must contain at least one node.", nameof(plan));
        }
        ValidateSpawnPlacement(plan.Nodes.Where(node => node is not null).Select(node => node.Kind));

        if (plan.Blocks is { Count: > 0 })
        {
            plan = GraphPlanBlocks.Expand(plan, AvailableNodeDefinitions.ToArray(),
                Nodes.Where(node => node.IsNamedRerouteDeclaration || node.IsNamedRerouteUsage).Select(node => GetNamedRerouteName(node) ?? ""),
                Nodes.Count == 0 ? 80 : Nodes.Max(node => GraphFlowLayout.Bounds(node).Bottom) + 80);
        }

        var commands = new List<IUndoableCommand>();
        var nodesByKey = new Dictionary<string, GraphNodeViewModel>(StringComparer.Ordinal);
        for (var index = 0; index < plan.Nodes.Count; index++)
        {
            var specification = plan.Nodes[index];
            if (specification is null || string.IsNullOrWhiteSpace(specification.Key))
            {
                throw new ArgumentException("Node keys must not be empty.", nameof(plan));
            }

            var node = CreatePlannedNode(specification);
            if (!nodesByKey.TryAdd(specification.Key, node))
            {
                throw new ArgumentException("Node keys must be unique.", nameof(plan));
            }

            commands.Add(new AddGraphNodeCommand(this, node, Nodes.Count + index));
        }

        // The ends first: the types of a plan follow from all its wires, in whatever order it lists them.
        var wires = new List<(Wire Wire, LiberaGraphConnectionSpec Specification)>(plan.Connections.Count);
        foreach (var specification in plan.Connections)
        {
            if (specification is null ||
                string.IsNullOrWhiteSpace(specification.SourceKey) ||
                string.IsNullOrWhiteSpace(specification.TargetKey))
            {
                throw new ArgumentException("Connection node keys must not be empty.", nameof(plan));
            }

            if (!nodesByKey.TryGetValue(specification.SourceKey, out var from) ||
                !nodesByKey.TryGetValue(specification.TargetKey, out var to))
            {
                throw new ArgumentException(
                    "Each connection must reference node keys in the same graph plan.",
                    nameof(plan));
            }
            wires.Add((new(from, NamedOutput(from, specification.SourcePortId), to, NamedInput(from, NamedOutput(from, specification.SourcePortId), to, specification.TargetPortId)), specification));
        }
        var plannedNodes = nodesByKey.Values.Select(PlannedSnapshot).ToArray();
        var types = GraphPolymorphism.Resolve(new GraphSnapshot(plannedNodes, wires.Select(item =>
            new GraphConnectionSnapshot(item.Wire.Source.Id, item.Wire.Target.Id, item.Wire.TargetPortId, item.Wire.SourcePortId)).ToArray()), CurrentOuterNames());
        foreach (var node in nodesByKey.Values) node.ApplyResolvedDefinition(types[node.Id]);

        // Then wire by wire, by the rule of a single wire (WireProblem), against the graph and the wires before it.
        var before = CurrentScene();
        var earlier = before.Connections.ToList();
        var scene = new WireScene([.. before.Nodes, .. nodesByKey.Values], earlier);
        var plannedConnections = new List<GraphConnectionSnapshot>(wires.Count);
        for (var index = 0; index < wires.Count; index++)
        {
            var (wire, specification) = wires[index];
            var (source, sourcePortId, target, targetPortId) = wire;
            if (WireProblem(scene, source, target, targetPortId, sourcePortId) is { } problem)
            {
                var taken = problem == InputTaken ? nodesByKey.Where(item => earlier.Any(edge =>
                    edge.Source == item.Value && edge.Target == target && edge.TargetPortId == targetPortId)).Select(item => $"'{item.Key}' in this plan").FirstOrDefault() : null;
                throw new ArgumentException(GraphPortMessages.Explain(problem, source, sourcePortId, target, targetPortId,
                    taken, specification.SourceKey, specification.TargetKey));
            }
            earlier.Add(wire);

            commands.Add(new AddGraphConnectionCommand(
                this,
                source,
                target,
                Connections.Count + index,
                targetPortId,
                sourcePortId));
            plannedConnections.Add(new GraphConnectionSnapshot(
                source.Id, target.Id, targetPortId, sourcePortId));
        }

        if (plan.Layout != GraphLayoutMode.Manual)
        {
            var additions = nodesByKey.Values.ToArray();
            var pinned = plan.Nodes.Where(spec => spec.IsPositionFixed).Select(spec => nodesByKey[spec.Key].Id).ToHashSet();
            var top = Nodes.Count == 0 ? 80 : Nodes.Max(node => GraphFlowLayout.Bounds(node).Bottom) + 80;
            var moves = GraphFlowLayout.Arrange(additions, plannedConnections, Nodes.ToArray(), pinned,
                plan.Layout, new Point(80, top));
            foreach (var move in moves)
            {
                nodesByKey.Values.First(node => node.Id == move.NodeId).SetPosition(move.X, move.Y);
            }
        }
        var current = CreateCurrentSnapshot();
        // In its place in the document: a Field, Topology or Attribute graph has nodes that the effect graph refuses.
        ValidateSnapshot(ReplaceGraph(CreateSnapshot(), _graphPath, 0, current with
        {
            Nodes = [.. current.Nodes, .. nodesByKey.Values.Select(PlannedSnapshot)],
            Connections = [.. current.Connections, .. plannedConnections]
        }));
        ExecuteEdit(new CompositeUndoableCommand(HostTexts.Get("History.GraphPlan", "Apply graph plan"), commands));
        _nextNodeIndex += plan.Nodes.Count;
        return CreateCurrentSnapshot();
    }

    /// <summary>The sizes of cards that are not there (#364).</summary>
    internal void Reckon(IReadOnlyCollection<GraphNodeViewModel> nodes)
    {
        var inputs = Connections.ToLookup(wire => wire.Target, wire => wire.TargetPortId ?? "");
        var outputs = Connections.ToLookup(wire => wire.Source, wire => wire.SourcePortId ?? "");
        foreach (var node in nodes) node.Reckon(inputs[node].ToHashSet(), outputs[node].ToHashSet());
    }

    internal static GraphNodeSnapshot PlannedSnapshot(GraphNodeViewModel node) => new(
        node.Id, node.BaseDefinition.Kind, node.Name, node.X, node.Y, node.BaseDefinition.PortType, node.BaseDefinition.PortCategory,
        node.Curve, node.ChildGraph, node.Parameters, node.GroupAsset, node.IsPolymorphic, node.GroupOverrides);

    private GraphNodeViewModel CreatePlannedNode(LiberaGraphNodeSpec specification)
    {
        if ((specification.Kind == GraphNodeKind.GraphGroup || specification.Kind == GraphNodeKind.SpawnableGroup ||
             CpuParticleSchema.HasChild(specification.Kind)) && _graphPath.Count >= MaxGraphDepth)
        {
            throw new ArgumentException("The graph hierarchy has reached its maximum depth.");
        }

        var definition = AvailableNodeDefinitions.FirstOrDefault(item => item.Kind == specification.Kind)
            ?? throw new ArgumentException($"Unsupported node kind '{specification.Kind}'.");
        if (specification.IsPolymorphic && !GraphPolymorphism.TryFamily(specification.Kind, out _))
        {
            throw new ArgumentException("The node has no polymorphic family.");
        }

        if (string.IsNullOrWhiteSpace(specification.Name))
        {
            throw new ArgumentException("Node names must not be empty.");
        }

        if (!double.IsFinite(specification.X) || !double.IsFinite(specification.Y))
        {
            throw new ArgumentException("Node positions must be finite numbers.");
        }

        var plannedId = specification.Id ?? Guid.NewGuid();
        return new GraphNodeViewModel(
            this,
            definition,
            specification.Name,
            specification.X,
            specification.Y,
            id: plannedId,
            childGraph: specification.ChildGraph,
            parameters: GpuParticleEditorService.IsGpu(specification.Kind) &&
                specification.Parameters?.Any(p => p.Id == GpuParticleEditorService.ParameterId) != true
                ? [.. specification.Parameters ?? [], .. GpuParticleEditorService.InitialParameters(plannedId, specification.Kind)]
                : specification.Parameters,
            isPolymorphic: specification.IsPolymorphic);
    }
}
