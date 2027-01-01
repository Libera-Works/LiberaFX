using System.Text.Json;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>What another type of an input or output took away.</summary>
/// <param name="Graph">The whole document with the card in its new type.</param>
/// <param name="LostWires">The wires that do not fit any more, as "source → target".</param>
/// <param name="ValueChanged">Whether a value that an author had set is not the same in the new type.</param>
public sealed record BoundaryRetypeResult(GraphSnapshot Graph, IReadOnlyList<string> LostWires, bool ValueChanged);

/// <summary>#361: gives an input or output card (<see cref="BoundaryTypes"/>) another type. The card, its pin and what still fits stay.</summary>
public static class BoundaryRetype
{
    private const string Value = "value";

    /// <summary>The types the card can have where it is; one or none: there is nothing to choose.</summary>
    public static IReadOnlyList<GraphNodeDefinition> Choices(GraphSnapshot root, IReadOnlyList<Guid> path, GraphNodeKind kind)
    {
        if (!BoundaryTypes.TryFamily(kind, out var family)) return [];
        // The output of an emission is the number of particles.
        if (GroupBoundarySchema.IsOutput(kind) && Owner(root, path) is { } owner && ParticleEmission.IsStage(owner.Kind)) return [.. family.Variants.Where(item => item.Kind == kind)];
        return family.UsableIn(NodeAvailability.PlaceOf(root, path)).ToArray();
    }

    /// <summary>Whether a wire outside is on the pin that the card makes.</summary>
    public static bool HasOuterWire(GraphSnapshot root, IReadOnlyList<Guid> path, Guid nodeId)
    {
        var graph = root;
        foreach (var at in path)
        {
            if (graph.Connections.Any(edge => IsOwn(edge, at, nodeId))) return true;
            if (graph.Nodes.FirstOrDefault(node => node.Id == at) is not { ChildGraph: { } child } owner) return false;
            if (owner.Kind == GpuParticleEditorService.Kind && GpuKernelGroups.IsWired(owner, nodeId)) return true;
            graph = child;
        }
        return false;
    }

    /// <summary>Whether the inputs of the Spawnable Group still fit when the card has the type of <paramref name="next"/>.</summary>
    public static bool FitsInputs(GraphSnapshot graph, Guid nodeId, GraphNodeDefinition next) => !SpawnableGroupSchema.IsInput(next.Kind) ||
        graph.Nodes.Where(node => node.Id != nodeId && SpawnableGroupSchema.IsInput(node.Kind)).Sum(node => SpawnableGroupSchema.InputWidth(node.PortType)) +
            SpawnableGroupSchema.InputWidth(next.PortType) <= SpawnableGroupSchema.MaxInputLanes;

    /// <summary>The pin of the card in a type, which is the only one on that side; false: the type has none there.</summary>
    public static bool TryPin(GraphNodeDefinition definition, bool input, out string? port)
    {
        var ports = input ? definition.InputPorts?.Select(item => item.Id).ToArray() : definition.OutputPorts?.Select(item => item.Id).ToArray();
        port = ports is { Length: > 0 } ? ports[0] : null;
        return ports is not { Length: 0 };
    }

    public static BoundaryRetypeResult Apply(GraphSnapshot root, IReadOnlyList<Guid> path, Guid nodeId, GraphNodeDefinition next)
    {
        var lost = new List<string>();
        var changed = false;
        var old = GraphNodeDefinition.Find(Node(root, path, nodeId).Kind)!;
        var otherCategory = old.PortCategory != next.PortCategory;
        IReadOnlyDictionary<Guid, GroupExposedItem?>? exposed = null; // the items of the graph that show the value, null: the item is gone

        GraphSnapshot At(GraphSnapshot graph, int depth)
        {
            var own = depth == path.Count ? nodeId : path[depth];
            GraphSnapshot after;
            if (depth == path.Count)
            {
                after = graph with
                {
                    Nodes = graph.Nodes.Select(node => node.Id == nodeId ? Retyped(node, old, next, ref changed) : node).ToArray(),
                    Connections = Ports(graph.Connections)
                };
                (after, exposed) = Exposed(after);
            }
            else
            {
                after = graph with
                {
                    Nodes = graph.Nodes.Select(node =>
                    {
                        if (node.Id != own) return node;
                        var inner = node with { ChildGraph = At(node.ChildGraph!, depth + 1) };
                        return depth == path.Count - 1 && exposed is { Count: > 0 } ? inner with { GroupOverrides = Overrides(inner.GroupOverrides) } : inner;
                    }).ToArray()
                };
            }
            return Fitting(graph, after, edge => IsOwn(edge, own, depth == path.Count ? null : nodeId), NodeAvailability.PlaceOf(root, [.. path.Take(depth)]));
        }

        IReadOnlyList<GraphConnectionSnapshot> Ports(IReadOnlyList<GraphConnectionSnapshot> connections)
        {
            var (hasInput, hasOutput) = (TryPin(next, true, out var input), TryPin(next, false, out var output));
            return connections.Select(edge => edge.TargetNodeId == nodeId && hasInput ? edge with { TargetPortId = input }
                : edge.SourceNodeId == nodeId && hasOutput ? edge with { SourcePortId = output } : edge).ToArray();
        }

        // The wires of the pin that do not fit, also behind a reroute, go.
        GraphSnapshot Fitting(GraphSnapshot before, GraphSnapshot after, Func<GraphConnectionSnapshot, bool> isOwn, NodePlace place)
        {
            if (!after.Connections.Any(isOwn)) return after;
            var names = after.Nodes.ToDictionary(node => node.Id);
            GraphSnapshot Without(GraphSnapshot graph, Func<GraphConnectionSnapshot, bool> gone)
            {
                foreach (var edge in graph.Connections.Where(gone)) lost.Add($"{names[edge.SourceNodeId].Name} → {names[edge.TargetNodeId].Name}");
                return graph with { Connections = graph.Connections.Where(edge => !gone(edge)).ToArray() };
            }
            if (otherCategory) return Without(after, isOwn);
            static (Guid, string?, Guid) Key(GraphTypeDiagnostic item) => (item.NodeId, item.InputPortId, item.SourceNodeId);
            var known = GraphTypeDiagnostics.Analyze(before, includeChildren: false, place: place).Select(Key).ToHashSet();
            while (true)
            {
                var near = Near(after, isOwn, names);
                var wrong = GraphTypeDiagnostics.Analyze(after, includeChildren: false, place: place).Select(Key).Where(key => !known.Contains(key)).ToHashSet();
                bool Gone(GraphConnectionSnapshot edge) => near.Contains(edge) && wrong.Contains((edge.TargetNodeId, edge.TargetPortId, edge.SourceNodeId));
                if (!after.Connections.Any(Gone)) return after;
                after = Without(after, Gone);
            }
        }

        (GraphSnapshot, IReadOnlyDictionary<Guid, GroupExposedItem?>) Exposed(GraphSnapshot graph)
        {
            var result = new Dictionary<Guid, GroupExposedItem?>();
            foreach (var item in graph.ExposedItems ?? [])
            {
                if (item.Targets.All(target => target.NodeId != nodeId)) continue;
                var id = item.Targets[0].ParameterId;
                var (from, to) = (old.Parameters.FirstOrDefault(parameter => parameter.Id == id), next.Parameters.FirstOrDefault(parameter => parameter.Id == id));
                if (to is not null && from?.Type == to.Type) continue;
                result.Add(item.Id, to is not null && GroupExposedItems.SupportsParameter(next, to) && id == Value
                    ? item with { Minimum = null, Maximum = null, Step = null, Presentation = null } : null);
                changed |= result[item.Id] is null || result[item.Id] != item;
            }
            return (result.Count == 0 ? graph : graph with
            {
                ExposedItems = graph.ExposedItems!.Select(item => result.TryGetValue(item.Id, out var edited) ? edited : item).OfType<GroupExposedItem>().ToArray()
            }, result);
        }

        IReadOnlyList<GroupInstanceValue>? Overrides(IReadOnlyList<GroupInstanceValue>? values)
        {
            if (values is null) return null;
            var kept = new List<GroupInstanceValue>();
            foreach (var value in values)
            {
                if (!exposed!.TryGetValue(value.ItemId, out var item)) { kept.Add(value); continue; }
                if (item is null || value.Components[0].Value is not { } json) { changed = true; continue; }
                kept.Add(value with { Components = [new(Convert(json, Parameter(old)!.Type, Parameter(next)!, ref changed))] });
            }
            return kept.Count == 0 ? null : kept;
        }

        var graph = At(root, 0);
        return new(graph, lost, changed);
    }

    private static NodeParameterDefinition? Parameter(GraphNodeDefinition definition) => definition.Parameters.FirstOrDefault(parameter => parameter.Id == Value);

    private static GraphNodeSnapshot? Owner(GraphSnapshot root, IReadOnlyList<Guid> path) => path.Count == 0 ? null : Node(root, [.. path.Take(path.Count - 1)], path[^1]);

    private static GraphNodeSnapshot Node(GraphSnapshot root, IReadOnlyList<Guid> path, Guid id)
    {
        foreach (var owner in path) root = root.Nodes.Single(node => node.Id == owner).ChildGraph!;
        return root.Nodes.Single(node => node.Id == id);
    }

    // On the card itself every wire is its own; on a graph around it, those of the pins with the ID of the card.
    private static bool IsOwn(GraphConnectionSnapshot edge, Guid at, Guid? pin)
    {
        bool Is(string? port) => pin is not { } id || port is not null &&
            (port.Contains(id.ToString("N"), StringComparison.Ordinal) || port.Contains(id.ToString("D"), StringComparison.Ordinal));
        return edge.TargetNodeId == at && Is(edge.TargetPortId) || edge.SourceNodeId == at && Is(edge.SourcePortId);
    }

    private static HashSet<GraphConnectionSnapshot> Near(GraphSnapshot graph, Func<GraphConnectionSnapshot, bool> isOwn, Dictionary<Guid, GraphNodeSnapshot> nodes)
    {
        var near = graph.Connections.Where(isOwn).ToHashSet();
        var seen = new HashSet<Guid>();
        var pending = new Queue<GraphConnectionSnapshot>(near);
        while (pending.TryDequeue(out var edge))
            foreach (var end in new[] { edge.SourceNodeId, edge.TargetNodeId })
                if (nodes[end].Kind.Value == "Reroute" && seen.Add(end))
                    foreach (var next in graph.Connections.Where(item => item.SourceNodeId == end || item.TargetNodeId == end))
                        if (near.Add(next)) pending.Enqueue(next);
        return near;
    }

    private static GraphNodeSnapshot Retyped(GraphNodeSnapshot node, GraphNodeDefinition old, GraphNodeDefinition next, ref bool changed)
    {
        var parameters = new List<NodeParameterSnapshot>();
        foreach (var parameter in node.Parameters ?? [])
        {
            var (from, to) = (old.Parameters.FirstOrDefault(item => item.Id == parameter.Id), next.Parameters.FirstOrDefault(item => item.Id == parameter.Id));
            if (from is null || to?.Type == parameter.Type) { parameters.Add(parameter); continue; } // a mark of the editor, or the same choice
            if (NodeParameter.ValuesEqual(parameter.Value, from.DefaultValue)) continue;
            if (to is null || parameter.Id != Value) changed = true;
            else parameters.Add(new(to.Id, to.Type, Convert(parameter.Value, parameter.Type, to, ref changed)));
        }
        var signal = next.PortCategory == GraphPortCategory.Signal;
        if (!signal && node.SignalKeys is { Count: > 0 }) changed = true;
        return node with
        {
            Kind = next.Kind, PortType = next.PortType, PortCategory = next.PortCategory,
            Name = node.Name == old.Name ? next.Name : node.Name,
            Parameters = parameters.Count == 0 ? null : parameters, SignalKeys = signal ? node.SignalKeys : null
        };
    }

    /// <summary>A value in another type: a number becomes every component, a vector keeps its first ones; a new alpha is 1.</summary>
    private static JsonElement Convert(JsonElement value, string type, NodeParameterDefinition to, ref bool changed)
    {
        double[]? from = type switch
        {
            "bool" => [value.GetBoolean() ? 1 : 0],
            "float" or "int" => [value.GetDouble()],
            "vector2" or "vector3" or "vector4" or "color" => value.EnumerateArray().Select(item => item.GetDouble()).ToArray(),
            _ => null
        };
        var width = to.Type switch { "vector2" => 2, "vector3" => 3, "vector4" or "color" => 4, "float" or "int" or "bool" => 1, _ => 0 };
        if (from is null || width == 0) { changed = true; return to.DefaultValue.Clone(); }
        if (width == 1)
        {
            var number = from[0];
            changed |= from.Any(item => item != number);
            if (to.Type == "float") return JsonSerializer.SerializeToElement(number);
            if (to.Type == "bool") { changed |= number is not (0 or 1); return JsonSerializer.SerializeToElement(number != 0); }
            var whole = Math.Clamp(Math.Round(number), int.MinValue, int.MaxValue);
            changed |= whole != number;
            return JsonSerializer.SerializeToElement((int)whole);
        }
        var alpha = to.Type == "color" ? 1d : 0;
        for (var index = width; index < from.Length; ++index) changed |= from[index] != (type == "color" && index == 3 ? 1 : 0);
        return JsonSerializer.SerializeToElement(Enumerable.Range(0, width).Select(index =>
            from.Length == 1 ? index == 3 && to.Type == "color" ? alpha : from[0] : index < from.Length ? from[index] : index == 3 ? alpha : 0).ToArray());
    }
}
