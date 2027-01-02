using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Gpu;

/// <summary>Render output layout delivered with a GPU renderer: float offset and declared space per slot.</summary>
public sealed record GpuRenderOutput(string Id, int Offset, int Width, string Space);

/// <summary>A compiled GPU Render Graph: one Render-stage register packet plus its output row layout.</summary>
public sealed record GpuRenderProgram(string Base64, int Stride, IReadOnlyList<GpuRenderOutput> Outputs)
{
    /// <summary>#294: the operators the packet uses by full name, and the packs (with their table hash) they come from.</summary>
    public IReadOnlyList<GpuPacketOperator> Operators => GpuOperatorNames.Used(Base64);
    public IReadOnlyList<GpuPacketPack> OperatorPacks => GpuOperatorNames.Packs;
    /// <summary>What its outputs depend on, for the draw that is compiled with it; not in the package.</summary>
    [System.Text.Json.Serialization.JsonIgnore]
    public LiberaFx.Converter.Ir.IrHead? Results { get; init; }
}

/// <summary>
/// GPU renderers are ordinary renderer nodes with a Render Graph, kept in the GPU Particle's
/// child graph and linked to their flow step by the hidden "flowId" parameter. The Render
/// Graph shares the CPU front end (<see cref="RenderGraphCompilation.Lower"/>) and is then
/// translated to a Render-stage register kernel that the engine evaluates per view on the GPU.
/// </summary>
public static partial class GpuRenderGraph
{
    public const string SpriteRendererName = "GpuParticleSpriteRenderer";
    public const string ModelRendererName = "GpuParticleModelRenderer";
    public const string MetaballRendererName = "GpuParticleMetaballRenderer";
    public const string DecalRendererName = "GpuParticleDecalRenderer";
    public const string LightRendererName = LightRenderer.GpuTypeName;
    public const string FlowIdParameter = "flowId";

    public static GraphNodeKind SpriteRendererKind => GraphNodeDefinition.All.Single(item =>
        item.Namespace == "LiberaFx" && item.TypeName == SpriteRendererName).Kind;


    public static GraphNodeKind ModelRendererKind => GraphNodeDefinition.All.Single(item =>
        item.Namespace == "LiberaFx" && item.TypeName == ModelRendererName).Kind;

    public static GraphNodeKind MetaballRendererKind => GraphNodeDefinition.All.Single(item =>
        item.Namespace == "LiberaFx" && item.TypeName == MetaballRendererName).Kind;

    public static GraphNodeKind DecalRendererKind => GraphNodeDefinition.All.Single(item =>
        item.Namespace == "LiberaFx" && item.TypeName == DecalRendererName).Kind;

    public static GraphNodeKind LightRendererKind => GraphNodeDefinition.All.Single(item =>
        item.Namespace == "LiberaFx" && item.TypeName == LightRendererName).Kind;

    /// <summary>Renderer node kind for a render step, from its renderer type (Sprite, Model, Metaball, Decal or Light).</summary>
    public static GraphNodeKind RendererKind(GpuEditorState state, string flowId) =>
        state.RendererSettings.GetValueOrDefault(flowId)?.Renderer switch
        {
            GpuSpriteRenderer.Model => ModelRendererKind,
            GpuSpriteRenderer.Metaball => MetaballRendererKind,
            GpuSpriteRenderer.Decal => DecalRendererKind,
            GpuSpriteRenderer.Light => LightRendererKind,
            _ => SpriteRendererKind
        };

    /// <summary>A GPU particle renderer drawn per particle (a flow step); not the GPU Ribbon Renderer, which draws a topology.</summary>
    public static bool IsRenderer(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.RendererTarget == "Gpu" && !RibbonRendererSchema.Is(kind);

    /// <summary>#302: a GPU renderer card of a project. It is none of the render step's own types, so nothing turns it into one.</summary>
    public static bool IsProjectRenderer(GraphNodeKind kind) =>
        IsRenderer(kind) && kind != SpriteRendererKind && kind != ModelRendererKind && kind != MetaballRendererKind && kind != DecalRendererKind &&
        kind != LightRendererKind;

    /// <summary>#302: GPU particles have no way to a project's drawing code; its card must not be drawn as another kind.</summary>
    public static void RejectProjectRenderers(GraphSnapshot? child, Guid particle)
    {
        if (child?.Nodes.FirstOrDefault(node => IsProjectRenderer(node.Kind)) is not { } renderer) return;
        throw new InvalidDataException($"GPU renderer '{GraphNodeDefinition.Find(renderer.Kind)!.QualifiedName}' (node {renderer.Id:D} of GPU Particle " +
            $"{particle:D}) is not supported by this compiler: a project's renderers do not draw GPU particles. " +
            "Replace it with a GPU Sprite Renderer, GPU Model Renderer, GPU Metaball Renderer, GPU Decal Renderer or GPU Light Renderer.");
    }

    public static string? FlowId(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(p => p.Id == FlowIdParameter) is { Value.ValueKind: JsonValueKind.String } parameter
            ? parameter.Value.GetString() : null;

    /// <summary>Sprite flow steps, each drawn through a Render Graph.</summary>
    public static IEnumerable<FlowStep> SpriteFlows(GpuEditorState state) =>
        state.IsFluid
            ? []
            : state.Program.Flow.Where(flow => flow.Kind == FlowKind.RenderSprite);

    public static GraphNodeSnapshot? Renderer(GraphSnapshot? child, string flowId) =>
        child?.Nodes.FirstOrDefault(node => IsRenderer(node.Kind) && FlowId(node) == flowId);

    /// <summary>
    /// Keeps one renderer node per sprite flow step: missing renderers get the default Render
    /// Graph, renderers of removed steps are deleted, and existing Render Graphs are preserved.
    /// A renderer whose type changed (Sprite / Model) is retargeted with its graph; a project's card stays as it is (#302). Render Particle Custom nodes follow
    /// their attribute's type, and its name when <paramref name="before"/> has the state before a rename.
    /// </summary>
    public static GraphSnapshot Synchronize(GraphSnapshot? child, GpuEditorState state, Guid owner, GpuEditorState? before = null)
    {
        child ??= new GraphSnapshot([], []);
        if (UnknownNodes.HasUnread(child)) return child; // what is missing may be in the line that cannot be read
        if (!state.IsFluid) child = GpuKernelGroups.Synchronize(RenderParticleCustomSchema.Synchronize(child, state.Program, before?.Program), state.Program); // #225, #360
        var flows = SpriteFlows(state).ToArray();
        // Renderers of steps that are only suspended (fluid mode, shared Ribbon sprite) keep their graphs.
        var wanted = state.Program.Flow.Where(flow => flow.Kind == FlowKind.RenderSprite).Select(flow => flow.Id).ToHashSet(StringComparer.Ordinal);
        var kept = new HashSet<string>(StringComparer.Ordinal);
        var nodes = new List<GraphNodeSnapshot>();
        var removed = new HashSet<Guid>();
        var retargeted = false;
        foreach (var node in child.Nodes)
        {
            if (IsRenderer(node.Kind) && (FlowId(node) is not { } flow || !wanted.Contains(flow) || !kept.Add(flow)))
            {
                removed.Add(node.Id);
                continue;
            }
            if (IsRenderer(node.Kind) && !IsProjectRenderer(node.Kind) && RendererKind(state, FlowId(node)!) is var kind && kind != node.Kind)
            {
                var target = GraphNodeDefinition.Find(kind)!;
                var previous = GraphNodeDefinition.Find(node.Kind)!;
                nodes.Add(node with
                {
                    Kind = kind,
                    Name = node.Name.StartsWith(previous.Name, StringComparison.Ordinal) ? target.Name + node.Name[previous.Name.Length..] : node.Name,
                    ChildGraph = RenderGraphSchema.Retarget(node.ChildGraph, kind)
                });
                retargeted = true;
                continue;
            }
            // #181: a renamed renderer (GPU inspector) names its node, so its Material / Model pins carry the name.
            if (IsRenderer(node.Kind) && state.RendererSettings.GetValueOrDefault(FlowId(node)!)?.Name is { Length: > 0 } authored &&
                authored != node.Name)
            {
                nodes.Add(node with { Name = authored });
                retargeted = true;
                continue;
            }
            nodes.Add(node);
        }
        var stage = ParticleEmission.Stage(child);
        for (var index = 0; index < flows.Length; index++)
        {
            var flow = flows[index];
            if (kept.Contains(flow.Id)) continue;
            var definition = GraphNodeDefinition.Find(RendererKind(state, flow.Id))!;
            nodes.Add(new GraphNodeSnapshot(Id(owner, flow.Id), definition.Kind,
                flows.Length == 1 ? definition.Name : $"{definition.Name} · {flow.Id}",
                (stage?.X ?? 80) + 360, (stage?.Y ?? 80) + index * 160, definition.PortType, definition.PortCategory,
                Parameters: [new NodeParameterSnapshot(FlowIdParameter, "string", JsonSerializer.SerializeToElement(flow.Id))],
                ChildGraph: RenderGraphSchema.CreateDefault(definition.Kind)));
        }
        var connections = child.Connections.Where(edge => !removed.Contains(edge.SourceNodeId) && !removed.Contains(edge.TargetNodeId)).ToList();
        var inputsChanged = SynchronizeInputs(owner, nodes, connections);
        if (removed.Count == 0 && !retargeted && !inputsChanged && nodes.Count == child.Nodes.Count) return child;
        return child with { Nodes = nodes, Connections = connections.ToArray() };
    }

    /// <summary>
    /// #181: <paramref name="gpu"/> with its renderer graph in step with its GPU state, and the GPU Particle pin that feeds
    /// <paramref name="port"/> (material / model) of the renderer of <paramref name="flowId"/> (its first renderer by default).
    /// </summary>
    public static (GraphNodeSnapshot Node, string Pin) RendererPin(GraphNodeSnapshot gpu, string port = RendererInputs.MaterialPort,
        string? flowId = null)
    {
        var child = Synchronize(gpu.ChildGraph, GpuParticleEditorService.ReadState(gpu), gpu.Id);
        var renderer = (flowId is null ? child.Nodes.FirstOrDefault(node => IsRenderer(node.Kind)) : Renderer(child, flowId))
            ?? throw new InvalidOperationException("The GPU Particle has no such renderer.");
        return (gpu with { ChildGraph = child }, RendererInputs.OuterPin(child, renderer.Id, port)
            ?? throw new InvalidOperationException($"The renderer has no '{port}' pin."));
    }

    /// <summary>
    /// #181: each renderer takes its Material (and a Model renderer its Model) through a renderer input node, shown as a
    /// GPU Particle pin. Missing inputs are added with ids derived from the renderer's flow step; inputs that feed no
    /// card port any more (the renderer was removed, or its type lost the port) are removed with their wires.
    /// </summary>
    private static bool SynchronizeInputs(Guid owner, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> connections)
    {
        var changed = false;
        var byId = nodes.ToDictionary(node => node.Id);
        bool Feeds(GraphConnectionSnapshot edge) => byId.TryGetValue(edge.TargetNodeId, out var target) &&
            RendererInputs.Ports(target.Kind).Any(port => port.Id == edge.TargetPortId);
        foreach (var input in nodes.Where(node => CpuParticleSchema.IsRendererInput(node.Kind)).ToArray())
        {
            var outgoing = connections.Where(edge => edge.SourceNodeId == input.Id).ToArray();
            if (outgoing.Length != 0 && outgoing.All(Feeds)) continue;
            nodes.Remove(input);
            connections.RemoveAll(edge => edge.SourceNodeId == input.Id || edge.TargetNodeId == input.Id);
            changed = true;
        }
        var child = new GraphSnapshot(nodes, connections);
        foreach (var renderer in nodes.Where(node => IsRenderer(node.Kind)).ToArray())
        {
            var flow = FlowId(renderer) ?? renderer.Id.ToString("D");
            var missing = RendererInputs.Missing(child, renderer).Select(port => port.Id).ToHashSet(StringComparer.Ordinal);
            if (missing.Count == 0) continue;
            var (inputs, wires) = RendererInputs.Create(renderer, port => Id(owner, flow + ":" + port));
            foreach (var wire in wires.Where(wire => missing.Contains(wire.TargetPortId!)))
            {
                nodes.Add(inputs.Single(input => input.Id == wire.SourceNodeId));
                connections.Add(wire);
            }
            changed = true;
        }
        return changed;
    }

    /// <summary>Every sprite flow step has exactly one renderer node with a valid Render Graph.</summary>
    public static void Validate(GraphNodeSnapshot gpu)
    {
        var state = GpuParticleEditorService.ReadState(gpu);
        foreach (var flow in SpriteFlows(state))
        {
            var renderers = gpu.ChildGraph?.Nodes.Where(node => IsRenderer(node.Kind) && FlowId(node) == flow.Id).ToArray() ?? [];
            if (renderers.Length != 1)
                throw new InvalidDataException($"GPU sprite step '{flow.Id}' of '{gpu.Name}' requires exactly one GPU Sprite Renderer with a Render Graph.");
            if (renderers[0].Kind != RendererKind(state, flow.Id))
                throw new InvalidDataException($"GPU sprite step '{flow.Id}' of '{gpu.Name}' has a renderer node of the wrong type.");
            RenderGraphSchema.Validate(renderers[0]);
        }
    }

    private static Guid Id(Guid owner, string flowId) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.GpuRenderer.v1:{owner:D}:{flowId}")).AsSpan(0, 16), true);

    /// <summary>#562: whether a renderer of a particle card reads the Particle ID.</summary>
    internal static bool ReadsId(GraphSnapshot card) => card.Nodes.Any(renderer => renderer.ChildGraph is { } child && GraphNodeDefinition.Find(renderer.Kind)?.RendererTarget is { } &&
        RenderGraphSchema.Flatten(child).Any(node => node.Kind.Value == RenderGraphSchema.ParticleKind &&
            Edges(child).Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == "id")));

    private static IEnumerable<GraphConnectionSnapshot> Edges(GraphSnapshot graph) => graph.Connections.Concat(graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? Edges(child) : []));

    /// <summary>
    /// Compiles a GPU renderer's Render Graph. GPU particle Size is the full width and height in
    /// metres, as on CPU particles (#240); Render Particle Size is it times the renderer's size
    /// scale (a uniform), so the Sprite contract is identical to CPU renderers.
    /// </summary>
    public static GpuRenderProgram Compile(GraphNodeSnapshot renderer, GpuEditorState state) => Compile(renderer, state, requireUsable: true);

    /// <summary>
    /// <paramref name="requireUsable"/> false skips the node places check (#121), so a test can see which nodes
    /// the register compiler translates and compare them with the definitions.
    /// </summary>
    internal static GpuRenderProgram Compile(GraphNodeSnapshot renderer, GpuEditorState state, bool requireUsable)
    {
        if (!IsRenderer(renderer.Kind))
            throw new InvalidDataException($"'{renderer.Name}' is not a GPU renderer.");
        var lowered = RenderGraphCompilation.Lower(renderer, requireUsable);
        // #127: named attributes (Orientation) are read at their words in the lowered program's particle, the one
        // the engines allocate (constraints and goals add hidden attributes).
        var particle = GpuStoredAttributes.Of(state.Program);
        var kernel = new GpuRenderKernelBuilder(renderer, particle: particle, declared: state.Program.Attributes).Build(lowered);
        var compiled = GpuRenderKernel.Compile(kernel, particle);
        return new GpuRenderProgram(Convert.ToBase64String(compiled.SerializeLittleEndian()), lowered.Stride,
            lowered.Outputs.Select(output => new GpuRenderOutput(output.Id, output.Offset, output.Width, output.Space.ToString())).ToArray()) { Results = compiled.HeadOfResults };
    }

    /// <summary>
    /// Compiles a Custom Topology's lowered rule graph (custom-topology-plan) for the GPU topology
    /// kernel: the same Render-stage register packet, but its custom inputs are the topology inputs
    /// (index, count, nearest point, ...) the kernel computes per point, and positions stay in
    /// simulation space like the topology's points.
    /// </summary>
    public static GpuRenderProgram CompileTopology(GraphNodeSnapshot custom, RenderGraphCompilation.LoweredGraph lowered,
        GpuParticleRecord particle)
    {
        RequireGpuUsable(custom);
        var kernel = new GpuRenderKernelBuilder(custom, topology: true).Build(lowered);
        var compiled = GpuRenderKernel.Compile(kernel, particle, topology: true);
        return new GpuRenderProgram(Convert.ToBase64String(compiled.SerializeLittleEndian()), lowered.Stride,
            lowered.Outputs.Select(output => new GpuRenderOutput(output.Id, output.Offset, output.Width, output.Space.ToString())).ToArray());
    }

    /// <summary>
    /// #128: a Ribbon renderer of GPU particles with its own Render Graph. The Ribbon contract (Position, Width = Size X,
    /// Color, Normal, an optional Width Direction) is evaluated per built strip point by GpuTopologyRender: a point is a particle with Position, Size
    /// (width, width) and Color in effect world, Tangent its strip direction (render uniform 24), the identity draw rows
    /// and the frame's view. Every node must be usable in a GPU Render Graph (also for a CPU card whose ◆ topology is
    /// built by GPU particles). <paramref name="values"/> gets a lane for each number of the particle's attributes that it
    /// reads, behind the material's (#507); null: the points carry none.
    /// </summary>
    public static GpuRenderProgram CompileRibbon(GraphNodeSnapshot ribbon, GpuRibbonValues? values = null)
    {
        if (ribbon.ChildGraph is { } child &&
            NodeAvailability.Problems(child, NodePlace.GpuRender, [ribbon.Id]).FirstOrDefault() is { } problem)
            throw NodeAvailability.NodeError(
                $"Ribbon renderer '{ribbon.Name}' draws GPU particles: {NodeAvailability.Describe(problem)} Node {problem.Node.Id:D}.",
                problem.Node.Id, problem.Path);
        var lowered = RenderGraphCompilation.Lower(ribbon, requireUsable: false);
        var slanted = lowered.Outputs.Any(output => output.Id == "widthDirection");
        if (lowered.Stride != (slanted ? GpuRenderKernel.SlantedRibbonStride : GpuRenderKernel.RibbonStride) ||
            !lowered.Outputs.Select(output => (output.Id, output.Offset, output.Width))
                .SequenceEqual(slanted ? GpuRenderKernel.SlantedRibbonOutputs : GpuRenderKernel.RibbonOutputs))
            throw new InvalidDataException($"Ribbon renderer '{ribbon.Name}': the Ribbon output row does not match the GPU ribbon layout.");
        var kernel = new GpuRenderKernelBuilder(ribbon, particle: values?.Stored, ribbon: true, declared: values?.Program.Attributes, points: values).Build(lowered);
        var compiled = GpuRenderKernel.CompileRibbon(kernel, values?.Lanes.Count ?? 0);
        return new GpuRenderProgram(Convert.ToBase64String(compiled.SerializeLittleEndian()), lowered.Stride,
            lowered.Outputs.Select(output => new GpuRenderOutput(output.Id, output.Offset, output.Width, output.Space.ToString())).ToArray());
    }

    /// <summary>
    /// A Custom Topology of GPU particles runs on the GPU register evaluator: besides its own context nodes, every
    /// node must be usable in a GPU Render Graph (node places, #121).
    /// </summary>
    private static void RequireGpuUsable(GraphNodeSnapshot custom)
    {
        foreach (var node in RenderGraphSchema.Flatten(custom.ChildGraph ?? new GraphSnapshot([], [])))
        {
            if (GraphNodeDefinition.Find(node.Kind) is not { } definition || UnknownNodes.IsUnknown(definition) ||
                CustomTopologyCompilation.IsContextNode(node.Kind) || node.Kind.Value == RenderGraphSchema.OutputKind)
            {
                continue;
            }
            if (!NodeAvailability.IsUsable(definition, NodePlace.GpuRender))
            {
                throw NodeAvailability.NodeError(
                    $"Custom Topology '{custom.Name}' runs on GPU particles: '{node.Name}' ({definition.Name}) is not usable in " +
                    $"{NodeAvailability.PlaceName(NodePlace.GpuRender)}. Node {node.Id:D}.", node.Id, [custom.Id]);
            }
        }
    }

    private sealed partial class GpuRenderKernelBuilder(GraphNodeSnapshot renderer, bool topology = false,
        GpuParticleRecord? particle = null, bool ribbon = false, bool cpuParticles = false,
        IReadOnlyList<AttributeDeclaration>? declared = null, string? kernelPrefix = null, GpuRibbonValues? points = null)
    {
        /// <summary>#360: the nodes of a Graph Group in a Spawn or Update kernel, not of a Render Graph.</summary>
        private bool IsKernel => kernelPrefix is not null;
        private bool IsTopology => topology;
        private bool IsCpuParticles => cpuParticles;
        private string RendererName => renderer.Name;
        /// <summary>#151 2b: the CPU-only values a CPU-particle program reads (attribute name, source, index, type).</summary>
        public SortedDictionary<string, (string Source, int Index, GpuType Type)> CpuInputs { get; } = new(StringComparer.Ordinal);
        private readonly List<GpuNode> _nodes = [];
        private readonly Dictionary<string, GpuType> _types = new(StringComparer.Ordinal);
        private readonly Dictionary<Guid, string[]> _read = []; // the output pins of each node that a wire reads
        private readonly Dictionary<string, int> _shared = new(StringComparer.Ordinal); // the place of an operator in _nodes
        private readonly List<IrNode> _declared = [];
        private IrNode? _owner; // #395: the node whose values are being made, for its operators
        private bool _emitted;
        private int _first;

        private string Emit(GpuOp op, GpuType type, IReadOnlyList<string>? inputs = null, IReadOnlyList<double>? value = null,
            string? attribute = null, string? uniform = null, int? component = null)
        {
            var key = $"{op}|{type}|{string.Join(",", inputs ?? [])}|{string.Join(",", value ?? [])}|{attribute}|{uniform}|{component}";
            _emitted = true;
            if (_shared.TryGetValue(key, out var place))
            {
                var made = _nodes[place];
                // The other node said the same: the account counts both (IrProgram.AddTwin).
                if (_owner is not null && made.Owner != _owner && made.AlsoFor?.Contains(_owner) != true)
                    _nodes[place] = made with { AlsoFor = [.. made.AlsoFor ?? [], _owner] };
                return made.Id;
            }
            var id = NextId();
            _nodes.Add(new GpuNode
            {
                Id = id, Op = op, Type = type, Inputs = [.. inputs ?? []], Value = [.. value ?? []],
                Attribute = attribute, Uniform = uniform, ComponentIndex = component, Owner = _owner
            });
            _types[id] = type;
            _shared[key] = _nodes.Count - 1;
            return id;
        }

        private string NextId() => $"{kernelPrefix ?? "r"}{_first + _nodes.Count:D5}";
        private string Constant(GpuType type, params double[] values) => Emit(GpuOp.Constant, type, value: values);
        private string Scalar(double value) => Constant(GpuType.Float, value);
        private static int Width(GpuType type) => ParticleAbi.FloatComponentCount(type);
        private static GpuType Vector(int width) => width switch
        {
            1 => GpuType.Float, 2 => GpuType.Float2, 3 => GpuType.Float3, 4 => GpuType.Float4,
            _ => throw new InvalidDataException("GPU Render Graph values have 1 to 4 components.")
        };
        private string Component(string source, int index) =>
            Width(_types[source]) == 1 ? source : Lane(source, index) ?? Emit(GpuOp.Component, GpuType.Float, [source], component: index);

        /// <summary>Converts between float widths: broadcast a scalar, drop lanes, or fill missing lanes.</summary>
        private string Coerce(string source, GpuType target, double fill = 0)
        {
            var from = _types[source];
            if (from == target) return source;
            if (from == GpuType.UInt) throw new InvalidDataException("In a GPU kernel the particle's Seed goes only to the Seed of a Random node.");
            var width = Width(target);
            if (width == 1) return Component(source, 0);
            var lanes = Enumerable.Range(0, width).Select(lane =>
                Width(from) == 1 ? source : lane < Width(from) ? Component(source, lane) : Scalar(fill)).ToArray();
            return Emit(GpuOp.Compose, target, lanes);
        }

        /// <summary>#225: Render Particle Custom of GPU particles. An attribute nothing writes is not stored and reads 0.</summary>
        private string Named(string name, GpuType type)
        {
            var attribute = declared?.FirstOrDefault(item => item.Id == name && RenderParticleCustomSchema.IsNamed(item.Id))
                ?? throw new InvalidDataException($"The Render Graph of '{renderer.Name}' reads the attribute '{name}', which the GPU Particle does not have (it has: " +
                    $"{string.Join(", ", (declared ?? []).Where(item => RenderParticleCustomSchema.IsNamed(item.Id)).Select(item => item.Id))}).");
            if (attribute.Type != type)
                throw new InvalidDataException($"The Render Graph of '{renderer.Name}' reads the attribute '{name}' as {type}, but it is {attribute.Type}." +
                    (RenderParticleCustomSchema.PortType(attribute.Type) is null ? " A Render Graph cannot read whole numbers." : " Choose it again."));
            return Stored(attribute);
        }

        private string Stored(AttributeDeclaration attribute)
        {
            var type = attribute.Type == GpuType.Bool ? GpuType.Float : attribute.Type;
            if (particle!.Attributes.All(item => item.Id != attribute.Id)) return Constant(type, new double[Width(type)]);
            if (points is not null) // floats already: the topology kernels turned them into numbers
            {
                var lanes = Enumerable.Range(0, Width(type)).Select(lane => Attribute(GpuRenderKernel.PointValue(points.Lane(attribute, lane)).Id, GpuType.Float)).ToArray();
                return lanes.Length == 1 ? lanes[0] : Emit(GpuOp.Compose, type, lanes);
            }
            return attribute.Type == GpuType.Bool
                ? Emit(GpuOp.Select, GpuType.Float, [Attribute(attribute.Id, GpuType.Bool), Scalar(1), Scalar(0)])
                : Attribute(attribute.Id, type);
        }

        /// <summary>One word of a model material's link (ModelParticleValues), among the named words of the particle.</summary>
        private string CustomWord(int slot)
        {
            foreach (var (id, place) in particle!.Named)
                if (slot - place.Word is var lane and >= 0 && lane < Width(place.Type))
                    return Component(Stored(particle!.Attributes.First(item => item.Id == id)), lane);
            return Scalar(0);
        }

        private string Uniform(string name) => Emit(GpuOp.ReadUniform, GpuType.Float4, uniform: name);
        private string _translating = renderer.Name; // the node whose values are being made
        private string Attribute(string name, GpuType type)
        {
            if (cpuParticles) RequireUploaded(name, _translating);
            return Emit(GpuOp.ReadAttribute, type, attribute: name);
        }

        /// <summary>Draw rows times (v, w): w = 1 transforms a point, w = 0 a vector.</summary>
        private string Draw(string value, double w)
        {
            var point = Emit(GpuOp.Compose, GpuType.Float4,
                [Component(value, 0), Component(value, 1), Component(value, 2), Scalar(w)]);
            return Emit(GpuOp.Compose, GpuType.Float3, Enumerable.Range(0, 3)
                .Select(row => Emit(GpuOp.Dot, GpuType.Float, [Uniform($"drawRow{row}"), point])).ToArray());
        }

        /// <summary>A value the runtime computes per CPU particle exactly as the CPU Render Graph evaluator does.</summary>
        private string CpuInput(string name, string source, int index, GpuType type)
        {
            CpuInputs[name] = (source, index, type);
            return Attribute(name, type);
        }

        private string ParticleInput(int index)
        {
            var attribute = RenderGraphContract.ParticleAttributes[index].Id;
            // #151 2b: CPU particles drawn by the GPU sprite path keep the CPU evaluator's inputs: the runtime uploads
            // the values it would pass (Seed = SplitMix64 of the ID, Normalized Age clamped with life 0 reading 0,
            // the normalized Orientation), so only the arithmetic precision changes.
            if (cpuParticles)
            {
                switch (attribute)
                {
                    case "seed": return CpuInput(CpuSpriteAttribute.Seed, "seed", 0, GpuType.Float);
                    case "id": return CpuInput(CpuSpriteAttribute.Id, "id", 0, GpuType.Float);
                    case "normalizedAge": return CpuInput(CpuSpriteAttribute.NormalizedAge, "normalizedAge", 0, GpuType.Float);
                    case "orientation": return CpuInput(CpuSpriteAttribute.Orientation, "orientation", 0, GpuType.Float4);
                    case "tangent":
                        throw new CpuSpriteFallbackException("Render Particle Tangent is computed with the draw matrix on the CPU path only.");
                }
            }
            // #128: a GPU ribbon point (GpuTopologyRender) in effect world; the rest are the CPU ribbon's defaults.
            if (ribbon)
                return attribute switch
                {
                    "position" or "localPosition" => Attribute("Position", GpuType.Float3),
                    "color" => Attribute("Color", GpuType.Float4),
                    "size" => Attribute("Size", GpuType.Float2),
                    "tangent" => Emit(GpuOp.ReadUniform, GpuType.Float3, uniform: GpuRenderKernel.RibbonTangentUniform),
                    "velocity" => Constant(GpuType.Float3, 0, 0, 0),
                    // #149: along the strip from its newest point: Age = distance from it, Life = the strip's length,
                    // Normalized Age = 0 at the newest point .. 1 at the oldest (width / color over length).
                    "age" => Attribute("Age", GpuType.Float),
                    "life" => Attribute("Lifetime", GpuType.Float),
                    "normalizedAge" => Emit(GpuOp.Div, GpuType.Float, [Attribute("Age", GpuType.Float), Attribute("Lifetime", GpuType.Float)]),
                    "rotation" => Scalar(0),
                    "orientation" => Constant(GpuType.Float4, 0, 0, 0, 1),
                    _ => throw new InvalidDataException($"Render Particle '{attribute}' is not available on a GPU ribbon point ('{renderer.Name}').")
                };
            if (topology)
                return attribute switch
                {
                    "position" or "localPosition" => Attribute("Position", GpuType.Float3),
                    "color" => Attribute("Color", GpuType.Float4),
                    "age" => Attribute("Age", GpuType.Float), // #98
                    "life" => Attribute("Lifetime", GpuType.Float),
                    "normalizedAge" => Emit(GpuOp.Div, GpuType.Float, [Attribute("Age", GpuType.Float), Attribute("Lifetime", GpuType.Float)]),
                    _ => throw new InvalidDataException($"Topology Point '{attribute}' is not available on GPU particles ('{renderer.Name}').")
                };
            return attribute switch
            {
                "position" => Draw(Attribute("Position", GpuType.Float3), 1),
                "localPosition" => Attribute("Position", GpuType.Float3),
                "velocity" => Draw(Attribute("Velocity", GpuType.Float3), 0),
                "color" => Attribute("Color", GpuType.Float4),
                "size" => Emit(GpuOp.Mul, GpuType.Float2, [Attribute("Size", GpuType.Float2),
                    Emit(GpuOp.ReadUniform, GpuType.Float, uniform: "sizeScale")]),
                "age" => Attribute("Age", GpuType.Float),
                "life" => Attribute("Lifetime", GpuType.Float),
                "normalizedAge" => Emit(GpuOp.Div, GpuType.Float, [Attribute("Age", GpuType.Float), Attribute("Lifetime", GpuType.Float)]),
                // #213: the particle's random value, the CPU's Render Particle Seed for the same particle.
                "seed" => Emit(GpuOp.Random, GpuType.Float, [Attribute("Seed", GpuType.UInt),
                    Constant(GpuType.UInt, LiberaFx.Converter.Gpu.GpuRandom.ParticleSample)]),
                // #127: Rotation is the built-in roll; Orientation is the custom Float4 attribute "Orientation" when the
                // program declares it (normalized; a zero quaternion reads identity), else the identity.
                "rotation" => Attribute("Rotation", GpuType.Float),
                "orientation" => Orientation(),
                "tangent" => throw new InvalidDataException(
                    $"Render Particle Tangent is only available in a ribbon's Render Graph ('{renderer.Name}')."),
                "id" => Emit(GpuOp.ReadUniform, GpuType.Float, uniform: GpuBirthNumber.Uniform), // #562: ReadsId makes Spawn store it
                _ => throw new InvalidDataException($"Render Particle '{attribute}' is not available on GPU particles.")
            };
        }

        /// <summary>
        /// #151 2b: the CPU VM's F-Curve (evaluateCurve) unrolled per segment: Constant, Linear or cubic Hermite in
        /// t = (x - left) / span, the same expression order; x at or before the first key reads its value, x at or after the
        /// last key the last value, else the segment with left &lt; x &lt;= right.
        /// </summary>
        /// <summary>#270: an F-Curve table lookup at <paramref name="x"/> (one CurveLut instruction).</summary>
        private string CurveTable(GpuCurveTable table, string x)
        {
            var id = NextId();
            _emitted = true;
            _nodes.Add(new GpuNode { Id = id, Op = GpuOp.FCurve, Type = GpuType.Float, Inputs = [x], CurveTable = table, Owner = _owner });
            _types[id] = GpuType.Float;
            return id;
        }

        private string CurveFromKeys(IReadOnlyList<FCurveKey> keys, string x)
        {
            if (keys.Count == 0) return Scalar(0);
            var result = Scalar(keys[^1].Value);
            for (var index = keys.Count - 2; index >= 0; --index)
            {
                var left = keys[index];
                var right = keys[index + 1];
                var span = right.TimeSeconds - left.TimeSeconds;
                var t = Emit(GpuOp.Div, GpuType.Float, [Emit(GpuOp.Sub, GpuType.Float, [x, Scalar(left.TimeSeconds)]), Scalar(span)]);
                string Mul(params string[] items) => items.Skip(1).Aggregate(items[0], (a, b) => Emit(GpuOp.Mul, GpuType.Float, [a, b]));
                string Add(string a, string b) => Emit(GpuOp.Add, GpuType.Float, [a, b]);
                string Sub(string a, string b) => Emit(GpuOp.Sub, GpuType.Float, [a, b]);
                string segment;
                switch (left.Interpolation)
                {
                    case CurveInterpolation.Constant:
                        segment = Scalar(left.Value);
                        break;
                    case CurveInterpolation.Linear:
                        segment = Add(Scalar(left.Value), Mul(Scalar(right.Value - left.Value), t));
                        break;
                    default:
                    {
                        var t2 = Mul(t, t);
                        var t3 = Mul(t2, t);
                        var h00 = Add(Sub(Mul(Scalar(2), t3), Mul(Scalar(3), t2)), Scalar(1));
                        var h10 = Add(Sub(t3, Mul(Scalar(2), t2)), t);
                        var h01 = Add(Mul(Scalar(-2), t3), Mul(Scalar(3), t2));
                        var h11 = Sub(t3, t2);
                        segment = Add(Add(Add(Mul(h00, Scalar(left.Value)), Mul(h10, Scalar(span), Scalar(left.OutSlope))),
                            Mul(h01, Scalar(right.Value))), Mul(h11, Scalar(span), Scalar(right.InSlope)));
                        break;
                    }
                }
                result = index == keys.Count - 2
                    ? Emit(GpuOp.Select, GpuType.Float, [Emit(GpuOp.LessThan, GpuType.Bool, [x, Scalar(right.TimeSeconds)]), segment, result])
                    : Emit(GpuOp.Select, GpuType.Float, [Emit(GpuOp.GreaterThan, GpuType.Bool, [x, Scalar(right.TimeSeconds)]), result, segment]);
            }
            return Emit(GpuOp.Select, GpuType.Float, [Emit(GpuOp.GreaterThan, GpuType.Bool, [x, Scalar(keys[0].TimeSeconds)]), result,
                Scalar(keys[0].Value)]);
        }

        /// <summary>The particle's unit quaternion: the declared Orientation attribute, normalized, or the identity.</summary>
        private string Orientation()
        {
            var identity = Constant(GpuType.Float4, 0, 0, 0, 1);
            if (particle?.Attributes.FirstOrDefault(item => item.Id == GpuOrientation.Attribute) is not { } declared) return identity;
            if (declared.Type != GpuType.Float4)
                throw new InvalidDataException($"The GPU attribute '{GpuOrientation.Attribute}' must be Float4 (a quaternion x, y, z, w).");
            var value = Attribute(GpuOrientation.Attribute, GpuType.Float4);
            var length = Emit(GpuOp.Length, GpuType.Float, [value]);
            return Emit(GpuOp.Select, GpuType.Float4, [Emit(GpuOp.GreaterThan, GpuType.Bool, [length, Scalar(1e-12)]),
                Emit(GpuOp.Div, GpuType.Float4, [value, length]), identity]);
        }

        /// <summary>The nodes, each after those it reads.</summary>
        private List<GraphNodeSnapshot> Order(GraphSnapshot graph, out Dictionary<Guid, List<GraphConnectionSnapshot>> incoming)
        {
            var byId = graph.Nodes.ToDictionary(node => node.Id);
            var read = graph.Connections.ToLookup(edge => edge.SourceNodeId, edge => edge.SourcePortId ?? "");
            foreach (var node in graph.Nodes) _read[node.Id] = read[node.Id].Distinct(StringComparer.Ordinal).ToArray();
            incoming = graph.Nodes.ToDictionary(node => node.Id, _ => new List<GraphConnectionSnapshot>());
            var consumers = graph.Nodes.ToDictionary(node => node.Id, _ => new List<Guid>());
            foreach (var edge in graph.Connections)
            {
                if (!byId.ContainsKey(edge.SourceNodeId) || !byId.ContainsKey(edge.TargetNodeId))
                    throw new InvalidDataException("A GPU Render Graph connection references a missing node.");
                incoming[edge.TargetNodeId].Add(edge);
                consumers[edge.SourceNodeId].Add(edge.TargetNodeId);
            }
            var pending = incoming.ToDictionary(item => item.Key, item => item.Value.Count);
            var ready = new Queue<Guid>(graph.Nodes.Where(node => pending[node.Id] == 0).Select(node => node.Id));
            var order = new List<GraphNodeSnapshot>();
            while (ready.Count > 0)
            {
                var id = ready.Dequeue();
                order.Add(byId[id]);
                foreach (var next in consumers[id])
                    if (--pending[next] == 0) ready.Enqueue(next);
            }
            if (order.Count != graph.Nodes.Count)
                throw new InvalidDataException($"The Render Graph of '{renderer.Name}' contains a cycle.");
            return order;
        }

        private static void Translate(Translation translation, GraphNodeDefinition definition)
        {
            try { TranslateNode(translation, definition); }
            catch (InvalidDataException error)
            {
                NodeAvailability.Mark(error, translation.Node.Id);
                throw;
            }
        }

        private static void TranslateNode(Translation translation, GraphNodeDefinition definition)
        {
            if (Translations.TryGetValue(translation.Name, out var translate)) translate(translation);
            else if (GraphEnumBranchSchema.TryGetValueDefinition(definition.Kind, out _)) EnumValue(translation);
            else if (GraphEnumBranchSchema.TryGetSelector(definition.Kind, out _, out _, out var cases)) EnumSelect(translation, cases);
            else if (PackNodes.Link(definition) is { } link) PackOperator(translation, definition, link);
            else if (PackNodes.Unlinked(definition) is { } gone) throw new InvalidDataException($"'{translation.Node.Name}': {gone}");
            else throw translation.Missing();
        }

        public KernelGraph Build(RenderGraphCompilation.LoweredGraph lowered)
        {
            try { return BuildRender(lowered); }
            catch (InvalidDataException error) when (Converter.Language.CodeText.Where(renderer.ChildGraph, error) is { Length: > 0 } where) { throw new InvalidDataException(where + error.Message, error); }
        }

        private KernelGraph BuildRender(RenderGraphCompilation.LoweredGraph lowered)
        {
            var graph = lowered.Graph;
            var inputs = lowered.Inputs.ToDictionary(input => input.NodeId);
            var outputs = lowered.Outputs.ToDictionary(output => output.NodeId);
            var values = new Dictionary<(Guid, string), string>();
            var order = Order(graph, out var incoming);

            var writes = new List<AttributeWrite>();
            foreach (var node in order)
            {
                Own(node, values, () => Make(this, writes));
                if (GpuIr.Watch is { } watch) watch.Translated(_owner!, _nodes, Alone(node, incoming[node.Id], values, alone => Make(alone, [])));
                void Make(GpuRenderKernelBuilder builder, List<AttributeWrite> outer) =>
                    builder.Make(node, inputs, outputs, incoming[node.Id], ReferenceEquals(builder, this) ? values : new(values), outer);
            }
            return new KernelGraph { Id = renderer.Id.ToString("D"), Stage = KernelStage.Render, Nodes = _nodes, Writes = writes, Declared = _declared };
        }

        private void Make(GraphNodeSnapshot node, Dictionary<Guid, RenderGraphInputBinding> inputs, Dictionary<Guid, RenderGraphOutputBinding> outputs,
            IReadOnlyList<GraphConnectionSnapshot> incoming, Dictionary<(Guid, string), string> values, List<AttributeWrite> writes)
        {
            var definition = GraphNodeDefinition.ByKind[node.Kind];
            var translation = new Translation(this, definition, node, PortType(node.PortType, node.Name), incoming, values);
            _translating = node.Name;

            if (inputs.TryGetValue(node.Id, out var binding))
            {
                translation.Output(binding.Source switch
                {
                    RenderGraphInputSource.Particle => ParticleInput(binding.Index),
                    RenderGraphInputSource.ParticleCustom when ribbon => Named(binding.Attribute ?? "", binding.Type),
                    RenderGraphInputSource.ParticleCustom when topology => binding.Index < GpuRenderKernel.MaximumTopologyInputs
                        ? Emit(GpuOp.ReadUniform, GpuType.Float, uniform: $"topologyInput{binding.Index}")
                        : throw new InvalidDataException($"Custom Topology '{renderer.Name}' uses more than {GpuRenderKernel.MaximumTopologyInputs} point inputs."),
                    RenderGraphInputSource.ParticleCustom when cpuParticles =>
                        CpuInput(CpuSpriteAttribute.Custom(binding.Index), "custom", binding.Index, GpuType.Float),
                    RenderGraphInputSource.ParticleCustom => binding.Attribute is { } name ? Named(name, binding.Type) : CustomWord(binding.Index),
                    RenderGraphInputSource.ViewRow => Uniform($"viewRow{binding.Index}"),
                    RenderGraphInputSource.DrawRow => Uniform($"drawRow{binding.Index}"),
                    RenderGraphInputSource.ViewProjection => Uniform("viewProjection"),
                    RenderGraphInputSource.Clock => Emit(GpuOp.ReadUniform, GpuType.Float, uniform: $"clock{binding.Index}"), // #562
                    _ => throw new InvalidDataException("Unknown Render Graph input.")
                });
                return;
            }
            if (outputs.TryGetValue(node.Id, out var slot))
            {
                var target = Vector(slot.Width);
                var value = translation.Source(null) is { } connected ? Coerce(connected, target)
                    : Constant(target, Default(definition, node, "value", slot.Width));
                writes.Add(new AttributeWrite($"w{writes.Count}", GpuRenderKernel.OutputPrefix + slot.Offset, value) { Owner = _owner });
                _emitted = true;
                return;
            }
            // Which nodes reach this point is decided by the definitions (places.gpuRender, #121) before
            // lowering; NodeAvailabilityTests check that every such node has a translation.
            Translate(translation, definition);
        }

        /// <summary>#395: what <paramref name="make"/> makes is of this node. One that makes nothing passes a value on as it is, or gives none.</summary>
        private void Own(GraphNodeSnapshot node, Dictionary<(Guid, string), string> values, Action make)
        {
            _declared.Add(_owner = new(node.Id.ToString("D"), renderer.Id.ToString("D")));
            _emitted = false;
            make();
            if (!_emitted) _owner.Lowered = values.Keys.Any(key => key.Item1 == node.Id) ? IrNodeState.Place : IrNodeState.Unread;
        }

        /// <summary>For the account of the tests: the operators of one node that sees nothing of the others but their types and plain numbers.</summary>
        private IReadOnlyList<GpuNode> Alone(GraphNodeSnapshot node, IReadOnlyList<GraphConnectionSnapshot> incoming, Dictionary<(Guid, string), string> values, Action<GpuRenderKernelBuilder> make)
        {
            var alone = new GpuRenderKernelBuilder(renderer, topology, particle, ribbon, cpuParticles, declared, kernelPrefix, points) { _first = 50_000 };
            alone._read[node.Id] = _read[node.Id];
            foreach (var id in incoming.SelectMany(edge => values.Where(value => value.Key.Item1 == edge.SourceNodeId)).Select(value => value.Value).Distinct())
            {
                alone._types[id] = _types[id];
                alone._nodes.Add(_nodes.Find(item => item.Id == id) is { Op: GpuOp.Constant } number ? number with { Owner = null, AlsoFor = null }
                    : new() { Id = id, Op = GpuOp.ReadUniform, Type = _types[id] });
            }
            alone.Own(node, values, () => make(alone));
            return [.. alone._nodes.Where(item => item.Owner is not null)];
        }

        private static GpuType PortType(string portType, string node) => portType switch
        {
            "Float" or "Bool" or "Int32" => GpuType.Float,
            "FloatX2" => GpuType.Float2,
            "FloatX3" => GpuType.Float3,
            "FloatX4" or "Color" or "Location" => GpuType.Float4, // #562: a Location only in a kernel, whose nodes read it
            _ when GraphEnumBranchSchema.IsEnumPort(portType) => GpuType.Float, // #360: the value's number
            _ => throw new InvalidDataException($"'{node}' uses {portType}, which a GPU Render Graph cannot evaluate.")
        };

        /// <summary>The unconnected value of an input: the node's parameter with the port's id, else the definition default.</summary>
        private static double[] Default(GraphNodeDefinition definition, GraphNodeSnapshot node, string port, int width)
        {
            var parameter = definition.Parameters.FirstOrDefault(item => item.Id == port);
            var value = node.Parameters?.FirstOrDefault(item => item.Id == port)?.Value ?? parameter?.DefaultValue;
            double[] numbers = value switch
            {
                { ValueKind: JsonValueKind.Number } number => [number.GetDouble()],
                { ValueKind: JsonValueKind.True } => [1],
                { ValueKind: JsonValueKind.False } => [0],
                { ValueKind: JsonValueKind.Array } array => array.EnumerateArray().Select(item => item.GetDouble()).ToArray(),
                _ => new double[width]
            };
            if (numbers.Any(number => !double.IsFinite(number) || !float.IsFinite((float)number)))
                throw new InvalidDataException($"'{node.Name}' has a non-finite value for '{port}'.");
            return Enumerable.Range(0, width).Select(lane => numbers.Length == 1 ? numbers[0] : lane < numbers.Length ? numbers[lane] : 0).ToArray();
        }
    }
}
