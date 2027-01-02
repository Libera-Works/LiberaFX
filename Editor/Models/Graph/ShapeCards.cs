using System.Text.Json;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// A shape made directly in the Attribute Graph (#192, docs/design/shape-attribute.md): a Procedural Model whose card
/// carries the name of its Point Set, so it needs no Point Set Output. The package holds the same set as with one.
/// </summary>
public static class ShapeCards
{
    /// <summary>The hidden parameter of a Procedural Model that names its Point Set ("" = it is not one by itself).</summary>
    public const string NameParameter = "pointSetName";
    public const int DefaultSegmentsU = 32, DefaultSegmentsV = 16;

    /// <summary>What a new Procedural Model and a new Shape start as: a solid, because a square cannot be seen from behind.</summary>
    public const string First = "Box";

    /// <summary>The shapes of the add menu; the card's list has all of them.</summary>
    public static readonly string[] Common = ["Sphere", "Box", "Disk", "Cylinder", "Cone", "Torus", "Plane"];

    // Shapes that are bent only one way, or not at all, need fewer rows.
    private static (uint U, uint V) Segments(string shape) => shape switch
    {
        "Box" => (1, 1),
        "RoundedBox" => (1, 4), // the flat part, and half of a rounded edge
        "Disk" or "Cylinder" or "Cone" => (DefaultSegmentsU, 4),
        "Plane" => (8, 8),
        "EvenSphere" or "EvenHemisphere" => (8, DefaultSegmentsV),
        _ => (DefaultSegmentsU, DefaultSegmentsV)
    };

    /// <summary>#479: its points are spread evenly over the ball. U is the number of parts of each edge of an icosahedron; V does nothing.</summary>
    public static bool IsEven(string shape) => shape is "EvenSphere" or "EvenHemisphere";

    public static bool IsModel(GraphNodeSnapshot node) => ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel";

    /// <summary>The Point Set name on the card of a Procedural Model, or "".</summary>
    public static string Name(GraphNodeSnapshot node) => IsModel(node) &&
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == NameParameter)?.Value is { ValueKind: JsonValueKind.String } name
            ? name.GetString()?.Trim() ?? "" : "";

    /// <summary>
    /// <paramref name="recipe"/> as another shape. Segments that are still the old shape's own become the new shape's; segments
    /// that the author chose stay.
    /// </summary>
    public static ProceduralRecipe WithShape(ProceduralRecipe recipe, string shape)
    {
        var (u, v) = Segments(shape);
        if (shape != "Disk") recipe = WithStanding(recipe, false); // only a Circle has the setting
        var next = recipe with { Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, shape) };
        return (recipe.SegmentsU, recipe.SegmentsV) == Segments(ProceduralResourceSchema.ShapeNames[recipe.Shape])
            ? next with { SegmentsU = u, SegmentsV = v } : next;
    }

    /// <summary>The values of a Shape node whose shape becomes <paramref name="shape"/>, with the segments of <see cref="WithShape"/>.</summary>
    public static List<NodeParameterSnapshot> WithShape(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? values, string shape)
    {
        JsonElement Read(string id) => values?.FirstOrDefault(value => value.Id == id)?.Value ?? definition.Parameters.Single(value => value.Id == id).DefaultValue;
        var next = WithShape(new ProceduralRecipe
        {
            Shape = Math.Max(0, Array.IndexOf(ProceduralResourceSchema.ShapeNames, Read("shape").GetString())),
            SegmentsU = (uint)Math.Max(1, Read("segmentsU").GetInt32()), SegmentsV = (uint)Math.Max(1, Read("segmentsV").GetInt32())
        }, shape);
        (string Id, string Type, object Value)[] own = [("shape", "string", shape), ("segmentsU", "int", (int)next.SegmentsU), ("segmentsV", "int", (int)next.SegmentsV)];
        return [.. (values ?? []).Where(value => own.All(item => item.Id != value.Id)),
            .. own.Select(item => new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value)))];
    }

    /// <summary>A Sphere and a Circle have a radius while they are round; everything else has a size on each axis.</summary>
    public static bool IsRound(ProceduralRecipe recipe) => ProceduralResourceSchema.ShapeNames[recipe.Shape] switch
    {
        "Sphere" or "EvenSphere" => recipe.Size[0] == recipe.Size[1] && recipe.Size[1] == recipe.Size[2],
        "Disk" => recipe.Size[0] == recipe.Size[2],
        _ => false
    };

    public static ProceduralRecipe WithRadius(ProceduralRecipe recipe, float radius) => recipe with
    {
        Size = [radius * 2, ProceduralResourceSchema.ShapeNames[recipe.Shape] == "Disk" ? recipe.Size[1] : radius * 2, radius * 2]
    };

    public static bool IsCircle(ProceduralRecipe recipe) => ProceduralResourceSchema.ShapeNames[recipe.Shape] == "Disk";

    /// <summary>The Facing setting of a Circle: it stands and faces forward (Z) when its first modifier is the one that turns it.</summary>
    public static bool IsStanding(ProceduralRecipe recipe) => IsCircle(recipe) && recipe.Modifiers.Length > 0 && EmitShapes.IsFacing(recipe.Modifiers[0]);

    public static ProceduralRecipe WithStanding(ProceduralRecipe recipe, bool standing) => IsStanding(recipe) == standing ? recipe
        : recipe with { Modifiers = standing ? [EmitShapes.FacingModifier(), .. recipe.Modifiers] : recipe.Modifiers[1..] };

    /// <summary>The recipe of a new shape.</summary>
    public static ProceduralRecipe Recipe(string shape)
    {
        var index = Array.IndexOf(ProceduralResourceSchema.ShapeNames, shape);
        if (index < 0) throw new ArgumentException($"Unknown shape '{shape}'. Known: {string.Join(", ", ProceduralResourceSchema.ShapeNames)}.", nameof(shape));
        var (u, v) = Segments(shape);
        return new() { Shape = index, SegmentsU = u, SegmentsV = v };
    }

    /// <summary>A new shape as a node of the Attribute Graph.</summary>
    public static GraphNodeSnapshot Create(string shape, string name, double x = 0, double y = 0)
    {
        var definition = GraphNodeDefinition.Find(new("ProceduralModel")) ?? throw new InvalidDataException("The Procedural Model node is missing.");
        var id = Guid.NewGuid();
        return new(id, definition.Kind, definition.Name, x, y, definition.PortType, definition.PortCategory,
            ChildGraph: ProceduralGeometryGraph.FromRecipe(Recipe(shape), id), Parameters: [NameValue(name)]);
    }

    public static NodeParameterSnapshot NameValue(string name) => new(NameParameter, "string", JsonSerializer.SerializeToElement(name));

    /// <summary><paramref name="name"/>, or with the first free number behind it: a second "Ball" is "Ball 2", a copy of "Ball 2" is "Ball 3".</summary>
    public static string FreeName(string name, IEnumerable<string> taken)
    {
        var used = taken.ToHashSet(StringComparer.Ordinal);
        if (!used.Contains(name)) return name;
        var space = name.LastIndexOf(' ');
        if (space > 0 && int.TryParse(name.AsSpan(space + 1), System.Globalization.NumberStyles.None, null, out _)) name = name[..space];
        for (var number = 2; ; ++number)
            if (!used.Contains($"{name} {number}")) return $"{name} {number}";
    }

    /// <summary>Copied nodes for a graph that has the Point Sets <paramref name="taken"/>: a shape card whose name is there gets a free one.</summary>
    public static GraphSnapshot WithFreeNames(GraphSnapshot copies, IEnumerable<string> taken)
    {
        var names = taken.ToList();
        return copies with
        {
            Nodes = [.. copies.Nodes.Select(node =>
            {
                if (Name(node) is not { Length: > 0 } name) return node;
                var free = FreeName(name, names);
                names.Add(free);
                return free == name ? node : node with { Parameters = [.. node.Parameters!.Where(value => value.Id != NameParameter), NameValue(free)] };
            })]
        };
    }

    /// <summary>The node of the Point Set Output that <see cref="Expand"/> gives a card.</summary>
    public static Guid OutputId(Guid card)
    {
        var bytes = card.ToByteArray();
        bytes[0] ^= 0x5a;
        bytes[15] ^= 0xc3;
        return new(bytes);
    }

    /// <summary>A document with its Attribute Graph as <see cref="Expand"/> gives it.</summary>
    public static GraphSnapshot ExpandRoot(GraphSnapshot root) => GraphLayers.Find(root, GraphLayer.Attribute) is not { ChildGraph: { } graph } layer ? root
        : root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = Expand(graph) } : node)] };

    /// <summary>
    /// The Attribute Graph with a Point Set Output, with the card's name and tags, behind every shape card: what the
    /// compiler and all lists of Point Sets read. A graph without shape cards, or one expanded already, comes back as it is.
    /// </summary>
    public static GraphSnapshot Expand(GraphSnapshot graph)
    {
        var cards = graph.Nodes.Where(node => Name(node).Length > 0 && graph.Nodes.All(other => other.Id != OutputId(node.Id))).ToArray();
        if (cards.Length == 0) return graph;
        var definition = GraphNodeDefinition.Find(new(PointSetTable.OutputKind)) ?? throw new InvalidDataException("The Point Set Output node is missing.");
        return graph with
        {
            Nodes = [.. graph.Nodes, .. cards.Select(card => new GraphNodeSnapshot(OutputId(card.Id), definition.Kind, definition.Name, card.X, card.Y,
                definition.PortType, definition.PortCategory,
                Parameters: GraphLayers.WithTags([new("name", "string", JsonSerializer.SerializeToElement(Name(card)))], GraphLayers.ReadTags(card))))],
            Connections = [.. graph.Connections, .. cards.Select(card => new GraphConnectionSnapshot(card.Id, OutputId(card.Id), "model", "value"))]
        };
    }
}
