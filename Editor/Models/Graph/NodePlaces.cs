using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// The kinds of graph a node can sit in (#121, docs/design/node-availability.md). A place is decided by the
/// owners on the way from the document root: Graph Groups keep their parent's place, every other owner with a
/// child graph starts its own (NodeAvailability.ChildPlace).
/// </summary>
public enum NodePlace
{
    /// <summary>The Effect Graph: the document root and the Graph Groups in it.</summary>
    Effect,
    /// <summary>Inside a Spawnable Group.</summary>
    Spawnable,
    /// <summary>A CPU or GPU Particle's Emission graph.</summary>
    Emission,
    /// <summary>A CPU or GPU Particle's or a Direct Draw's own level: stages, renderers, material inputs.</summary>
    Particle,
    /// <summary>A CPU Particle's Spawn stage.</summary>
    CpuSpawn,
    /// <summary>A CPU Particle's Update stage.</summary>
    CpuUpdate,
    /// <summary>The Spawn stage of a Particle card that runs on the GPU (#562), and a Graph Group in a GPU Particle's Spawn kernel.</summary>
    GpuSpawn,
    /// <summary>The Update stage of a Particle card that runs on the GPU, and a Graph Group in a GPU Particle's Update kernel.</summary>
    GpuUpdate,
    /// <summary>The Render Graph of a CPU renderer (CPU Particle, Direct Draw; also the Ribbon renderers).</summary>
    CpuRender,
    /// <summary>The Render Graph of a GPU renderer, compiled to a GPU register program.</summary>
    GpuRender,
    /// <summary>A Custom Topology's rule graph.</summary>
    CustomTopology,
    /// <summary>A Point Attributes card's value graph.</summary>
    PointAttributes,
    /// <summary>The World Field graph.</summary>
    Field,
    /// <summary>The World Topology graph and a particle's Topology Graph.</summary>
    Topology,
    /// <summary>The Attribute Graph (Point Sets).</summary>
    Attribute,
    /// <summary>A scope's Local Field graph (#120): Field kinds read only inside the effect, without tags.</summary>
    LocalField,
    /// <summary>The graph of a Constraint card of a particle's Connect (#193): Constraint Shapes above the Constraint Solver.</summary>
    Constraint,
    /// <summary>A Procedural Texture's graph of image nodes (#114).</summary>
    ProceduralTexture,
    /// <summary>A Procedural Material's graph of image nodes: also those that read particles, sprites and the scene.</summary>
    ProceduralMaterial,
    /// <summary>A Procedural Model's graph of geometry nodes (#192).</summary>
    ProceduralModel,
    /// <summary>The preview's Motion graph (#187): where each copy of the effect stands in the preview. Never exported.</summary>
    PreviewMotion,
    /// <summary>The own level of a Particle card that runs on the GPU (#562): a Particle's, without the renderers that cannot draw it. No name in a node's JSON.</summary>
    GpuCard
}

/// <summary>How a node can be used in one place.</summary>
public enum PlaceUse : byte
{
    Unusable,
    Usable,
    /// <summary>Usable: the compiler replaces the node with another form that works there.</summary>
    Lowered
}

/// <summary>
/// Where a node definition is usable, read from the node JSON <c>places</c> object: place name (or the group
/// <c>default</c> / <c>all</c>) to <c>usable</c>, <c>lowered</c> or <c>unusable</c>. Groups apply first, then
/// the two stages of a particle (<c>cpuStage</c>, <c>gpuStage</c>), then single places. A GPU kernel takes what a GPU Render Graph takes
/// unless the object says otherwise: both use the same translations (#360). A definition without <c>places</c> is usable in the default places.
/// </summary>
public sealed class NodePlaces
{
    public const string DefaultGroup = "default";
    public const string AllGroup = "all";
    /// <summary>The places that a node's JSON, an author and the documentation name.</summary>
    public static IReadOnlyList<NodePlace> Named { get; } = Enum.GetValues<NodePlace>().Where(place => place != NodePlace.GpuCard).ToArray();
    private static IReadOnlyList<NodePlace> Every => Named;
    /// <summary>Two places under one name in the JSON, for the nodes that do not mind which of them it is (#360).</summary>
    private static readonly (string Key, NodePlace Spawn, NodePlace Update)[] Stages =
        [("cpuStage", NodePlace.CpuSpawn, NodePlace.CpuUpdate), ("gpuStage", NodePlace.GpuSpawn, NodePlace.GpuUpdate)];

    /// <summary>The places of an ordinary node: every graph the CPU node evaluators run, and the Field graphs, whose cards take its value as a number.</summary>
    public static readonly IReadOnlyList<NodePlace> DefaultPlaces = Array.AsReadOnly(new[]
    {
        NodePlace.Effect, NodePlace.Spawnable, NodePlace.Emission, NodePlace.CpuSpawn, NodePlace.CpuUpdate,
        NodePlace.CpuRender, NodePlace.CustomTopology, NodePlace.PointAttributes, NodePlace.PreviewMotion, NodePlace.Field, NodePlace.LocalField
    });

    public static bool IsGpuStage(NodePlace place) => place is NodePlace.GpuSpawn or NodePlace.GpuUpdate;
    public static bool IsCpuStage(NodePlace place) => place is NodePlace.CpuSpawn or NodePlace.CpuUpdate;

    /// <summary>Per-element graphs: one pure function per particle, point or view. They carry no Signals.</summary>
    public static bool IsPure(NodePlace place) =>
        place is NodePlace.CpuRender or NodePlace.GpuRender or NodePlace.CustomTopology or NodePlace.PointAttributes or
            NodePlace.ProceduralTexture or NodePlace.ProceduralMaterial or NodePlace.ProceduralModel or NodePlace.PreviewMotion;

    /// <summary>The World Field graph and the Local Field graphs: Fields, and the values that are their numbers.</summary>
    public static bool IsFieldGraph(NodePlace place) => place is NodePlace.Field or NodePlace.LocalField;

    public static bool IsEffectLayer(NodePlace place) => place is not (NodePlace.Field or NodePlace.Topology or NodePlace.Attribute or NodePlace.LocalField or NodePlace.Constraint);

    public static NodePlaces Default { get; } = new(Every.ToDictionary(place => place,
        place => DefaultPlaces.Contains(place) ? PlaceUse.Usable : PlaceUse.Unusable));
    /// <summary>The default places and the graphs that the GPU computes (#360: the Enum nodes, which have no JSON; #411: the nodes made from a node pack).</summary>
    public static NodePlaces DefaultAndGpu { get; } = new(Every.ToDictionary(place => place,
        place => DefaultPlaces.Contains(place) || place == NodePlace.GpuRender || IsGpuStage(place) ? PlaceUse.Usable : PlaceUse.Unusable));
    public static NodePlaces All { get; } = new(Every.ToDictionary(place => place, _ => PlaceUse.Usable));
    /// <summary>Every node canvas of the Effect layer, not the World Field, Topology, Attribute or Constraint flows (Reroutes, group boundaries).</summary>
    public static NodePlaces EffectLayer { get; } = new(Every.ToDictionary(place => place,
        place => IsEffectLayer(place) ? PlaceUse.Usable : PlaceUse.Unusable));

    /// <summary>Usable in the graphs of pictures and nowhere else.</summary>
    public bool IsPictureOnly { get; }

    private readonly PlaceUse[] _uses = new PlaceUse[Enum.GetValues<NodePlace>().Length];

    private NodePlaces(IReadOnlyDictionary<NodePlace, PlaceUse> uses)
    {
        foreach (var (place, use) in uses) _uses[(int)place] = use;
        _uses[(int)NodePlace.GpuCard] = _uses[(int)NodePlace.Particle];
        IsPictureOnly = Every.Where(IsUsable).All(PictureGroups.IsPicture);
        Layers = Array.AsReadOnly(new[]
        {
            Every.Any(place => IsEffectLayer(place) && IsUsable(place)) ? "effect" : null,
            IsUsable(NodePlace.Field) ? "field" : null,
            IsUsable(NodePlace.Topology) ? "topology" : null,
            IsUsable(NodePlace.Attribute) ? "attribute" : null,
            IsUsable(NodePlace.LocalField) ? "localField" : null,
            IsUsable(NodePlace.Constraint) ? "constraint" : null
        }.OfType<string>().ToArray());
    }

    public PlaceUse Use(NodePlace place) => _uses[(int)place];
    public bool IsUsable(NodePlace place) => Use(place) != PlaceUse.Unusable;
    public IEnumerable<NodePlace> Usable => Every.Where(IsUsable);

    /// <summary>The graph layers (effect, field, topology, attribute, localField, constraint) some place of this node belongs to.</summary>
    public IReadOnlyList<string> Layers { get; }

    public static string Id(NodePlace place) => place switch
    {
        NodePlace.CpuSpawn => "cpuSpawn",
        NodePlace.CpuUpdate => "cpuUpdate",
        NodePlace.GpuSpawn => "gpuSpawn",
        NodePlace.GpuUpdate => "gpuUpdate",
        NodePlace.CpuRender => "cpuRender",
        NodePlace.GpuRender => "gpuRender",
        NodePlace.CustomTopology => "customTopology",
        NodePlace.PointAttributes => "pointAttributes",
        NodePlace.LocalField => "localField",
        _ => char.ToLowerInvariant(place.ToString()[0]) + place.ToString()[1..]
    };

    public static bool TryParsePlace(string? id, out NodePlace place)
    {
        place = Every.FirstOrDefault(item => Id(item) == id);
        return id is not null && Id(place) == id;
    }

    public static string Id(PlaceUse use) => use switch
    {
        PlaceUse.Usable => "usable",
        PlaceUse.Lowered => "lowered",
        _ => "unusable"
    };

    /// <summary>Where a renderer definition (rendererTarget) without places is usable: a particle's own level.</summary>
    public static NodePlaces Renderer { get; } = new(Every.ToDictionary(place => place,
        place => place == NodePlace.Particle ? PlaceUse.Usable : PlaceUse.Unusable));

    /// <summary>
    /// Reads a definition's <c>places</c> object. Undefined (absent) means <see cref="Default"/>, or
    /// <see cref="Renderer"/> for a renderer definition.
    /// </summary>
    public static NodePlaces Parse(JsonElement places, bool renderer = false)
    {
        if (places.ValueKind == JsonValueKind.Undefined || places.ValueKind == JsonValueKind.Null) return renderer ? Renderer : Default;
        if (places.ValueKind != JsonValueKind.Object)
            throw new InvalidDataException("Node places must be an object of place names to usable, lowered or unusable.");
        var entries = new List<(string Key, PlaceUse Use)>();
        foreach (var property in places.EnumerateObject())
        {
            var use = property.Value.ValueKind == JsonValueKind.String ? property.Value.GetString() switch
            {
                "usable" => PlaceUse.Usable,
                "lowered" => PlaceUse.Lowered,
                "unusable" => (PlaceUse?)PlaceUse.Unusable,
                _ => null
            } : null;
            if (use is null)
                throw new InvalidDataException($"Node place '{property.Name}' must be usable, lowered or unusable.");
            if (property.Name is not (DefaultGroup or AllGroup) && !Stages.Any(stage => stage.Key == property.Name) && !TryParsePlace(property.Name, out _))
                throw new InvalidDataException(
                    $"Unknown node place '{property.Name}'. Places: {DefaultGroup}, {AllGroup}, {string.Join(", ", Stages.Select(stage => stage.Key).Concat(Every.Select(Id)))}.");
            if (entries.Any(entry => entry.Key == property.Name))
                throw new InvalidDataException($"Node place '{property.Name}' is listed twice.");
            entries.Add((property.Name, use.Value));
        }
        var uses = Every.ToDictionary(place => place, _ => PlaceUse.Unusable);
        foreach (var (key, use) in entries.Where(entry => entry.Key == AllGroup))
            foreach (var place in Every) uses[place] = use;
        foreach (var (key, use) in entries.Where(entry => entry.Key == DefaultGroup))
            foreach (var place in DefaultPlaces) uses[place] = use;
        foreach (var (key, spawn, update) in Stages)
            foreach (var entry in entries.Where(entry => entry.Key == key)) uses[spawn] = uses[update] = entry.Use;
        var kernels = entries.Any(entry => entry.Key is AllGroup or "gpuStage" or "gpuSpawn" or "gpuUpdate");
        foreach (var (key, use) in entries)
            if (TryParsePlace(key, out var place)) uses[place] = use;
        if (!kernels) uses[NodePlace.GpuSpawn] = uses[NodePlace.GpuUpdate] = uses[NodePlace.GpuRender];
        if (uses.Values.All(use => use == PlaceUse.Unusable))
            throw new InvalidDataException("Node places must make the node usable somewhere.");
        return new NodePlaces(uses);
    }

    /// <summary>The compact JSON form: a group when it fits, then the places that differ from it.</summary>
    public IReadOnlyDictionary<string, string> ToJson()
    {
        var result = new Dictionary<string, string>(StringComparer.Ordinal);
        if (Every.All(place => Use(place) == PlaceUse.Usable)) return new Dictionary<string, string> { [AllGroup] = "usable" };
        var useDefault = DefaultPlaces.Count(place => Use(place) == PlaceUse.Usable) * 2 > DefaultPlaces.Count;
        if (useDefault) result[DefaultGroup] = "usable";
        PlaceUse Baseline(NodePlace place) => IsGpuStage(place) ? Use(NodePlace.GpuRender) : useDefault && DefaultPlaces.Contains(place) ? PlaceUse.Usable : PlaceUse.Unusable;
        foreach (var place in Every)
        {
            if (Use(place) == Baseline(place)) continue;
            var stage = Stages.FirstOrDefault(stage => place == stage.Spawn || place == stage.Update);
            result[stage.Key is { } both && Use(stage.Spawn) == Use(stage.Update) ? both : Id(place)] = Id(Use(place));
        }
        return result;
    }

    public override bool Equals(object? obj) => obj is NodePlaces other && _uses.SequenceEqual(other._uses);
    public override int GetHashCode() => _uses.Aggregate(17, (hash, use) => hash * 31 + (int)use);
    public override string ToString() => string.Join(", ", ToJson().Select(pair => $"{pair.Key}: {pair.Value}"));
}
