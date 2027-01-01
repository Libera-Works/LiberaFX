using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Conversion;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Project;

/// <summary>#564: runs the steps of a conversion on a graph that was read as text. A step knows neither the text nor the editor, so it gets the nodes and wires as raw JSON.</summary>
internal static class GraphSteps
{
    private static readonly JsonSerializerOptions Options = new() { Converters = { new JsonStringEnumConverter() }, MaxDepth = 256 };

    private sealed record RawGraph(List<RawNode> Nodes, List<RawWire> Connections);
    private sealed record RawNode(Guid Id, string Name, string Kind, double X, double Y, FCurveSnapshot? Curve, GraphSnapshot? ChildGraph, IReadOnlyList<NodeParameterSnapshot>? Parameters,
        GroupAssetReference? GroupAsset, bool IsPolymorphic, IReadOnlyList<GroupInstanceValue>? GroupOverrides, IReadOnlyList<SignalTimelineKey>? SignalKeys);
    private sealed record RawWire(Guid SourceNodeId, Guid TargetNodeId, string? TargetPortId, string? SourcePortId);

    /// <summary>The graph after the steps that it needed, and their report. Null when this version has no steps.</summary>
    public static (GraphSnapshot Graph, ConversionResult Result)? Run(GraphSnapshot graph)
    {
        if (!FileConversion.Chain.HasSteps) return null;
        var raw = JsonSerializer.SerializeToNode(new RawGraph(
            [.. graph.Nodes.Select(node => new RawNode(node.Id, node.Name, node.Kind.Value, node.X, node.Y, node.Curve, node.ChildGraph, node.Parameters, node.GroupAsset, node.IsPolymorphic,
                node.GroupOverrides, node.SignalKeys))],
            [.. graph.Connections.Select(wire => new RawWire(wire.SourceNodeId, wire.TargetNodeId, wire.TargetPortId, wire.SourcePortId))]), Options)!.AsObject();
        var result = FileConversion.Chain.ConvertGraph(raw, FileConversion.Chain.CurrentVersion);
        if (!result.Changed) return (graph, result);
        var made = raw.Deserialize<RawGraph>(Options)!;
        var wires = made.Connections.Select(wire => new GraphConnectionSnapshot(wire.SourceNodeId, wire.TargetNodeId, wire.TargetPortId, wire.SourcePortId)).ToArray();
        // #117: a node whose definition is missing stays as an unknown node.
        UnknownNodes.Register(made.Nodes.Select(node => (node.Id, node.Kind)), wires, made.Nodes.Select(node => node.ChildGraph));
        var nodes = made.Nodes.Select(node =>
        {
            if (!GraphNodeDefinition.TryFind(node.Kind, out var definition)) throw new InvalidDataException("A step of the conversion made a nameless node.");
            return new GraphNodeSnapshot(node.Id, definition!.Kind, node.Name, node.X, node.Y, definition.PortType, definition.PortCategory, node.Curve, node.ChildGraph, node.Parameters,
                node.GroupAsset, node.IsPolymorphic, node.GroupOverrides) { SignalKeys = node.SignalKeys };
        }).ToArray();
        return (EffectForm.Of(graph with { Nodes = nodes, Connections = wires }), result);
    }
}
