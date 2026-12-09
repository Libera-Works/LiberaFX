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
        Services.Compilation.CustomTopologyCompilation.IsContextNode(kind) ||
        Services.Compilation.PointAttributeCompilation.IsContextNode(kind);

    // Custom Topology (custom-topology-plan) owns a rule graph through the same contract machinery.
    private static bool IsTopologyRule(GraphNodeKind kind) => Services.Compilation.CustomTopologyCompilation.IsCustom(kind);
    // Point Attributes (#106) owns a per-point value graph the same way.
    private static bool IsPointRule(GraphNodeKind kind) => Services.Compilation.PointAttributeCompilation.IsOwner(kind);

    /// <summary>A renderer node that owns a mandatory Render Graph.</summary>
    public static bool IsRenderer(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.RenderGraph is not null;

    public static RenderGraphContract Contract(GraphNodeKind rendererKind) =>
        GraphNodeDefinition.Find(rendererKind)?.RenderGraph
        ?? throw new InvalidDataException($"Node type '{rendererKind}' does not declare a Render Graph contract.");

    /// <summary>
    /// The contract of one renderer node: its definition's, plus, for a Point Attributes card (#107), the user
    /// attribute columns its Render Output declares.
    /// </summary>
    public static RenderGraphContract Contract(GraphNodeSnapshot renderer) =>
        IsPointRule(renderer.Kind) ? WithColumns(Contract(renderer.Kind), PointAttributeColumns.Of(renderer)) : Contract(renderer.Kind);

    private static RenderGraphContract WithColumns(RenderGraphContract contract, IReadOnlyList<PointAttributeColumns.Column> columns) =>
        columns.Count == 0 ? contract : new RenderGraphContract([.. contract.Outputs, .. columns.Select(PointAttributeColumns.Slot)]);

    /// <summary>Changes when a Render Output's pins change without its renderer type changing (#107 columns).</summary>
    public static string SchemaKey(GraphNodeDefinition definition, IReadOnlyList<NodeParameterSnapshot>? parameters) =>
        definition.Kind.Value == OutputKind ? PointAttributeColumns.Text(parameters) : string.Empty;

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
        if (renderer?.RenderGraph is not { } contract)
        {
            return definition;
        }
        if (pointRule) contract = WithColumns(contract, PointAttributeColumns.TryParse(PointAttributeColumns.Text(parameters)));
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
        output.Default.Particle is { } attribute
            ? $" (unconnected: Render Particle {attribute})"
            : $" (unconnected: {string.Join(", ", output.Default.Value!)})";

    /// <summary>
    /// The default graph of every new renderer: an explicit camera-facing billboard.
    /// <c>Render View → Matrix Axes (X = right, Y = up) → Render Output</c>, with the
    /// particle's position, size and colour wired explicitly. Nothing is implicit.
    /// </summary>
    public static GraphSnapshot CreateDefault(GraphNodeKind rendererKind)
    {
        if (IsTopologyRule(rendererKind)) return Services.Compilation.CustomTopologyCompilation.CreateDefault(rendererKind);
        if (IsPointRule(rendererKind)) return Services.Compilation.PointAttributeCompilation.CreateDefault(rendererKind);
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
        var view = Node(ViewKind, 80, 60);
        var axes = Node("MatrixAxes", 360, 60);
        var particle = Node(ParticleKind, 80, 260);
        var output = Node(OutputKind, 680, 140, new NodeParameterSnapshot(RendererTypeParameter, "string",
            JsonSerializer.SerializeToElement(renderer.TypeId.ToString("D"))));
        var edges = new List<GraphConnectionSnapshot> { new(view.Id, axes.Id, "matrix", "matrix") };
        foreach (var slot in contract.Outputs)
        {
            if (slot.Default.Particle is { } attribute)
            {
                edges.Add(new(particle.Id, output.Id, slot.Id, attribute));
            }
        }
        if (contract.Find("right") is { PortType: "FloatX3" })
        {
            edges.Add(new(axes.Id, output.Id, "right", "xAxis"));
        }
        if (contract.Find("up") is { PortType: "FloatX3" })
        {
            edges.Add(new(axes.Id, output.Id, "up", "yAxis"));
        }
        if (renderer.TypeName == "CpuParticleModelDraw")
        {
            // A CPU or Direct Draw model turns and scales with its Draw Matrix (a Direct Draw's Transform),
            // as its position does: the model axes are the Draw Matrix columns.
            var context = Node(ContextKind, 80, 460);
            var drawAxes = Node("MatrixAxes", 360, 460);
            edges.Add(new(context.Id, drawAxes.Id, "matrix", "drawMatrix"));
            foreach (var axis in new[] { "xAxis", "yAxis", "zAxis" }) edges.Add(new(drawAxes.Id, output.Id, axis, axis));
            return new GraphSnapshot([view, axes, particle, output, context, drawAxes], edges);
        }
        return new GraphSnapshot([view, axes, particle, output], edges);
    }

    /// <summary>A renderer node created in code gets the default Render Graph; other nodes are unchanged.</summary>
    public static GraphNodeSnapshot WithDefault(GraphNodeSnapshot node) =>
        IsRenderer(node.Kind) && node.ChildGraph is null ? node with { ChildGraph = CreateDefault(node.Kind) } : node;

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
        var outputs = graph.Nodes.Where(node => node.Kind.Value == OutputKind).Select(node => node.Id).ToHashSet();
        var type = new NodeParameterSnapshot(RendererTypeParameter, "string",
            JsonSerializer.SerializeToElement(renderer.TypeId.ToString("D")));
        return graph with
        {
            Nodes = graph.Nodes.Select(node => outputs.Contains(node.Id)
                ? node with { Parameters = (node.Parameters ?? []).Where(item => item.Id != RendererTypeParameter).Append(type).ToArray() }
                : node).ToArray(),
            Connections = graph.Connections.Where(edge => !outputs.Contains(edge.TargetNodeId) ||
                contract.Find(edge.TargetPortId ?? "") is not null).ToArray()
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
        foreach (var node in Flatten(graph))
        {
            // Context nodes are checked when they are placed (Render or Topology context, by owner).
            var error = node.PortCategory == GraphPortCategory.Signal ? SignalError
                : IsContextNode(node.Kind) ? null : PlacementError(node.Kind, insideRenderGraph: true);
            if (error is not null)
            {
                throw new InvalidDataException($"Render Graph node '{node.Name}': {error}");
            }
        }
    }

    private const string SignalError = "Signals are not available; a Render Graph is a pure per-view function.";

    /// <summary>Why a node kind cannot be placed here, or null. Shared by the editor and validation.</summary>
    public static string? PlacementError(GraphNodeKind kind, bool insideRenderGraph, bool insideTopologyRule = false,
        bool insidePointRule = false)
    {
        var definition = GraphNodeDefinition.Find(kind);
        var topologyContext = Services.Compilation.CustomTopologyCompilation.IsContextNode(kind);
        var pointContext = Services.Compilation.PointAttributeCompilation.IsContextNode(kind);
        if (topologyContext && !insideTopologyRule)
        {
            return "Topology Point nodes can only be placed in a Custom Topology's graph.";
        }
        if (pointContext && !insidePointRule)
        {
            return "Point Set Point and Point Noise can only be placed in a Point Attributes card's graph.";
        }
        if (insideTopologyRule && IsContextNode(kind) && !topologyContext)
        {
            return "Render Graph nodes are not available in a Custom Topology; use Topology Point.";
        }
        if (insidePointRule && IsContextNode(kind) && !pointContext)
        {
            return "Render Graph nodes are not available in Point Attributes; use Point Set Point.";
        }
        if (definition?.RendererTarget == "Gpu")
        {
            return "GPU renderers are added from the GPU Particle flow.";
        }
        if (!insideRenderGraph)
        {
            return IsContextNode(kind) ? "Render Graph nodes can only be placed in a renderer's Render Graph." : null;
        }
        if (definition is null || definition.PortCategory == GraphPortCategory.Signal ||
            definition.InputPorts?.Any(port => port.Category == GraphPortCategory.Signal) == true ||
            definition.OutputPorts?.Any(port => port.Category == GraphPortCategory.Signal) == true)
        {
            return SignalError;
        }
        if (GameIoSchema.IsNode(kind) || CpuParticleSchema.Name(kind).StartsWith(CpuParticleSchema.Prefix, StringComparison.Ordinal) ||
            definition.IsParticleRenderer || kind == GraphNodeKind.SpawnableGroup || CpuParticleSchema.IsContainer(kind) ||
            kind.Value is "GpuParticle" or "Fluid2D" or "Fluid3D" or "LifeTime" or "OnStart" or "OnDestroy" or "OwnerDestroy" or "Delay")
        {
            return "This node reads or changes simulation state and is not available in a Render Graph.";
        }
        return null;
    }

    /// <summary>Render Graph context nodes are valid only inside a renderer's Render Graph.</summary>
    public static void ValidateLocations(GraphSnapshot graph, bool insideRenderGraph = false)
    {
        foreach (var node in graph.Nodes)
        {
            if (IsContextNode(node.Kind) && !insideRenderGraph)
            {
                throw new InvalidDataException($"'{node.Name}' can only be placed in a renderer's Render Graph.");
            }
            if (node.ChildGraph is { } child)
            {
                if (IsRenderer(node.Kind))
                {
                    Validate(node);
                    ValidateLocations(child, true);
                }
                else
                {
                    ValidateLocations(child, insideRenderGraph && node.Kind == GraphNodeKind.GraphGroup);
                }
            }
        }
    }

    public static IEnumerable<GraphNodeSnapshot> Flatten(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => node.ChildGraph is { } child && node.Kind == GraphNodeKind.GraphGroup
            ? Flatten(child).Prepend(node)
            : [node]);
}
