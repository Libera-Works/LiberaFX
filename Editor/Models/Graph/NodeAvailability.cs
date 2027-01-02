using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>A node that is not usable in the place it sits in (#121). <paramref name="Why"/>: what a node pack says of it (#328).</summary>
public sealed record NodeAvailabilityProblem(GraphNodeSnapshot Node, IReadOnlyList<Guid> Path, NodePlace Place,
    string? PortType, string? Why = null)
{
    /// <summary>#562: only a Signal, in a Particle card that runs on the GPU. What it starts does not run there; everything else plays.</summary>
    public bool SignalOnly => NodePlaces.IsGpuStage(Place) && NodeAvailability.IsSignalOnly(Node);
    /// <summary>#562: why it does not run on the GPU, when the place alone does not say it (<see cref="RunsOnProblems"/>).</summary>
    public RunsOnReason? Reason { get; init; }
    /// <summary>#562: a warning. The effect plays, but not everything of it as the author may expect.</summary>
    public bool Plays { get => field || SignalOnly; init; }
}

/// <summary>
/// Which nodes are usable where (#121, docs/design/node-availability.md). The menus, the placement check,
/// the compilers, MCP and the documentation all read the node definitions' places through this class.
/// </summary>
public static class NodeAvailability
{
    private const string NodeIdKey = "LiberaFx.NodeId";
    private const string NodePathKey = "LiberaFx.NodePath";

    /// <summary>A compile error that points at a node: <see cref="TryGetNode"/> reads the node id and its graph path back.</summary>
    /// <param name="first">The error that this one says again at another place. It knows which node failed (<see cref="Marked"/>).</param>
    public static InvalidDataException NodeError(string message, Guid nodeId, IReadOnlyList<Guid> path, Exception? first = null)
    {
        var error = new InvalidDataException(message, first);
        error.Data[NodeIdKey] = nodeId;
        error.Data[NodePathKey] = path.ToArray();
        return error;
    }

    /// <summary>The node a compile error points at (<see cref="NodeError"/>), with the owner ids from the document root.</summary>
    public static bool TryGetNode(Exception error, out Guid nodeId, out IReadOnlyList<Guid> path)
    {
        for (Exception? current = error; current is not null; current = current.InnerException)
        {
            if (current.Data[NodeIdKey] is Guid id && current.Data[NodePathKey] is Guid[] owners)
            {
                nodeId = id;
                path = owners;
                return true;
            }
        }
        nodeId = Guid.Empty;
        path = [];
        return false;
    }

    private const string TranslatedKey = "LiberaFx.Translated";

    /// <summary>The step that makes the operators of the GPU out of a node says which one it cannot make. It does not know where that stands: <see cref="Converter.Language.CodeText.Where"/> finds its line.</summary>
    internal static void Mark(Exception error, Guid nodeId) { if (!error.Data.Contains(TranslatedKey)) error.Data[TranslatedKey] = nodeId; }

    internal static Guid? Marked(Exception error)
    {
        for (Exception? current = error; current is not null; current = current.InnerException)
            if (current.Data[TranslatedKey] is Guid id) return id;
        return null;
    }

    /// <summary>Value types a GPU Render Graph and a GPU kernel evaluate (matrices are lowered to rows first).</summary>
    private static readonly HashSet<string> GpuRenderTypes = new(StringComparer.Ordinal)
        { "Float", "Int32", "Bool", "FloatX2", "FloatX3", "FloatX4", "Color", "Matrix", "Matrix3x3", "Matrix3x4", "Matrix4x4" };

    /// <summary>A node with Signals and no value: no pin of it can make another node wait for a value that is not there.</summary>
    internal static bool IsSignalOnly(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind) is { } definition &&
        definition.PortCategory == GraphPortCategory.Signal && (definition.OutputPorts ?? []).All(port => port.Category == GraphPortCategory.Signal);

    /// <summary>The place of the child graph of <paramref name="owner"/>: a Particle card says itself where it runs (#562).</summary>
    public static NodePlace ChildPlace(GraphNodeSnapshot owner, NodePlace parent) => RunsOnSetting.OnGpu(owner) ? NodePlace.GpuCard : ChildPlace(owner.Kind, parent);

    /// <summary>The place of the child graph of <paramref name="owner"/>, whose own graph is in <paramref name="parent"/>.</summary>
    public static NodePlace ChildPlace(GraphNodeKind owner, NodePlace parent)
    {
        if (owner == GraphLayers.FieldKind) return NodePlace.Field;
        if (owner == GraphLayers.LocalFieldKind) return NodePlace.LocalField;
        if (owner == GraphLayers.TopologyKind || owner == GraphLayers.ParticleTopologyKind || owner == GraphLayers.LocalTopologyKind) return NodePlace.Topology;
        if (owner == GraphLayers.AttributeKind) return NodePlace.Attribute;
        if (owner == GraphLayers.ParticleConstraintKind) return NodePlace.Constraint;
        if (owner == GraphNodeKind.GraphGroup || owner == GraphLayers.ParticleConnectKind) return parent;
        if (owner == GraphNodeKind.SpawnableGroup) return NodePlace.Spawnable;
        if (ParticleEmission.IsStage(owner)) return NodePlace.Emission;
        if (CpuParticleSchema.IsStage(owner))
            return CpuParticleSchema.Name(owner) == "CpuParticleSpawn" ? parent == NodePlace.GpuCard ? NodePlace.GpuSpawn : NodePlace.CpuSpawn
                : parent == NodePlace.GpuCard ? NodePlace.GpuUpdate : NodePlace.CpuUpdate;
        if (CustomTopologyCompilation.IsCustom(owner)) return NodePlace.CustomTopology;
        if (PointAttributeCompilation.IsOwner(owner)) return NodePlace.PointAttributes;
        if (PreviewMotionGraph.Is(owner)) return NodePlace.PreviewMotion;
        if (ProceduralGraph.IsOwner(owner))
            return ProceduralResourceSchema.Name(owner) switch
            {
                "ProceduralModel" => NodePlace.ProceduralModel,
                "ProceduralMaterial" => NodePlace.ProceduralMaterial,
                _ => NodePlace.ProceduralTexture
            };
        if (GraphNodeDefinition.Find(owner) is { RenderGraph: not null } renderer)
            return renderer.RendererTarget == "Gpu" || parent == NodePlace.GpuCard ? NodePlace.GpuRender : NodePlace.CpuRender;
        if (CpuParticleSchema.IsContainer(owner) || GpuParticleEditorService.IsGpu(owner) || DirectDrawSchema.IsNode(owner))
            return NodePlace.Particle;
        return parent;
    }

    /// <summary>The place of the graph at <paramref name="path"/> (owner ids from the document root).</summary>
    public static NodePlace PlaceOf(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        var place = NodePlace.Effect;
        var graph = root;
        IReadOnlyDictionary<Guid, NodePlace>? kernels = null; // the groups of a GPU Particle's kernels (#360)
        foreach (var id in path)
        {
            if (graph?.Nodes.FirstOrDefault(node => node.Id == id) is not { } owner) break;
            place = kernels?.GetValueOrDefault(owner.Id, NodePlace.Particle) is { } kernel && NodePlaces.IsGpuStage(kernel) ? kernel : ChildPlace(owner, place);
            kernels = GpuKernelGroups.Stages(owner);
            graph = owner.ChildGraph;
        }
        return place;
    }

    /// <summary>Whether values of <paramref name="portType"/> can flow in <paramref name="place"/>.</summary>
    public static bool Carries(NodePlace place, string portType) =>
        !((NodePlaces.IsPure(place) || NodePlaces.IsFieldGraph(place)) && portType == "Signal") &&
        (!NodePlaces.IsFieldGraph(place) || GpuRenderTypes.Contains(portType) || GraphEnumBranchSchema.IsEnumPort(portType) || portType is "Field" or "SdfShape" or "Comment") &&
        (place != NodePlace.GpuRender && !NodePlaces.IsGpuStage(place) || GpuRenderTypes.Contains(portType) || GraphEnumBranchSchema.IsEnumPort(portType) ||
            portType == "Comment" || // a block carries nothing
            portType is "Location" or "Signal" && NodePlaces.IsGpuStage(place)); // #562: a place on a shape is four numbers; a stage starts with a Signal

    /// <summary>The first port type of <paramref name="definition"/> that <paramref name="place"/> cannot carry, or null.</summary>
    public static string? UncarriedType(GraphNodeDefinition definition, NodePlace place)
    {
        // #562: a pin beside the values does not take a node away from a kernel. No wire fits on it there: a wire that chooses a Point Set,
        // and the Signal of a Compare, whose Condition is a value.
        var stage = NodePlaces.IsGpuStage(place);
        if (Uncarried(definition.PortType, definition.PortCategory) is { } own) return own;
        foreach (var port in definition.InputPorts ?? [])
            if ((!stage || port.PortType != SelectSchema.PointSetType) && Uncarried(port.PortType, port.Category) is { } input) return input;
        foreach (var port in definition.OutputPorts ?? [])
            if ((!stage || port.Category != GraphPortCategory.Signal) && Uncarried(port.PortType, port.Category) is { } output) return output;
        return null;

        string? Uncarried(string? type, GraphPortCategory? category) =>
            (category == GraphPortCategory.Signal ? "Signal" : type ?? definition.PortType) is var effective && Carries(place, effective) ? null : effective;
    }

    /// <summary>How <paramref name="definition"/> can be used in <paramref name="place"/>: its places, then the value types.</summary>
    public static PlaceUse Use(GraphNodeDefinition definition, NodePlace place) =>
        definition.Places.Use(place) is var use && use != PlaceUse.Unusable && UncarriedType(definition, place) is null && PackProblem(definition, place) is null &&
            CardProblem(definition, place) is null ? use : PlaceUse.Unusable;

    public static bool IsUsable(GraphNodeDefinition definition, NodePlace place) => Use(definition, place) != PlaceUse.Unusable;

    /// <summary>#328: why an operator of a node pack cannot be computed in <paramref name="place"/>; null for every other node.</summary>
    private static string? PackProblem(GraphNodeDefinition definition, NodePlace place) => PackNodes.IsGpu(place) ? PackNodes.Unlinked(definition) : PackNodes.CpuProblem(definition);

    /// <summary>#562: why a renderer does not draw the particles of a card that runs on the GPU; null for every other node.</summary>
    private static string? CardProblem(GraphNodeDefinition definition, NodePlace place) =>
        place == NodePlace.GpuCard && definition.RendererTarget == "Cpu" && RendererDrawings.OnGpu(definition.Kind) is null ? "it does not draw GPU particles." : null;

    /// <summary>The places <paramref name="definition"/> is usable in (data and value types), in declaration order.</summary>
    public static IEnumerable<NodePlace> UsablePlaces(GraphNodeDefinition definition) =>
        NodePlaces.Named.Where(place => IsUsable(definition, place));

    /// <summary>English name of a place for messages and generated documentation, with an article.</summary>
    public static string PlaceName(NodePlace place) => place switch
    {
        NodePlace.Effect => "the Effect Graph",
        NodePlace.Spawnable => "a Spawnable Group",
        NodePlace.Emission => "an Emission graph",
        NodePlace.Particle => "a particle's or Direct Draw's own level",
        NodePlace.CpuSpawn => "the Spawn stage of a CPU particle",
        NodePlace.CpuUpdate => "the Update stage of a CPU particle",
        NodePlace.GpuSpawn => "the Spawn stage of a particle that runs on the GPU",
        NodePlace.GpuUpdate => "the Update stage of a particle that runs on the GPU",
        NodePlace.GpuCard => "a particle that runs on the GPU",
        NodePlace.CpuRender => "a CPU Render Graph",
        NodePlace.GpuRender => "a GPU Render Graph",
        NodePlace.CustomTopology => "a Custom Topology",
        NodePlace.PointAttributes => "a Point Attributes graph",
        NodePlace.Field => "the World Field graph",
        NodePlace.Topology => "a Topology Graph",
        NodePlace.Attribute => "the Attribute Graph",
        NodePlace.LocalField => "a Local Field graph",
        NodePlace.Constraint => "a particle's Constraint",
        NodePlace.ProceduralTexture => "a Procedural Texture's graph",
        NodePlace.ProceduralMaterial => "a Procedural Material's graph",
        NodePlace.ProceduralModel => "a Procedural Model's graph",
        NodePlace.PreviewMotion => "the preview's Motion graph",
        _ => place.ToString()
    };

    /// <summary>Why <paramref name="definition"/> is not usable in <paramref name="place"/>, or null when it is.</summary>
    public static string? Reason(GraphNodeDefinition definition, NodePlace place)
    {
        if (!IsUsable(definition, place) && PackProblem(definition, place) is null && RunsOnProblems.Reason(new(new GraphNodeSnapshot(Guid.Empty, definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory),
                [], place, definition.Places.IsUsable(place) ? UncarriedType(definition, place) : null)) is { } reason)
            return $"'{definition.Name}' does not run on the GPU: {reason.English}";
        if (definition.Places.Use(place) == PlaceUse.Unusable)
            return $"'{definition.Name}' is not usable in {PlaceName(place)}.{(PackProblem(definition, place) is { } gpu ? " " + Sentence(gpu) : "")}";
        return UncarriedType(definition, place) is { } type
            ? $"'{definition.Name}' uses {GraphNodeDefinition.DisplayPortType(type)} values, which {PlaceName(place)} cannot carry."
            : (PackProblem(definition, place) ?? CardProblem(definition, place)) is { } why ? $"'{definition.Name}' is not usable in {PlaceName(place)}. {Sentence(why)}" : null;
    }

    private static string Sentence(string text) => char.ToUpperInvariant(text[0]) + text[1..];

    /// <summary>
    /// The nodes of <paramref name="scope"/> (in <paramref name="place"/>, at <paramref name="path"/>) that are not
    /// usable there; with <paramref name="recursive"/>, also those in every child graph. Reroutes and group
    /// boundaries are checked with the value type their wires give them.
    /// </summary>
    public static IEnumerable<NodeAvailabilityProblem> Problems(GraphSnapshot scope, NodePlace place,
        IReadOnlyList<Guid> path, bool recursive = true, IReadOnlyDictionary<Guid, GraphNodeDefinition>? resolved = null)
    {
        var effective = resolved;
        foreach (var node in scope.Nodes)
        {
            if (GraphNodeDefinition.Find(node.Kind) is { } definition && !UnknownNodes.IsUnknown(definition))
            {
                var why = PackProblem(definition, place) ?? CardProblem(definition, place);
                if (why is not null || definition.Places.Use(place) == PlaceUse.Unusable)
                {
                    // #377: a placed effect keeps its own Attribute and Topology graphs and its Owner Discontinuity.
                    var kept = GraphLayers.IsLayer(node.Kind) || InnerGameIoLowering.IsDiscontinuity(node.Kind);
                    if (why is not null || !kept || EffectNodeSchema.MatrixInput(scope) is null)
                        yield return new NodeAvailabilityProblem(node, path, place, null, why);
                }
                else
                {
                    if (effective is null)
                    {
                        try { effective = GraphPolymorphism.Resolve(scope); }
                        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or KeyNotFoundException)
                        {
                            effective = new Dictionary<Guid, GraphNodeDefinition>();
                        }
                    }
                    if (UncarriedType(effective.GetValueOrDefault(node.Id) ?? definition, place) is { } type)
                        yield return new NodeAvailabilityProblem(node, path, place, type);
                }
            }
            // #360: a group its author keeps to other places.
            if (node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { GroupPlaces: { } allowed } && !allowed.Contains(NodePlaces.Id(place)))
                yield return new NodeAvailabilityProblem(node, path, place, null, "its author lets it be used only in " +
                    string.Join(", ", allowed.Select(id => NodePlaces.TryParsePlace(id, out var other) ? PlaceName(other) : id)) + ".");
            if (recursive && node.ChildGraph is { } child)
            {
                if (GpuKernelGroups.Stages(node) is { Count: > 0 } kernels)
                    foreach (var card in child.Nodes.Where(card => kernels.ContainsKey(card.Id)))
                        foreach (var problem in Problems(new([card], []), kernels[card.Id], [.. path, node.Id]))
                            yield return problem;
                foreach (var problem in Problems(GpuKernelGroups.WithoutGroups(node), ChildPlace(node, place), [.. path, node.Id]))
                    yield return problem;
            }
        }
    }

    /// <summary>The message of one problem: what the node is, where it is, and why it cannot be used there.</summary>
    public static string Describe(NodeAvailabilityProblem problem)
    {
        var definition = GraphNodeDefinition.Find(problem.Node.Kind);
        var name = definition?.Name ?? problem.Node.Kind.Value;
        if (RunsOnProblems.Reason(problem) is { } reason) return $"'{problem.Node.Name}' does not run on the GPU: {reason.English}";
        return problem.PortType is { } type
            ? $"'{problem.Node.Name}' ({name}) carries {GraphNodeDefinition.DisplayPortType(type)} values, which {PlaceName(problem.Place)} cannot carry."
            : $"'{problem.Node.Name}' ({name}) is not usable in {PlaceName(problem.Place)}." + (problem.Why is { } why ? " " + Sentence(why) : Hint(problem));
    }

    // What to use instead, where the replacement is not obvious from the place.
    private static string Hint(NodeAvailabilityProblem problem) =>
        GameIoSchema.IsNode(problem.Node.Kind) && !GameIoSchema.IsInstanceNode(problem.Node.Kind)
            ? " Place it in the effect graph, a Graph Group or a Spawnable Group, and wire its value in."
            : problem.Place == NodePlace.CpuSpawn && VariableSchema.Is(problem.Node.Kind)
                ? " Spawn runs once, so there is no later step to remember for. To pass a value from Spawn to another place, use an attribute."
            : CpuParticleSchema.IsConstraintCard(problem.Node.Kind)
                ? " It belongs in a Constraint card of its particle's Connect, the stage after Update."
            : problem.Node.Kind.Value == "InstanceRemaining"
                ? " Read it in the graph that has the Life Time, and hand the value on."
            : problem.Node.Kind.Value == "PointSetCurveFollow"
                ? " It moves a particle, so it belongs in Spawn or Update. For a place on the curve use Sample Curve."
            : NamedThings.ReadsPointSet(problem.Node.Kind) && GraphNodeDefinition.Find(problem.Node.Kind)!.Places.IsUsable(NodePlace.CpuUpdate)
                ? " Read the Point Set in Update, or in the graph of the effect, and hand the value on, for example by an attribute. A small CPU particle system that keeps its points can do this."
                : "";

    /// <summary>Compile check: every node of the document is usable where it is. Throws for the first that is not.</summary>
    public static void RequireUsable(GraphSnapshot root)
    {
        if (Problems(root, NodePlace.Effect, []).Concat(RunsOnProblems.Across(root)).FirstOrDefault(problem => !problem.Plays) is not { } problem) return;
        var where = OwnerNames(root, problem.Path);
        throw NodeAvailability.NodeError(
            RunsOnProblems.Reason(problem) is not null ? $"{Describe(problem)} Node {problem.Node.Id:D}{(where.Length == 0 ? "" : $" in '{where}'")}." : $"{Describe(problem)} Node {problem.Node.Id:D}{(where.Length == 0 ? "" : $" in '{where}'")}. " +
            "Remove it or move it to a graph where it is usable.", problem.Node.Id, problem.Path);
    }

    /// <summary>The names of the owners on <paramref name="path"/>, joined with " / ".</summary>
    public static string OwnerNames(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        var names = new List<string>();
        var graph = root;
        foreach (var id in path)
        {
            if (graph?.Nodes.FirstOrDefault(node => node.Id == id) is not { } owner) break;
            if (!GraphLayers.IsHidden(owner.Kind) || GraphLayers.IsLayer(owner.Kind)) names.Add(owner.Name);
            graph = owner.ChildGraph;
        }
        return string.Join(" / ", names);
    }
}
