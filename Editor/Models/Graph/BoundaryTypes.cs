namespace LiberaFx.Models.Graph;

/// <summary>#361: the inputs or outputs of a kind of graph, which an author sees as one card with a type.</summary>
/// <param name="DisplayNameKey">The name of the one entry in the lists; a card on the canvas has the name of its own type.</param>
/// <param name="Base">The kind a new card has: a number.</param>
/// <param name="Variants">The kind of each port type, in the order in which the types are shown; the enumerations are last, by name.</param>
public sealed record BoundaryFamily(string DisplayNameKey, string Name, GraphNodeKind Base, IReadOnlyList<GraphNodeDefinition> Variants)
{
    public GraphNodeDefinition? Of(string? portType) => Variants.FirstOrDefault(definition => definition.PortType == portType);

    /// <summary>The types a card in <paramref name="place"/> can have.</summary>
    public IEnumerable<GraphNodeDefinition> UsableIn(NodePlace place) => Variants.Where(definition => NodeAvailability.IsUsable(definition, place));
}

/// <summary>
/// #361: Group Input, Group Output, Spawn Input, the output of a Spawnable Group, Particle Input and Particle Output are one card each. A file
/// has one kind for each type, as before; the lists offer the first one, and <see cref="BoundaryRetype"/> makes a card one of the others.
/// </summary>
public static class BoundaryTypes
{
    // Name of the kinds without the type, label of the one entry, its English name.
    private static readonly (string Prefix, string Key, string Name)[] Names =
    [
        ("GroupInput", "Editor.Node.GroupInput", "Group Input"), ("GroupOutput", "Editor.Node.GroupOutput", "Group Output"),
        ("SpawnInput", "Editor.Node.SpawnInput", "Spawn Input"), ("SpawnOutput", "Editor.Node.SpawnOutput", "Group Output (Spawnable)"),
        ("CpuParticleInput", "Editor.Node.CpuParticleInput", "Particle Input"), ("CpuParticleOutput", "Editor.Node.CpuParticleOutput", "Particle Output")
    ];

    private static readonly string[] Suffixes = ["Float", "Int32", "Bool", "Vector2", "Vector3", "Vector4", "Color", "Matrix", "Signal"];

    private static readonly Lazy<IReadOnlyDictionary<GraphNodeKind, BoundaryFamily>> Families = new(Load);

    public static IEnumerable<BoundaryFamily> All => Families.Value.Values.Distinct();
    public static bool TryFamily(GraphNodeKind kind, out BoundaryFamily family) => Families.Value.TryGetValue(kind, out family!);

    /// <summary>A type of a card that the lists offer once, under its first type.</summary>
    public static bool IsVariant(GraphNodeKind kind) => TryFamily(kind, out var family) && family.Base != kind;

    private static Dictionary<GraphNodeKind, BoundaryFamily> Load()
    {
        var named = GraphNodeDefinition.Core.Where(definition => definition.TypeName is { Length: > 0 }).ToLookup(definition => definition.TypeName, StringComparer.Ordinal);
        var result = new Dictionary<GraphNodeKind, BoundaryFamily>();
        foreach (var (prefix, key, name) in Names)
        {
            var variants = Suffixes.SelectMany(suffix => named[prefix + suffix]).ToList();
            if (prefix is "GroupInput" or "GroupOutput")
                variants.AddRange(GraphEnumDefinition.All.Values.OrderBy(item => item.Name, StringComparer.OrdinalIgnoreCase).ThenBy(item => item.TypeId)
                    .Select(item => new GraphNodeKind(prefix == "GroupInput" ? GraphEnumBranchSchema.GroupInputKind(item.TypeId) : GraphEnumBranchSchema.GroupOutputKind(item.TypeId)))
                    .Select(kind => GraphEnumBranchSchema.NodeDefinitions.Single(definition => definition.Kind == kind)));
            var family = new BoundaryFamily(key, name, variants[0].Kind, variants);
            foreach (var variant in variants) result.Add(variant.Kind, family);
        }
        return result;
    }
}
