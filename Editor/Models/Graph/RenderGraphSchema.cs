using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Generic Render Graph authoring rules. Every renderer definition that declares a
/// <see cref="RenderGraphContract"/> owns exactly one Render Graph child graph. The
/// graph is evaluated per Renderer x View x Particle: it reads the view, the particle
/// and the draw context, and writes the renderer's declared Render Output slots. It
/// never writes simulation state, so drawing many views does not re-run simulation.
/// </summary>
public static class RenderGraphSchema
{
    public const string RendererTypeParameter = "rendererType";
    public const string ViewKind = "RenderView";
    public const string ParticleKind = "RenderParticle";
    public const string ParticleCustomKind = "RenderParticleCustom";
    public const string ContextKind = "RenderContext";
    public const string OutputKind = "RenderOutput";

    public static bool IsContextNode(GraphNodeKind kind) =>
        kind.Value is ViewKind or ParticleKind or ParticleCustomKind or ContextKind or OutputKind ||
        LiberaFx.Converter.Cpu.CustomTopologyCompilation.IsContextNode(kind) ||
        LiberaFx.Converter.Cpu.PointAttributeCompilation.IsContextNode(kind);

    // Custom Topology (custom-topology-plan) owns a rule graph through the same contract machinery.
    private static bool IsTopologyRule(GraphNodeKind kind) => LiberaFx.Converter.Cpu.CustomTopologyCompilation.IsCustom(kind);
    // Point Attributes (#106) owns a per-point value graph the same way.
    private static bool IsPointRule(GraphNodeKind kind) => LiberaFx.Converter.Cpu.PointAttributeCompilation.IsOwner(kind);

    /// <summary>A renderer node that owns a mandatory Render Graph.</summary>
    public static bool IsRenderer(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.RenderGraph is not null;

    public static RenderGraphContract Contract(GraphNodeKind rendererKind) =>
        GraphNodeDefinition.Find(rendererKind)?.RenderGraph
        ?? throw new InvalidDataException($"Node type '{rendererKind}' does not declare a Render Graph contract.");

    /// <summary>
    /// The contract of one renderer node: its definition's, plus, for a Point Attributes card (#107), the user
    /// attribute columns its Render Output declares, or, for a Sprite or Model Renderer (#300), the material parameters; a
    /// Metaball Renderer's has a shape or not (#489).
    /// </summary>
    public static RenderGraphContract Contract(GraphNodeSnapshot renderer) =>
        IsPointRule(renderer.Kind) ? WithColumns(Contract(renderer.Kind), PointAttributeColumns.Of(renderer))
            : MetaballRenderer.Is(renderer.Kind) ? MetaballRenderer.Contract(renderer, Contract(renderer.Kind))
            : WithParameters(Contract(renderer.Kind), [.. MaterialParameterPins.Of(renderer).Select(pin => pin.Slot), .. AnimationPin(renderer)]);

    // #351: the place in the animation, while the Model Renderer draws a Vertex Animation.
    private static IReadOnlyList<RenderGraphOutputDefinition> AnimationPin(GraphNodeSnapshot renderer) => VertexAnimationPins.Supports(renderer.Kind)
        ? VertexAnimationPins.Slots(renderer.ChildGraph?.Nodes.FirstOrDefault(node => node.Kind.Value == OutputKind)?.Parameters) : [];

    private static RenderGraphContract WithParameters(RenderGraphContract contract, IReadOnlyList<RenderGraphOutputDefinition> slots) =>
        slots.Count == 0 ? contract : contract with { Outputs = [.. contract.Outputs, .. slots] };

    private static RenderGraphContract WithColumns(RenderGraphContract contract, IReadOnlyList<PointAttributeColumns.Column> columns) =>
        columns.Count == 0 ? contract : new RenderGraphContract([.. contract.Outputs, .. columns.Select(PointAttributeColumns.Slot)]);

    /// <summary>Changes when a Render Output's pins change without its renderer type changing (#107 columns).</summary>
    public static string SchemaKey(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        definition.Kind.Value == OutputKind ? PointAttributeColumns.Text(parameters) + "\n" + MaterialParameterPins.Text(parameters) + (VertexAnimationPins.Shown(parameters) ? "\n" + VertexAnimationPins.PinId : "") : string.Empty;

    public static Guid? RendererType(IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        var value = parameters?.FirstOrDefault(item => item.Id == RendererTypeParameter)?.Value;
        return value is { ValueKind: JsonValueKind.String } text && Guid.TryParse(text.GetString(), out var id) ? id : null;
    }

    public static GraphNodeDefinition? RendererDefinition(IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        RendererType(parameters) is { } id
            ? GraphNodeDefinition.All.FirstOrDefault(item => item.TypeId == id && item.RenderGraph is not null)
            : null;

    /// <summary>Render Output input pins come from its renderer's declared contract.</summary>
    public static GraphNodeDefinition Effective(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (definition.Kind.Value != OutputKind) return definition;
        var renderer = RendererDefinition(parameters);
        // #107: only a Point Attributes card's Render Output declares user attribute columns.
        var pointRule = renderer is not null && IsPointRule(renderer.Kind);
        if (!pointRule)
            definition = definition with { Parameters = definition.Parameters.Where(item => item.Id != PointAttributeColumns.Parameter).ToArray() };
        // #300: only a Sprite or Model Renderer passes material parameters.
        var parameterized = renderer is not null && MaterialParameterPins.Supports(renderer.Kind);
        if (!parameterized)
            definition = definition with { Parameters = definition.Parameters.Where(item => item.Id != MaterialParameterPins.Parameter).ToArray() };
        if (renderer?.RenderGraph is not { } contract)
        {
            return definition;
        }
        if (pointRule) contract = WithColumns(contract, PointAttributeColumns.TryParse(PointAttributeColumns.Text(parameters)));
        if (parameterized) contract = WithParameters(contract, MaterialParameterPins.Slots(parameters));
        if (VertexAnimationPins.Supports(renderer.Kind)) contract = WithParameters(contract, VertexAnimationPins.Slots(parameters));
        return definition with
        {
            InputPorts = contract.Outputs.Select(output => new GraphInputPortDefinition(output.Id, output.Name,
                output.PortType, GraphPortCategory.Parameter)
            {
                DisplayNameKey = output.DisplayNameKey,
                ToolTip = output.Name + DefaultDescription(output)
            }).ToArray()
        };
    }

    private static string DefaultDescription(RenderGraphOutputDefinition output) =>
        output.Default.Lanes is { } lanes ? $" (unconnected: Render Particle {string.Join(", ", lanes)})" : output.Default.Particle is { } attribute
            ? $" (unconnected: Render Particle {attribute})"
            : output.Optional ? " (unconnected: as without this input)" : $" (unconnected: {string.Join(", ", output.Default.Value!)})";

    /// <summary>
    /// The default graph of every new renderer, wired explicitly (nothing is implicit): the particle's
    /// attributes go to the slots that default to them; a sprite gets
    /// <c>Facing (Camera) → Roll Axes (angle = Render Particle Rotation) → Right / Up</c> and a model
    /// <c>Render Context Draw Matrix → Orient Axes (Render Particle Orientation) → X / Y / Z Axis</c> (#127), and so does a metaball (#489).
    /// </summary>
    public static GraphSnapshot CreateDefault(GraphNodeKind rendererKind)
    {
        if (IsTopologyRule(rendererKind)) return LiberaFx.Converter.Cpu.CustomTopologyCompilation.CreateDefault(rendererKind);
        if (IsPointRule(rendererKind)) return LiberaFx.Converter.Cpu.PointAttributeCompilation.CreateDefault(rendererKind);
        if (PreviewMotionGraph.Is(rendererKind)) return PreviewMotionGraph.CreateDefault();
        var renderer = GraphNodeDefinition.Find(rendererKind)
            ?? throw new InvalidDataException($"Unknown renderer '{rendererKind}'.");
        var contract = renderer.RenderGraph
            ?? throw new InvalidDataException($"Renderer '{renderer.QualifiedName}' does not declare a Render Graph contract.");
        GraphNodeSnapshot Node(string kind, double x, double y, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, x, y, definition.PortType,
                definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters);
        }
        var particle = Node(ParticleKind, 80, 260);
        var output = Node(OutputKind, 860, 140, new NodeParameterSnapshot(RendererTypeParameter, "string",
            JsonSerializer.SerializeToElement(renderer.TypeId.ToString("D"))));
        var edges = new List<GraphConnectionSnapshot>();
        foreach (var slot in contract.Outputs)
        {
            if (slot.Default.Particle is { } attribute)
            {
                edges.Add(new(particle.Id, output.Id, slot.Id, attribute));
            }
        }
        if (contract.Find("right") is { PortType: "FloatX3" } && contract.Find("up") is { PortType: "FloatX3" })
        {
            // #127: a sprite faces the camera (Facing, mode Camera) and rolls by the particle's Rotation.
            var facing = Node(LiberaFx.Converter.Cpu.RenderGraphOrientationLowering.FacingKind, 80, 60);
            var roll = Node(LiberaFx.Converter.Cpu.RenderGraphOrientationLowering.RollAxesKind, 480, 60);
            particle = particle with { Y = 340 }; // below the Facing card
            edges.Add(new(facing.Id, roll.Id, "right", "right"));
            edges.Add(new(facing.Id, roll.Id, "up", "up"));
            edges.Add(new(particle.Id, roll.Id, "angle", "rotation"));
            edges.Add(new(roll.Id, output.Id, "right", "right"));
            edges.Add(new(roll.Id, output.Id, "up", "up"));
            return new GraphSnapshot([facing, roll, particle, output], edges);
        }
        if (contract.Find("xAxis") is { PortType: "FloatX3" } && contract.Find("yAxis") is { PortType: "FloatX3" } &&
            contract.Find("zAxis") is { PortType: "FloatX3" })
        {
            // #127: a model's axes are Draw Matrix x Orientation (a CPU or Direct Draw model turns and scales with its
            // Draw Matrix, a Direct Draw's Transform, as its position does; then by the particle's Orientation).
            var context = Node(ContextKind, 80, 620);
            var orient = Node(LiberaFx.Converter.Cpu.RenderGraphOrientationLowering.OrientAxesKind, 400, 620);
            edges.Add(new(context.Id, orient.Id, "matrix", "drawMatrix"));
            edges.Add(new(particle.Id, orient.Id, "orientation", "orientation"));
            foreach (var axis in new[] { "xAxis", "yAxis", "zAxis" }) edges.Add(new(orient.Id, output.Id, axis, axis));
            return new GraphSnapshot([particle, output, context, orient], edges);
        }
        var view = Node(ViewKind, 80, 60);
        var axes = Node("MatrixAxes", 420, 60);
        edges.Add(new(view.Id, axes.Id, "matrix", "matrix"));
        return new GraphSnapshot([view, axes, particle, output], edges);
    }

    /// <summary>
    /// A renderer node created in code gets the default Render Graph, a procedural producer its default
    /// graph; other nodes are unchanged.
    /// </summary>
    public static GraphNodeSnapshot WithDefault(GraphNodeSnapshot node) =>
        node.ChildGraph is not null ? node :
        IsRenderer(node.Kind) ? node with { ChildGraph = CreateDefault(node.Kind) } :
        ProceduralGraph.IsOwner(node.Kind) ? node with { ChildGraph = ProceduralGraph.CreateDefault(node.Kind, node.Id) } : node;

    /// <summary>
    /// Keeps an authored Render Graph when a renderer changes type: Render Output is
    /// re-pointed at the new contract and connections to slots it no longer declares are dropped.
    /// </summary>
    public static GraphSnapshot Retarget(GraphSnapshot? graph, GraphNodeKind rendererKind)
    {
        if (graph is null)
        {
            return CreateDefault(rendererKind);
        }
        var renderer = GraphNodeDefinition.Find(rendererKind)!;
        var contract = Contract(rendererKind);
        var kept = MaterialParameterPins.Supports(rendererKind); // #300: the parameters stay with another renderer that passes them
        var animated = VertexAnimationPins.Supports(rendererKind);
        var outputs = graph.Nodes.Where(node => node.Kind.Value == OutputKind).Select(node => node.Id).ToHashSet();
        var type = new NodeParameterSnapshot(RendererTypeParameter, "string",
            JsonSerializer.SerializeToElement(renderer.TypeId.ToString("D")));
        return graph with
        {
            Nodes = graph.Nodes.Select(node => outputs.Contains(node.Id)
                ? node with { Parameters = (node.Parameters ?? []).Where(item => item.Id != RendererTypeParameter && (kept || item.Id != MaterialParameterPins.Parameter) &&
                    (animated || item.Id != VertexAnimationPins.Parameter)).Append(type).ToArray() }
                : node).ToArray(),
            Connections = graph.Connections.Where(edge => !outputs.Contains(edge.TargetNodeId) ||
                contract.Find(edge.TargetPortId ?? "") is not null ||
                animated && edge.TargetPortId == VertexAnimationPins.PinId ||
                kept && graph.Nodes.Any(node => node.Id == edge.TargetNodeId && MaterialParameterPins.Slots(node.Parameters).Any(slot => slot.Id == edge.TargetPortId))).ToArray()
        };
    }

    /// <summary>Structural rules checked on load, edit and compile.</summary>
    public static void Validate(GraphNodeSnapshot renderer)
    {
        _ = Contract(renderer.Kind);
        if (renderer.ChildGraph is not { } graph)
        {
            throw new InvalidDataException($"Renderer '{renderer.Name}' requires a Render Graph.");
        }
        var outputs = graph.Nodes.Where(node => node.Kind.Value == OutputKind).ToArray();
        if (outputs.Length != 1)
        {
            throw new InvalidDataException($"The Render Graph of '{renderer.Name}' requires exactly one Render Output.");
        }
        var rendererDefinition = GraphNodeDefinition.Find(renderer.Kind)!;
        if (RendererType(outputs[0].Parameters) != rendererDefinition.TypeId)
        {
            throw new InvalidDataException($"The Render Output of '{renderer.Name}' belongs to another renderer type.");
        }
        // Which nodes are usable in the graph is checked when they are added and when the graph is compiled
        // (RequireUsable, #121): a pasted or loaded node that is not usable gets a red frame instead.
    }

    /// <summary>
    /// Compile check (#121): every node of the renderer's graph is usable in its place (CPU or GPU Render Graph,
    /// Custom Topology, Point Attributes), read from the node definitions.
    /// </summary>
    public static void RequireUsable(GraphNodeSnapshot renderer, IReadOnlyList<Guid>? path = null)
    {
        if (renderer.ChildGraph is not { } graph) return;
        // Custom Topology and Point Attributes reach the Render Graph lowering after their own lowering, which adds
        // Render Particle Custom slot reads; their authored graphs are checked by NodeAvailability.RequireUsable.
        // The preview's Motion graph is checked by PreviewMotionCompilation, for the same reason.
        if (IsTopologyRule(renderer.Kind) || IsPointRule(renderer.Kind) || PreviewMotionGraph.Is(renderer.Kind)) return;
        var place = NodeAvailability.ChildPlace(renderer.Kind, NodePlace.Effect);
        if (NodeAvailability.Problems(graph, place, [.. path ?? [], renderer.Id]).FirstOrDefault() is { } problem)
        {
            throw NodeAvailability.NodeError(
                $"The graph of '{renderer.Name}': {NodeAvailability.Describe(problem)} Node {problem.Node.Id:D}.",
                problem.Node.Id, problem.Path);
        }
    }

    /// <summary>
    /// Why a node kind cannot be added to a graph in <paramref name="place"/>, or null: the node's places
    /// (NodeAvailability) and the renderer cards the GPU Particle flow owns. Shared by the editor and MCP.
    /// </summary>
    public static bool IsRibbonOnly(GraphNodeKind kind) => kind.Value == LiberaFx.Converter.Cpu.RenderGraphOrientationLowering.RibbonFacingKind;

    /// <summary>The node inside a group that only a ribbon's Render Graph can have (Ribbon Facing, or Render Particle whose Tangent is read), or null.</summary>
    public static GraphNodeSnapshot? RibbonOnly(GraphSnapshot group) => group.Nodes.FirstOrDefault(node => IsRibbonOnly(node.Kind) ||
        node.Kind.Value == ParticleKind && group.Connections.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == "tangent")) ??
        group.Nodes.Select(node => node.ChildGraph is { } child ? RibbonOnly(child) : null).FirstOrDefault(node => node is not null);

    /// <summary>Whether the graph at <paramref name="path"/> belongs to a renderer that is no ribbon.</summary>
    public static bool IsOfOtherRenderer(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        GraphNodeSnapshot? renderer = null;
        for (var (graph, index) = (root, 0); index < path.Count && graph.Nodes.FirstOrDefault(node => node.Id == path[index]) is { } owner; index++)
        {
            if (IsRenderer(owner.Kind)) renderer = owner;
            if (owner.ChildGraph is not { } child) break;
            graph = child;
        }
        return renderer is not null && GraphNodeDefinition.Find(renderer.Kind)?.RenderGraph is { Strip: false };
    }

    public static string? PlacementError(GraphNodeKind kind, NodePlace place)
    {
        if (GraphNodeDefinition.Find(kind) is not { } definition) return null;
        if (definition.RendererTarget == "Gpu")
        {
            return "GPU renderers are added from the GPU Particle flow.";
        }
        return NodeAvailability.Reason(definition, place);
    }

    /// <summary>Renderers keep their structural rules on load: one Render Output of their own type.</summary>
    public static void ValidateLocations(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.ChildGraph is not { } child) continue;
            if (IsRenderer(node.Kind)) Validate(node);
            ValidateLocations(child);
        }
    }

    public static IEnumerable<GraphNodeSnapshot> Flatten(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => node.ChildGraph is { } child && node.Kind == GraphNodeKind.GraphGroup
            ? Flatten(child).Prepend(node)
            : [node]);
}
