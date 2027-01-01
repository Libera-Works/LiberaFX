using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// The graph that every procedural producer keeps (docs/design/procedural-nodes.md): image nodes of a Texture or Material
/// (<see cref="ProceduralPixelGraph"/>), geometry nodes of a Model (<see cref="ProceduralGeometryGraph"/>).
/// </summary>
public static class ProceduralGraph
{
    public const string StateParameter = "proceduralState";
    /// <summary>The values of a node that are pins of its producer: their parameter ids, with commas.</summary>
    public const string ExposedParameter = "exposed";

    public static bool IsOwner(GraphNodeKind kind) => ProceduralResourceSchema.IsMetadata(kind);
    public static bool IsModel(GraphNodeKind kind) => ProceduralResourceSchema.Name(kind) == "ProceduralModel";
    public static bool IsResult(GraphNodeKind kind) => ProceduralPixelGraph.IsResult(kind) || ProceduralGeometryGraph.IsResult(kind);

    public static GraphSnapshot CreateDefault(GraphNodeKind kind, Guid owner) => IsModel(kind)
        ? ProceduralGeometryGraph.FromRecipe(ProceduralResourceSchema.Default("ProceduralModel"), owner, ownStages: false)
        : ProceduralPixelGraph.CreateDefault(kind, owner);

    /// <summary>
    /// The graph of a producer that somebody adds: a model starts as <see cref="ShapeCards.First"/>, written out.
    /// <see cref="CreateDefault"/> is what a file without a graph means, and stays the square that such files were saved with.
    /// </summary>
    public static GraphSnapshot CreateNew(GraphNodeKind kind, Guid owner) => IsModel(kind)
        ? ProceduralGeometryGraph.FromRecipe(ShapeCards.Recipe(ShapeCards.First), owner, ownStages: false)
        : CreateDefault(kind, owner);

    /// <summary>
    /// The node with <paramref name="recipe"/> as its graph and parameters. Stages keep their ids; those of a texture or
    /// material also their positions. A model's stack edits the graph itself (<see cref="GeometryGraphEdits"/>).
    /// </summary>
    public static GraphNodeSnapshot WithRecipe(GraphNodeSnapshot node, ProceduralRecipe recipe, bool ownStages = true) => IsModel(node.Kind)
        ? node with { ChildGraph = ProceduralGeometryGraph.FromRecipe(recipe, node.Id, ownStages) }
        : ProceduralPixelGraph.WithRecipe(node, recipe, ownStages);

    /// <summary>
    /// Gives every producer that was saved without a graph (never edited) the default graph. A saved recipe is an older
    /// preview's form: it is converted once by a script, never read here.
    /// </summary>
    public static GraphSnapshot Complete(GraphSnapshot graph)
    {
        GraphNodeSnapshot[]? nodes = null;
        for (var i = 0; i < graph.Nodes.Count; i++)
        {
            if (graph.Nodes[i] is not { } node) continue;
            var completed = node;
            RejectRendererBlend(node);
            if (IsOwner(node.Kind))
            {
                RejectRecipe(node.Name, node.Parameters);
                if (node.ChildGraph is null) completed = node with { ChildGraph = CreateDefault(node.Kind, node.Id) };
            }
            else if (node.ChildGraph is { } child && Complete(child) is var inner && !ReferenceEquals(inner, child))
                completed = node with { ChildGraph = inner };
            if (ReferenceEquals(completed, node)) continue;
            nodes ??= graph.Nodes.ToArray();
            nodes[i] = completed;
        }
        return nodes is null ? graph : graph with { Nodes = nodes };
    }

    /// <summary>#342: only a material decides how it blends. An older preview kept a choice on the renderer cards.</summary>
    private static void RejectRendererBlend(GraphNodeSnapshot node)
    {
        var old = CpuParticleSchema.Name(node.Kind) switch
        {
            "GpuParticleRibbonRenderer" => node.Parameters?.Any(parameter => parameter?.Id == "additive") == true,
            "GpuParticle" => node.Parameters?.Any(parameter => parameter?.Type == "gpuState" &&
                parameter.Value.GetRawText().Contains("builtin:default-sprite-additive", StringComparison.Ordinal)) == true,
            "CpuParticleSpriteDraw" => node.Parameters?.Any(parameter => parameter?.Id == "blendMode") == true,
            _ => false
        };
        if (old)
            throw new InvalidDataException($"'{node.Name}' was saved by an older preview, which kept Alpha or Additive on the renderer. " +
                "It cannot be read any more: put a new renderer in its place, and choose the blending in its material.");
    }

    internal static void RejectRecipe(string name, IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (parameters?.Any(parameter => parameter is not null && (parameter.Id == StateParameter ||
                parameter.Id?.StartsWith("stage_", StringComparison.Ordinal) == true)) == true)
            throw new InvalidDataException($"'{name}' was saved by an older preview, which kept its stages as a list. " +
                "It cannot be read any more: make it again as a new node.");
    }

    /// <summary>The producer with <paramref name="shown"/> as its result, and only the nodes that make it: its picture.</summary>
    public static GraphNodeSnapshot Showing(GraphNodeSnapshot owner, Guid shown)
    {
        var graph = IsModel(owner.Kind) ? owner.ChildGraph! : PictureGroups.Flatten(owner.ChildGraph!);
        var needed = new HashSet<Guid>();
        var open = new Stack<Guid>([shown]);
        while (open.TryPop(out var id))
            if (needed.Add(id))
                foreach (var edge in graph.Connections.Where(edge => edge.TargetNodeId == id)) open.Push(edge.SourceNodeId);
        var result = graph.Nodes.First(node => IsResult(node.Kind));
        // A node of the picture looks at the normal that the material's slot bends (#490); one that feeds the slot sees the surface's own.
        var bent = !IsModel(owner.Kind) && NormalSlot.Feeds(graph, shown) ? null : graph.Connections.FirstOrDefault(edge => edge.TargetNodeId == result.Id && edge.TargetPortId == ProceduralPixelGraph.NormalPort);
        if (bent is not null)
        {
            open.Push(bent.SourceNodeId);
            while (open.TryPop(out var id))
                if (needed.Add(id))
                    foreach (var edge in graph.Connections.Where(edge => edge.TargetNodeId == id)) open.Push(edge.SourceNodeId);
        }
        // A node that reads the last picture shows what it makes of the finished one, so the steps come along (#542).
        var steps = IsModel(owner.Kind) || !graph.Nodes.Any(node => needed.Contains(node.Id) && ProceduralPixelGraph.Operator(node.Kind) == ProceduralResourceSchema.LastPictureKind) ? []
            : graph.Connections.Where(edge => edge.TargetNodeId == result.Id && edge.TargetPortId is ProceduralPixelGraph.StartPort or ProceduralPixelGraph.NextPort).ToArray();
        foreach (var step in steps) open.Push(step.SourceNodeId);
        while (open.TryPop(out var id))
            if (needed.Add(id))
                foreach (var edge in graph.Connections.Where(edge => edge.TargetNodeId == id)) open.Push(edge.SourceNodeId);
        result = result with { Parameters = bent is null && steps.Length == 0 ? null : [.. (result.Parameters ?? []).Where(value =>
            bent is not null && value.Id == ProceduralPixelGraph.NormalIsParameter || steps.Length > 0 && ProceduralPixelGraph.IsRepeatParameter(value.Id))] };
        return owner with { ChildGraph = graph with
        {
            Nodes = [.. graph.Nodes.Where(node => needed.Contains(node.Id) && !IsResult(node.Kind)), result],
            Connections = [.. graph.Connections.Where(edge => needed.Contains(edge.TargetNodeId) && edge.TargetNodeId != result.Id),
                new(shown, result.Id, IsModel(owner.Kind) ? "geometry" : "color", "value"), .. bent is null ? Array.Empty<GraphConnectionSnapshot>() : [bent], .. steps]
        } };
    }

    internal static NodeParameterDefinition Exposure() =>
        new(ExposedParameter, "Exposed", "string", JsonSerializer.SerializeToElement("")) { Hidden = true };

    // The values of a node that can be pins, each with the bit of its number.
    private static IEnumerable<(string Id, uint Bit)> Exposable(GraphNodeKind kind)
    {
        Func<int, string?>? name = ProceduralPixelGraph.Operator(kind) is { } operation
            ? index => ProceduralResourceSchema.CanExpose(operation, index) ? ProceduralResourceSchema.PixelParameterName((int)operation, index) : null
            : ProceduralGeometryGraph.PinStage(kind) is { } modifier ? index => ProceduralResourceSchema.ModelParameterName(modifier, index) : null;
        for (var index = 0; name is not null && index < 16; index++)
            if (name(index) is { } value) yield return (ParameterId(value), 1u << index);
    }

    private static string[] Exposed(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        parameters?.FirstOrDefault(item => item.Id == ExposedParameter)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString()!.Split(',') : [];

    public static bool CanExpose(GraphNodeKind kind, string parameterId) => Exposable(kind).Any(value => value.Id == parameterId);

    public static bool IsExposed(IReadOnlyList<NodeParameterSnapshot>? parameters, string parameterId) => Exposed(parameters).Contains(parameterId);

    /// <summary>The value of <see cref="ExposedParameter"/> with one value exposed or not.</summary>
    public static JsonElement WithExposed(GraphNodeKind kind, IReadOnlyList<NodeParameterSnapshot>? parameters, string parameterId, bool exposed) =>
        JsonSerializer.SerializeToElement(string.Join(',', Exposable(kind).Select(value => value.Id)
            .Where(id => id == parameterId ? exposed : IsExposed(parameters, id))));

    /// <summary>The exposed values of a node as bits, and back as the parameter; null when there is none.</summary>
    internal static uint ExposedBits(GraphNodeKind kind, IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        var exposed = Exposed(parameters);
        return Exposable(kind).Where(value => exposed.Contains(value.Id)).Aggregate(0u, (bits, value) => bits | value.Bit);
    }

    internal static NodeParameterSnapshot? ExposedValue(GraphNodeKind kind, uint bits)
    {
        var exposed = string.Join(',', Exposable(kind).Where(value => (bits & value.Bit) != 0).Select(value => value.Id));
        return exposed.Length > 0 ? new(ExposedParameter, "string", JsonSerializer.SerializeToElement(exposed)) : null;
    }

    /// <summary>The node parameter of a value's name (ScaleU: scaleU).</summary>
    public static string ParameterId(string name) => char.ToLowerInvariant(name[0]) + name[1..];
}
