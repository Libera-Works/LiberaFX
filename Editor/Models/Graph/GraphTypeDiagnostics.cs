namespace LiberaFx.Models.Graph;

public sealed record GraphTypeDiagnostic(Guid NodeId, string? InputPortId, Guid SourceNodeId,
    string SourceType, string ExpectedType)
{
    public GraphConversionResolution Conversion { get; init; } = new([]);
}

public static class GraphTypeDiagnostics
{
    public static IReadOnlyList<GraphTypeDiagnostic> Analyze(GraphSnapshot graph,
        IEnumerable<GraphNodeDefinition>? availableDefinitions = null, bool includeChildren = true,
        IReadOnlyDictionary<Guid, GraphNodeDefinition>? resolvedDefinitions = null, NodePlace place = NodePlace.Effect, OuterNames? outer = null)
    {
        var result = new List<GraphTypeDiagnostic>();
        var conversions = new GraphConversionRegistry(availableDefinitions ?? GraphNodeDefinition.All);
        void Visit(GraphSnapshot current, NodePlace here, OuterNames? names)
        {
            var nodes = current.Nodes.ToDictionary(item => item.Id);
            var effective = ReferenceEquals(current, graph) && resolvedDefinitions is not null
                ? resolvedDefinitions : GraphPolymorphism.Resolve(current, names);
            foreach (var connection in current.Connections)
            {
                var source = effective[connection.SourceNodeId].GetOutputPortType(connection.SourcePortId);
                var target = effective[connection.TargetNodeId].GetInputPortType(connection.TargetPortId);
                if (source is not null && target is not null && nodes[connection.TargetNodeId] is var node &&
                    !WireTypes.Fits(source, target, node.Kind, node.IsPolymorphic, connection.TargetPortId, PictureGroups.IsPicture(here)))
                    result.Add(new(connection.TargetNodeId, connection.TargetPortId,
                        connection.SourceNodeId, source, target)
                    { Conversion = conversions.Resolve(source, target) });
            }
            foreach (var node in includeChildren ? nodes.Values : Enumerable.Empty<GraphNodeSnapshot>())
                if (node.ChildGraph is not null) Visit(node.ChildGraph, NodeAvailability.ChildPlace(node, here), OuterNames.Of(current, node.Kind));
        }
        Visit(graph, place, outer);
        return result;
    }

    /// <summary>Key of the diagnostics in the Data of the exception Validate throws.</summary>
    public const string ExceptionDataKey = "LiberaFx.GraphTypeDiagnostics";

    /// <summary>
    /// Text for users, set once by the host that shows compile errors (the editor sets its localized text at
    /// startup). The compiler only reports the diagnostics; without a presenter the text is English
    /// (<see cref="Describe"/>), as the converter CLI prints it.
    /// </summary>
    public static Func<IReadOnlyList<GraphTypeDiagnostic>, string>? Presenter { get; set; }

    /// <summary>Throws InvalidDataException when connections carry types their inputs do not accept.</summary>
    public static void Validate(GraphSnapshot graph) => Refuse(Analyze(graph));

    /// <summary>Throws for these wires, if there are any.</summary>
    public static void Refuse(IReadOnlyList<GraphTypeDiagnostic> diagnostics)
    {
        if (diagnostics.Count == 0) return;
        var exception = new InvalidDataException(Presenter is { } presenter ? presenter(diagnostics) : Describe(diagnostics));
        exception.Data[ExceptionDataKey] = diagnostics;
        throw exception;
    }

    public static string Describe(IReadOnlyList<GraphTypeDiagnostic> diagnostics) =>
        string.Join(Environment.NewLine, diagnostics.Select(item =>
            $"Node {item.NodeId}, input '{item.InputPortId ?? "(default)"}': " +
            $"source {item.SourceNodeId} has type {item.SourceType}; expected {item.ExpectedType}. " +
            "Disconnect the input or connect a compatible source. " + item.Conversion.Describe()));
}
