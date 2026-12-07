using System.Text.Json;

namespace LiberaFx.Models.Graph;

public enum GraphLayer { Effect, Field, Topology }

// One .lfxproj holds three graphs (world-layers.md §1.5): the Effect Graph is the
// document root; the Field and Topology graphs are the child graphs of two hidden
// root container nodes. Keeping them as ordinary child graphs means every path
// walker, undo, save, copy and MCP edit already handles them. The Effect canvas
// never shows the containers, and compilation strips them.
public static class GraphLayers
{
    public const string FieldLayerKind = "FieldLayer";
    public const string TopologyLayerKind = "TopologyLayer";
    public static readonly Guid FieldLayerTypeId = Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c01");
    public static readonly Guid TopologyLayerTypeId = Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c02");
    public static readonly GraphNodeKind FieldKind = new(FieldLayerKind);
    public static readonly GraphNodeKind TopologyKind = new(TopologyLayerKind);
    public static readonly IReadOnlyList<string> EffectOnly = Array.AsReadOnly(["effect"]);
    public static readonly IReadOnlyList<string> All = Array.AsReadOnly(["effect", "field", "topology"]);

    // Effect-level tags live on the Field layer container: they describe how the
    // effect meets the world. Node tags use the same parameter on any node.
    public const string TagsParameterId = "liberafxTags";
    public const string TagsParameterType = "liberaTags";
    public const int MaxTags = 64;

    public const int ProjectFormatVersion = 30;

    public static bool IsLayer(GraphNodeKind kind) => kind == FieldKind || kind == TopologyKind;

    // Node tags anywhere also need the layered format (older editors reject the parameter type).
    public static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node => IsLayer(node.Kind) ||
        node.Parameters?.Any(parameter => parameter.Type == TagsParameterType) == true ||
        node.ChildGraph is { } child && Contains(child));

    public static GraphNodeKind KindOf(GraphLayer layer) => layer switch
    {
        GraphLayer.Field => FieldKind,
        GraphLayer.Topology => TopologyKind,
        _ => throw new ArgumentOutOfRangeException(nameof(layer))
    };

    public static string Name(GraphLayer layer) => layer switch
    {
        GraphLayer.Field => "field",
        GraphLayer.Topology => "topology",
        _ => "effect"
    };

    public static IReadOnlyList<string> ParseDefinitionLayers(IReadOnlyList<string>? layers)
    {
        if (layers is null) return EffectOnly;
        if (layers.Count == 0 || layers.Any(layer => layer is not ("effect" or "field" or "topology")) ||
            layers.Distinct(StringComparer.Ordinal).Count() != layers.Count)
            throw new InvalidDataException("Node layers must be a non-empty set of effect, field and topology.");
        return Array.AsReadOnly(layers.ToArray());
    }

    public static bool Allows(GraphNodeDefinition definition, GraphLayer layer) =>
        definition.Layers.Contains(Name(layer), StringComparer.Ordinal);

    // Which layer a graph path (from the document root) is in.
    public static GraphLayer LayerOf(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        if (path.Count == 0) return GraphLayer.Effect;
        var first = root.Nodes.FirstOrDefault(node => node.Id == path[0]);
        return first?.Kind == FieldKind ? GraphLayer.Field : first?.Kind == TopologyKind ? GraphLayer.Topology : GraphLayer.Effect;
    }

    public static GraphNodeSnapshot? Find(GraphSnapshot root, GraphLayer layer) =>
        layer == GraphLayer.Effect ? null : root.Nodes.FirstOrDefault(node => node.Kind == KindOf(layer));

    // Adds the layer container if the document does not have it yet.
    public static GraphSnapshot Ensure(GraphSnapshot root, GraphLayer layer, out GraphNodeSnapshot container)
    {
        if (Find(root, layer) is { } existing)
        {
            container = existing;
            return root;
        }
        var definition = GraphNodeDefinition.Find(KindOf(layer))!;
        container = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType,
            definition.PortCategory, ChildGraph: new GraphSnapshot([], []));
        return root with { Nodes = [.. root.Nodes, container] };
    }

    public static IEnumerable<GraphNodeSnapshot> Containers(GraphSnapshot root) => root.Nodes.Where(node => IsLayer(node.Kind));

    // The Effect Graph as the runtime sees it today: the layer containers removed.
    public static GraphSnapshot StripLayers(GraphSnapshot root) =>
        root.Nodes.Any(node => IsLayer(node.Kind)) ? root with { Nodes = root.Nodes.Where(node => !IsLayer(node.Kind)).ToArray() } : root;

    // Re-attaches the containers of previousRoot to an Effect root rebuilt from the canvas.
    public static GraphSnapshot KeepLayers(GraphSnapshot effectRoot, GraphSnapshot previousRoot)
    {
        var missing = Containers(previousRoot).Where(layer => effectRoot.Nodes.All(node => node.Id != layer.Id)).ToArray();
        return missing.Length == 0 ? effectRoot : effectRoot with { Nodes = [.. effectRoot.Nodes, .. missing] };
    }

    public static IReadOnlyList<string> ReadTags(GraphNodeSnapshot? node) =>
        node?.Parameters?.FirstOrDefault(parameter => parameter.Id == TagsParameterId) is { } parameter &&
        parameter.Value.ValueKind == JsonValueKind.Array
            ? parameter.Value.EnumerateArray().Select(item => item.GetString() ?? string.Empty).ToArray()
            : [];

    public static IReadOnlyList<NodeParameterSnapshot>? WithTags(IReadOnlyList<NodeParameterSnapshot>? parameters, IEnumerable<string> tags)
    {
        var sorted = tags.Distinct(StringComparer.Ordinal).OrderBy(tag => tag, StringComparer.Ordinal).ToArray();
        foreach (var tag in sorted)
            if (LiberaTag.Error(tag) is { } error) throw new ArgumentException(error, nameof(tags));
        if (sorted.Length > MaxTags) throw new ArgumentException($"A node has at most {MaxTags} tags.", nameof(tags));
        var rest = (parameters ?? []).Where(parameter => parameter.Id != TagsParameterId).ToList();
        if (sorted.Length > 0) rest.Add(new NodeParameterSnapshot(TagsParameterId, TagsParameterType, JsonSerializer.SerializeToElement(sorted)));
        return rest.Count == 0 ? null : rest;
    }

    public static bool IsValidTagsValue(JsonElement value) =>
        value.ValueKind == JsonValueKind.Array && value.GetArrayLength() <= MaxTags &&
        value.EnumerateArray().All(item => item.ValueKind == JsonValueKind.String && LiberaTag.IsValid(item.GetString()));

    // Validates the layer structure of a document root: at most one container per
    // layer, only at the root, and every node inside allowed in that layer.
    public static void Validate(GraphSnapshot root)
    {
        foreach (var layer in new[] { GraphLayer.Field, GraphLayer.Topology })
            if (root.Nodes.Count(node => node.Kind == KindOf(layer)) > 1)
                throw new InvalidDataException($"A document has at most one {Name(layer)} graph.");
        foreach (var node in root.Nodes)
        {
            var layer = node.Kind == FieldKind ? GraphLayer.Field : node.Kind == TopologyKind ? GraphLayer.Topology : GraphLayer.Effect;
            if (layer != GraphLayer.Effect)
            {
                if (node.ChildGraph is null) throw new InvalidDataException($"The {Name(layer)} graph container has no graph.");
                CheckScope(node.ChildGraph, layer);
            }
            else CheckNode(node, GraphLayer.Effect);
        }
        foreach (var node in root.Nodes) if (node.ChildGraph is { } child && !IsLayer(node.Kind)) CheckScope(child, GraphLayer.Effect);

        static void CheckScope(GraphSnapshot scope, GraphLayer layer)
        {
            foreach (var node in scope.Nodes)
            {
                CheckNode(node, layer);
                if (node.ChildGraph is { } child) CheckScope(child, layer);
            }
        }

        static void CheckNode(GraphNodeSnapshot node, GraphLayer layer)
        {
            if (IsLayer(node.Kind) && layer != GraphLayer.Effect)
                throw new InvalidDataException("Field and Topology graphs belong directly in the document root.");
            if (IsLayer(node.Kind)) return;
            if (GraphNodeDefinition.Find(node.Kind) is { } definition && !Allows(definition, layer))
                throw new InvalidDataException($"'{definition.Name}' cannot be placed in the {Name(layer)} graph.");
        }
    }

    // Placement message for the editor, or null when the node is allowed.
    public static string? PlacementError(GraphNodeKind kind, GraphLayer layer)
    {
        if (IsLayer(kind)) return "Field and Topology graphs are created with the document and cannot be added.";
        if (GraphNodeDefinition.Find(kind) is not { } definition || Allows(definition, layer)) return null;
        return layer switch
        {
            GraphLayer.Field => $"'{definition.Name}' belongs in the Effect Graph. The World Field graph holds fields and their sources.",
            GraphLayer.Topology => $"'{definition.Name}' belongs in the Effect Graph. The World Topology graph holds point sources and connection rules.",
            _ => $"'{definition.Name}' belongs in the {(definition.Layers.Contains("field") ? "World Field" : "World Topology")} graph."
        };
    }
}
