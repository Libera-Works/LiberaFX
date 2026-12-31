using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

/// <summary>#361: an input or output card takes the type of its first wire, or the type that the author chooses.</summary>
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>A card that takes the type of a wire, with the pins that the wire then has.</summary>
    private readonly record struct TakenType(GraphNodeViewModel Node, GraphNodeDefinition Type, string? SourcePortId, string? TargetPortId);

    /// <summary>The types that an input or output card can have here; none for every other node.</summary>
    internal IReadOnlyList<GraphNodeDefinition> BoundaryChoices(GraphNodeViewModel node) =>
        Nodes.Contains(node) ? BoundaryRetype.Choices(_document._rootSnapshot, _graphPath, node.BaseDefinition.Kind) : [];

    /// <summary>Whether a new input or output card would take a wire that brings <paramref name="portType"/>.</summary>
    internal bool CanTakeType(GraphNodeKind kind, string portType) => BoundaryTypes.TryFamily(kind, out var family) && family.Of(portType) is { } type &&
        BoundaryRetype.TryPin(type, true, out _) && BoundaryRetype.Choices(_document._rootSnapshot, _graphPath, kind).Contains(type);

    internal static string BoundaryTypeLabel(GraphNodeDefinition type)
    {
        if (!GraphEnumBranchSchema.TryGetEnumDefinition(type.Kind, out var enumeration))
            return type.PortType == "Int32" ? "Int" : VariableSchema.TypeName(type.PortType);
        return LocalizationService.Shared.GetNodeLabel($"EnumBranches.Type.{enumeration.TypeId:D}", enumeration.Name);
    }

    /// <summary>Gives an input or output card another type, as one undo step. Its name, its pin and all that fits the type stay; the status line says what does not.</summary>
    /// <returns>What the new type took away, or null when the card has the type already.</returns>
    public BoundaryRetypeResult? SetBoundaryType(GraphNodeViewModel node, GraphNodeKind kind)
    {
        if (node.BaseDefinition.Kind == kind) return null;
        if (IsReadOnly || node.IsLocked) throw new InvalidOperationException(LocalizationService.Shared.Get("Inline.Locked"));
        var next = BoundaryChoices(node).FirstOrDefault(item => item.Kind == kind)
            ?? throw new InvalidOperationException(LocalizationService.Shared.Get("Messages.BoundaryType.NotHere", node.DisplayName, PlaceLabel(CurrentPlace)));
        var before = _document.CreateSnapshot();
        if (!BoundaryRetype.FitsInputs(GraphAt(before, _graphPath)!, node.Id, next))
            throw new InvalidOperationException($"A Spawnable Group supports at most {SpawnableGroupSchema.MaxInputLanes} input value lanes.");
        var result = BoundaryRetype.Apply(before, _graphPath, node.Id, next);
        ValidateSnapshot(result.Graph);
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, result.Graph, LocalizationService.Shared.Get("Messages.BoundaryType.History", node.DisplayName, BoundaryTypeLabel(next))));
        ReportBoundaryType(node.Id, next, result);
        return result;
    }

    private void ReportBoundaryType(Guid id, GraphNodeDefinition type, BoundaryRetypeResult result)
    {
        var key = (result.LostWires.Count > 0, result.ValueChanged) switch
        {
            (true, true) => "Messages.BoundaryType.WiresAndValue", (true, false) => "Messages.BoundaryType.Wires",
            (false, true) => "Messages.BoundaryType.Value", _ => "Messages.BoundaryType.Done"
        };
        SetConnectionStatus(key, Nodes.Single(node => node.Id == id).DisplayName, BoundaryTypeLabel(type), string.Join(", ", result.LostWires));
    }

    /// <summary>
    /// The input or output card that changes its type so that this wire fits: one that no wire has given a type yet, neither here nor on its pin
    /// outside. Of two such cards the target changes. Null: the types fit already, or no card can take the type.
    /// </summary>
    private TakenType? TypeFromWire(WireScene scene, GraphNodeViewModel source, string? sourcePortId, GraphNodeViewModel target, string? targetPortId, bool replaceExisting)
    {
        if (!BoundaryTypes.TryFamily(source.BaseDefinition.Kind, out _) && !BoundaryTypes.TryFamily(target.BaseDefinition.Kind, out _)) return null;
        var from = source.IsAnyReroute ? ResolveReroutePort(scene, source)
            : (source.Definition.GetOutputPortCategory(sourcePortId), source.Definition.GetOutputPortType(sourcePortId) ?? source.PortType, false);
        var to = target.IsAnyReroute ? ResolveReroutePort(scene, target)
            : (target.Definition.GetInputPortCategory(targetPortId), target.Definition.GetInputPortType(targetPortId) ?? target.PortType, false);
        if (from is not { } output || to is not { } input) return null;
        static string Type((GraphPortCategory Category, string PortType, bool) end) => end.Category == GraphPortCategory.Signal ? "Signal" : end.PortType;
        if (Type(output) == Type(input) || output.Category == input.Category && (GraphMatrixTypes.Compatible(output.PortType, input.PortType) ||
            SelectTakes(scene, source, output.PortType, output.Category, target, input.PortType, targetPortId))) return null;

        if (Take(target, Type(output), true) is { } taken && IsShaped(source, null)) return taken with { SourcePortId = sourcePortId };
        if (Take(source, Type(input), false) is not { } given || !IsShaped(target, targetPortId)) return null;
        return Broadcasts() ? null : given with { TargetPortId = targetPortId };

        TakenType? Take(GraphNodeViewModel node, string type, bool isTarget)
        {
            if (!BoundaryTypes.TryFamily(node.BaseDefinition.Kind, out var family) || node.IsLocked || family.Of(type) is not { } next ||
                !BoundaryRetype.TryPin(next, isTarget, out var pin) ||
                scene.Connections.Any(wire => (wire.Source == node || wire.Target == node) &&
                    !(replaceExisting && wire.Target == target && wire.TargetPortId == targetPortId && input.Category != GraphPortCategory.Signal)) ||
                !BoundaryRetype.Choices(_document._rootSnapshot, _graphPath, node.BaseDefinition.Kind).Contains(next) ||
                scene.Nodes.Where(other => other != node && SpawnableGroupSchema.IsInput(other.BaseDefinition.Kind)).Sum(other => SpawnableGroupSchema.InputWidth(other.PortType)) +
                    (SpawnableGroupSchema.IsInput(next.Kind) ? SpawnableGroupSchema.InputWidth(next.PortType) : 0) > SpawnableGroupSchema.MaxInputLanes ||
                BoundaryRetype.HasOuterWire(_document._rootSnapshot, _graphPath, node.Id)) return null;
            return new(node, next, pin, pin);
        }

        // A node that takes its type from its wires has one only when another wire gave it.
        bool IsShaped(GraphNodeViewModel node, string? port) => !node.IsPolymorphic || !GraphPolymorphism.TryFamily(node.BaseDefinition.Kind, out var family) ||
            port is not null && !family.DomainInputs.Contains(port) ||
            scene.Connections.Any(wire => wire.Target == node && wire.TargetPortId is { } pin && pin != port && family.DomainInputs.Contains(pin));

        bool Broadcasts() => target.IsPolymorphic && output.PortType == GraphPolymorphism.ScalarType &&
            GraphPolymorphism.TryFamily(target.BaseDefinition.Kind, out var family) && targetPortId is not null && family.BroadcastInputs.Contains(targetPortId);
    }

    /// <summary>The new type and the wire in one undo step.</summary>
    private void ConnectWithType(GraphNodeViewModel source, GraphNodeViewModel target, string? targetPortId, TakenType taken, bool replaceExisting)
    {
        var before = _document.CreateSnapshot();
        var graph = GraphAt(before, _graphPath)!;
        if (replaceExisting && target.Definition.GetInputPortCategory(targetPortId) != GraphPortCategory.Signal)
        {
            var ownedIds = Converter.Language.ExpressionNodes.CollectOwnedExpressionIds(graph.Nodes, target.Id, targetPortId);
            graph = graph with
            {
                Nodes = graph.Nodes.Where(node => !ownedIds.Contains(node.Id)).ToArray(),
                Connections = graph.Connections.Where(edge =>
                    !ownedIds.Contains(edge.SourceNodeId) && !ownedIds.Contains(edge.TargetNodeId) &&
                    (edge.TargetNodeId != target.Id || edge.TargetPortId != targetPortId)).ToArray()
            };
        }
        var result = BoundaryRetype.Apply(ReplaceGraph(before, _graphPath, 0, graph), _graphPath, taken.Node.Id, taken.Type);
        graph = GraphAt(result.Graph, _graphPath)!;
        var after = Converter.Language.ExpressionNodes.DropInvalidMarks(ReplaceGraph(result.Graph, _graphPath, 0, graph with
        {
            Connections = [.. graph.Connections, new(source.Id, target.Id, taken.TargetPortId, taken.SourcePortId)]
        }));
        ValidateSnapshot(after);
        ExecuteEdit(new ReplaceGraphSnapshotCommand(this, before, after, HostTexts.Get("History.Connect", "Connect {0} to {1}", source.DisplayName, target.DisplayName)) { Canvas = [.. _graphPath] });
        ReportBoundaryType(taken.Node.Id, taken.Type, result);
    }
}
