using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>What the text of an effect knows beside its graph: the names of the lines, and what no line belongs to. The document keeps it from opening to
/// saving, so a line keeps its name when its card gets another title.</summary>
public sealed record EffectLines(IReadOnlyDictionary<Guid, string> Names, EffectFile? Loose);

/// <summary>
/// #395 stage 5: one graph, one form. What can be stored in two ways without a difference in the result has one here: the order of the wires, the comments after the
/// nodes, a calculation that takes the type of its wires, a list of parameters that is empty and never missing, and the renderer of a Render Output. The text has exactly this form,
/// and a package is made from it, so an effect gives the same package before and after it was saved.
/// </summary>
public static class EffectForm
{
    internal const string Link = "link";

    public static GraphSnapshot Of(GraphSnapshot graph) => Of(graph, null);

    private static GraphSnapshot Of(GraphSnapshot graph, GraphNodeDefinition? owner)
    {
        var nodes = new List<GraphNodeSnapshot>(graph.Nodes.Count);
        foreach (var node in graph.Nodes.Where(node => node.Kind != GraphNodeKind.Comment))
        {
            var known = Known(node.Kind);
            var made = node.Parameters is null ? node with { Parameters = [] } : node;
            if (EffectCalls.IsRenderer(known, RenderGraphSchema.RendererTypeParameter)) made = made with { Parameters = WithRenderer(made.Parameters!, owner) };
            if (IsLinked(node.Kind)) made = made with { Parameters = WithLink(made.Parameters!, null) };
            nodes.Add(node.ChildGraph is { } child ? made with { ChildGraph = Of(child, known) } : made);
        }
        Follow(nodes, graph.Connections);
        NamedValues.Order(nodes, NamedValues.Of(graph with { Nodes = nodes }));
        var wires = Wires(nodes, graph.Connections, node => Effective(node));
        nodes.AddRange(graph.Nodes.Where(node => node.Kind == GraphNodeKind.Comment).Select(node => node.Parameters is null ? node with { Parameters = [] } : node));
        return graph with { Nodes = nodes, Connections = wires };
    }

    private static GraphNodeDefinition? Known(GraphNodeKind kind) => GraphNodeDefinition.Find(kind) is { } known && !UnknownNodes.IsUnknown(known) ? known : null;

    private static GraphNodeDefinition? Effective(GraphNodeSnapshot node)
    {
        try { return Known(node.Kind) is null ? null : NodePins.Effective(node); }
        // Parameters that say nonsense are reported where they are used.
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or KeyNotFoundException or FormatException or JsonException) { return null; }
    }

    // ---- Parameters

    /// <summary>The renderer that a Render Output belongs to stands first; one that says none belongs to the card it is in.</summary>
    internal static IReadOnlyList<NodeParameterSnapshot> WithRenderer(IReadOnlyList<NodeParameterSnapshot> parameters, GraphNodeDefinition? owner)
    {
        var own = parameters.FirstOrDefault(item => item.Id == RenderGraphSchema.RendererTypeParameter);
        if (own is null && RendererOf(owner) is { } renderer) own = new(RenderGraphSchema.RendererTypeParameter, "string", JsonSerializer.SerializeToElement(renderer));
        return own is null || parameters.Count > 0 && ReferenceEquals(parameters[0], own) ? parameters : [own, .. parameters.Where(item => !ReferenceEquals(item, own))];
    }

    /// <summary>The id of the renderer that a card is, as its Render Output has it.</summary>
    internal static string? RendererOf(GraphNodeDefinition? owner) => owner?.RenderGraph is null ? null : owner.TypeId.ToString("D");

    /// <summary>The id by which renderers find a particle parameter stands last; <paramref name="link"/> puts one there.</summary>
    internal static IReadOnlyList<NodeParameterSnapshot> WithLink(IReadOnlyList<NodeParameterSnapshot> parameters, string? link)
    {
        var own = link is null ? parameters.FirstOrDefault(item => item.Id == Link) : new(Link, "string", JsonSerializer.SerializeToElement(link));
        return own is null ? parameters : [.. parameters.Where(item => item.Id != Link), own];
    }

    internal static bool IsLinked(GraphNodeKind kind) => kind.Value == "ImageParticleParam";

    /// <summary>The id of a particle parameter that its line does not say, or null when the line says it.</summary>
    internal static string? LinkOf(GraphNodeSnapshot node) => IsLinked(node.Kind) &&
        node.Parameters?.FirstOrDefault(item => item.Id == Link) is { Type: "string", Value.ValueKind: JsonValueKind.String } link &&
        link.Value.GetString() is { } words && Guid.TryParseExact(words, "D", out var id) && id.ToString("D") == words ? words : null;

    // ---- Curves

    /// <summary>The keys of a curve have no ids in the text: they follow from the line and their place (<see cref="EffectReader"/>).</summary>
    internal static GraphNodeSnapshot WithKeys(GraphNodeSnapshot node, Func<int, Guid> id)
    {
        var next = 0;
        FCurveSnapshot? Curve(FCurveSnapshot? curve) => curve is null ? null : new(curve.Keys.Select(key => key with { Id = id(next++) }).ToArray());
        return node with
        {
            Curve = Curve(node.Curve),
            GroupOverrides = node.GroupOverrides?.Select(item => item with { Components = item.Components.Select(part => part with { Curve = Curve(part.Curve) }).ToArray() }).ToArray()
        };
    }

    // ---- Types

    private static readonly string[] Signs = ["Add", "Subtract", "Multiply", "Divide"];
    private static readonly Lazy<IReadOnlyDictionary<GraphNodeKind, (PolymorphicFamily Family, string Type)>> Calculations = new(() =>
        Signs.SelectMany(sign => new[] { sign, "Image" + sign }).Select(kind => GraphPolymorphism.TryFamily(new(kind), out var family) ? family : null).OfType<PolymorphicFamily>()
            .SelectMany(family => family.Variants.Where(variant => variant.Value.Kind != family.BaseKind).Select(variant => (variant.Value.Kind, Value: (family, variant.Key))))
            .ToDictionary(item => item.Kind, item => item.Value));

    /// <summary>A node of a family takes the type of its wires. A calculation (+ - * /) that somebody made for one type does it too, where its wires say that type anyway.</summary>
    private static void Follow(List<GraphNodeSnapshot> nodes, IReadOnlyList<GraphConnectionSnapshot> wires)
    {
        var typed = new Dictionary<int, GraphNodeSnapshot>();
        for (var index = 0; index < nodes.Count; index++)
        {
            var node = nodes[index];
            if (GraphPolymorphism.TryFamily(node.Kind, out _)) nodes[index] = node with { IsPolymorphic = true };
            else if (Calculations.Value.TryGetValue(node.Kind, out var made) && node.Parameters!.All(item => item.Type == made.Type || item.Type == GraphPolymorphism.ScalarType))
            {
                typed[index] = node;
                nodes[index] = node with { Kind = made.Family.BaseKind, IsPolymorphic = true, PortType = Known(made.Family.BaseKind)!.PortType };
            }
        }
        while (typed.Count > 0)
        {
            IReadOnlyDictionary<Guid, GraphNodeDefinition>? resolved = null;
            try { resolved = GraphPolymorphism.Resolve(new(nodes, wires)); }
            catch (Exception error) when (error is InvalidDataException or KeyNotFoundException or InvalidOperationException or ArgumentException) { } // wires that end nowhere are reported elsewhere
            var wrong = typed.Where(item =>
            {
                var (family, type) = Calculations.Value[item.Value.Kind];
                return resolved is null || family.DomainInputs.Any(port => resolved[item.Value.Id].GetInputPortType(port) != type);
            }).ToArray();
            if (wrong.Length == 0) return;
            foreach (var (index, node) in wrong)
            {
                nodes[index] = node;
                typed.Remove(index);
            }
        }
    }

    // ---- Wires

    /// <summary>The order of wires: by the place of the node where they end; there the Signal that starts it, then its pins in their order; on one pin by where they come from.</summary>
    internal static IReadOnlyList<GraphConnectionSnapshot> Wires(IReadOnlyList<GraphNodeSnapshot> nodes, IReadOnlyList<GraphConnectionSnapshot> wires,
        Func<GraphNodeSnapshot, GraphNodeDefinition?> definition)
    {
        if (wires.Count < 2) return wires;
        var places = new Dictionary<Guid, int>(nodes.Count);
        for (var index = 0; index < nodes.Count; index++) places.TryAdd(nodes[index].Id, index);
        int Place(Guid id) => places.GetValueOrDefault(id, int.MaxValue);
        var ordered = new List<GraphConnectionSnapshot>(wires.Count);
        foreach (var group in wires.GroupBy(wire => wire.TargetNodeId).OrderBy(group => Place(group.Key)))
        {
            var all = group.ToArray();
            if (all.Length == 1 || !places.TryGetValue(group.Key, out var at))
            {
                ordered.AddRange(all);
                continue;
            }
            var ports = definition(nodes[at])?.InputPorts ?? [];
            var main = ports.FirstOrDefault(port => port.Category == GraphPortCategory.Signal)?.Id;
            int Pin(string? port)
            {
                if (port is not null && port == main) return -1;
                for (var index = 0; index < ports.Count; index++)
                    if (ports[index].Id == port) return index;
                return int.MaxValue;
            }
            ordered.AddRange(all.OrderBy(wire => Pin(wire.TargetPortId)).ThenBy(wire => wire.TargetPortId, StringComparer.Ordinal)
                .ThenBy(wire => Place(wire.SourceNodeId)).ThenBy(wire => wire.SourcePortId, StringComparer.Ordinal));
        }
        return ordered;
    }
}
