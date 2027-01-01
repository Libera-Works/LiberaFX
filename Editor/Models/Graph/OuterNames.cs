namespace LiberaFx.Models.Graph;

/// <summary>The names (Named Reroutes) of the graph around a Field graph, which its cards may use for their numbers (docs/design/field-inputs.md),
/// with the types of their values. Every other graph has only names of its own.</summary>
public sealed class OuterNames
{
    private readonly Dictionary<string, (GraphPortCategory Category, string Type)> _types = new(StringComparer.Ordinal);

    public IEnumerable<string> Names => _types.Keys;

    public (GraphPortCategory Category, string Type)? Find(string name) => _types.TryGetValue(name, out var type) ? type : null;

    /// <summary>Null for a graph that is no Field graph.</summary>
    public static OuterNames? Of(GraphSnapshot around, GraphNodeKind? owner)
    {
        if (owner != GraphLayers.FieldKind && owner != GraphLayers.LocalFieldKind) return null;
        var names = new OuterNames();
        var declared = around.Nodes.Where(node => node.Kind.Value == "NamedRerouteDeclaration").ToArray();
        if (declared.Length == 0) return names;
        IReadOnlyDictionary<Guid, GraphNodeDefinition> types;
        try { types = GraphPolymorphism.Resolve(around); }
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or KeyNotFoundException) { return names; }
        foreach (var node in declared)
            if (node.Parameters?.FirstOrDefault(parameter => parameter.Id == "name")?.Value is { ValueKind: System.Text.Json.JsonValueKind.String } value &&
                value.GetString()!.Trim() is { Length: > 0 } name)
                names._types.TryAdd(name, (types[node.Id].PortCategory, types[node.Id].PortType));
        return names;
    }
}
