using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Gpu;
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
    public const string FlowIdParameter = "flowId";

    public static GraphNodeKind SpriteRendererKind => GraphNodeDefinition.All.Single(item =>
        item.Namespace == "LiberaFx" && item.TypeName == SpriteRendererName).Kind;


    public static GraphNodeKind ModelRendererKind => GraphNodeDefinition.All.Single(item =>
        item.Namespace == "LiberaFx" && item.TypeName == ModelRendererName).Kind;

    public static GraphNodeKind MetaballRendererKind => GraphNodeDefinition.All.Single(item =>
        item.Namespace == "LiberaFx" && item.TypeName == MetaballRendererName).Kind;

    public static GraphNodeKind DecalRendererKind => GraphNodeDefinition.All.Single(item =>
        item.Namespace == "LiberaFx" && item.TypeName == DecalRendererName).Kind;

    /// <summary>Renderer node kind for a render step, from its renderer type (Sprite, Model, Metaball or Decal).</summary>
    public static GraphNodeKind RendererKind(GpuEditorState state, string flowId) =>
        state.RendererSettings.GetValueOrDefault(flowId)?.Renderer switch
        {
            GpuSpriteRenderer.Model => ModelRendererKind,
            GpuSpriteRenderer.Metaball => MetaballRendererKind,
            GpuSpriteRenderer.Decal => DecalRendererKind,
            _ => SpriteRendererKind
        };

    /// <summary>A GPU particle renderer drawn per particle (a flow step); not the GPU Ribbon Renderer, which draws a topology.</summary>
    public static bool IsRenderer(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.RendererTarget == "Gpu" && !RibbonRendererSchema.Is(kind);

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
    /// A renderer whose type changed (Sprite / Model) is retargeted with its graph.
    /// </summary>
    public static GraphSnapshot Synchronize(GraphSnapshot? child, GpuEditorState state, Guid owner)
    {
        child ??= new GraphSnapshot([], []);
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
            if (IsRenderer(node.Kind) && RendererKind(state, FlowId(node)!) is var kind && kind != node.Kind)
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
        // #127: custom attributes (Orientation) are read at their offsets in the lowered program's layout, the one
        // the engines allocate (constraints and goals add hidden attributes).
        // A program the lowering rejects fails its own compile with a better message; read the declarations then.
        IReadOnlyList<AttributeDeclaration> attributes;
        try { attributes = GpuCompiler.Lower(state.Program).Attributes; }
        catch (Exception exception) when (exception is InvalidOperationException or InvalidDataException or GpuValidationException
            or ArgumentException or NullReferenceException)
        { attributes = state.Program.Attributes; }
        var kernel = new GpuRenderKernelBuilder(renderer, attributes: attributes).Build(lowered);
        var compiled = GpuRenderKernel.Compile(kernel, attributes);
        return new GpuRenderProgram(Convert.ToBase64String(compiled.SerializeLittleEndian()), lowered.Stride,
            lowered.Outputs.Select(output => new GpuRenderOutput(output.Id, output.Offset, output.Width, output.Space.ToString())).ToArray());
    }

    /// <summary>
    /// Compiles a Custom Topology's lowered rule graph (custom-topology-plan) for the GPU topology
    /// kernel: the same Render-stage register packet, but its custom inputs are the topology inputs
    /// (index, count, nearest point, ...) the kernel computes per point, and positions stay in
    /// simulation space like the topology's points.
    /// </summary>
    public static GpuRenderProgram CompileTopology(GraphNodeSnapshot custom, RenderGraphCompilation.LoweredGraph lowered,
        IReadOnlyList<AttributeDeclaration> attributes)
    {
        RequireGpuUsable(custom);
        var kernel = new GpuRenderKernelBuilder(custom, topology: true).Build(lowered);
        var compiled = GpuRenderKernel.Compile(kernel, attributes, topology: true);
        return new GpuRenderProgram(Convert.ToBase64String(compiled.SerializeLittleEndian()), lowered.Stride,
            lowered.Outputs.Select(output => new GpuRenderOutput(output.Id, output.Offset, output.Width, output.Space.ToString())).ToArray());
    }

    /// <summary>
    /// #128: a Ribbon renderer of GPU particles with its own Render Graph. The Ribbon contract (Position, Width = Size X,
    /// Color, Normal) is evaluated per built strip point by GpuTopologyRender: a point is a particle with Position, Size
    /// (width, width) and Color in effect world, Tangent its strip direction (render uniform 24), the identity draw rows
    /// and the frame's view. Every node must be usable in a GPU Render Graph (also for a CPU card whose ◆ topology is
    /// built by GPU particles).
    /// </summary>
    public static GpuRenderProgram CompileRibbon(GraphNodeSnapshot ribbon)
    {
        if (ribbon.ChildGraph is { } child &&
            NodeAvailability.Problems(child, NodePlace.GpuRender, [ribbon.Id]).FirstOrDefault() is { } problem)
            throw NodeAvailability.NodeError(
                $"Ribbon renderer '{ribbon.Name}' draws GPU particles: {NodeAvailability.Describe(problem)} Node {problem.Node.Id:D}.",
                problem.Node.Id, problem.Path);
        var lowered = RenderGraphCompilation.Lower(ribbon, requireUsable: false);
        if (lowered.Stride != GpuRenderKernel.RibbonStride || GpuRenderKernel.RibbonOutputs.Any(slot =>
                lowered.Outputs.SingleOrDefault(output => output.Id == slot.Id) is not { } output || output.Offset != slot.Offset || output.Width != slot.Width))
            throw new InvalidDataException($"Ribbon renderer '{ribbon.Name}': the Ribbon output row does not match the GPU ribbon layout.");
        var kernel = new GpuRenderKernelBuilder(ribbon, ribbon: true).Build(lowered);
        var compiled = GpuRenderKernel.Compile(kernel, ParticleAbi.Attributes, ribbon: true);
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

    private sealed class GpuRenderKernelBuilder(GraphNodeSnapshot renderer, bool topology = false,
        IReadOnlyList<AttributeDeclaration>? attributes = null, bool ribbon = false, bool cpuParticles = false)
    {
        /// <summary>#151 2b: the CPU-only values a CPU-particle program reads (attribute name, source, index, type).</summary>
        public SortedDictionary<string, (string Source, int Index, GpuType Type)> CpuInputs { get; } = new(StringComparer.Ordinal);
        private readonly List<GpuNode> _nodes = [];
        private readonly Dictionary<string, GpuType> _types = new(StringComparer.Ordinal);
        private readonly Dictionary<string, string> _shared = new(StringComparer.Ordinal);

        private string Emit(GpuOp op, GpuType type, IReadOnlyList<string>? inputs = null, IReadOnlyList<double>? value = null,
            string? attribute = null, string? uniform = null, int? component = null)
        {
            var key = $"{op}|{type}|{string.Join(",", inputs ?? [])}|{string.Join(",", value ?? [])}|{attribute}|{uniform}|{component}";
            if (_shared.TryGetValue(key, out var existing)) return existing;
            var id = $"r{_nodes.Count:D5}";
            _nodes.Add(new GpuNode
            {
                Id = id, Op = op, Type = type, Inputs = [.. inputs ?? []], Value = [.. value ?? []],
                Attribute = attribute, Uniform = uniform, ComponentIndex = component
            });
            _types[id] = type;
            _shared[key] = id;
            return id;
        }

        private string Constant(GpuType type, params double[] values) => Emit(GpuOp.Constant, type, value: values);
        private string Scalar(double value) => Constant(GpuType.Float, value);
        private static int Width(GpuType type) => ParticleAbi.FloatComponentCount(type);
        private static GpuType Vector(int width) => width switch
        {
            1 => GpuType.Float, 2 => GpuType.Float2, 3 => GpuType.Float3, 4 => GpuType.Float4,
            _ => throw new InvalidDataException("GPU Render Graph values have 1 to 4 components.")
        };
        private string Component(string source, int index) =>
            Width(_types[source]) == 1 ? source : Emit(GpuOp.Component, GpuType.Float, [source], component: index);

        /// <summary>Converts between float widths: broadcast a scalar, drop lanes, or fill missing lanes.</summary>
        private string Coerce(string source, GpuType target, double fill = 0)
        {
            var from = _types[source];
            if (from == target) return source;
            var width = Width(target);
            if (width == 1) return Component(source, 0);
            var lanes = Enumerable.Range(0, width).Select(lane =>
                Width(from) == 1 ? source : lane < Width(from) ? Component(source, lane) : Scalar(fill)).ToArray();
            return Emit(GpuOp.Compose, target, lanes);
        }

        private string Uniform(string name) => Emit(GpuOp.ReadUniform, GpuType.Float4, uniform: name);
        private string Attribute(string name, GpuType type) => Emit(GpuOp.ReadAttribute, type, attribute: name);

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
                "id" => throw new InvalidDataException(
                    $"Render Particle ID is not available on GPU particles ('{renderer.Name}'). Use Seed for a stable per-particle value."),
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
            var id = $"r{_nodes.Count:D5}";
            _nodes.Add(new GpuNode { Id = id, Op = GpuOp.FCurve, Type = GpuType.Float, Inputs = [x], CurveTable = table });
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
            if (attributes?.FirstOrDefault(item => item.Id == GpuOrientation.Attribute) is not { } declared) return identity;
            if (declared.Type != GpuType.Float4)
                throw new InvalidDataException($"The GPU attribute '{GpuOrientation.Attribute}' must be Float4 (a quaternion x, y, z, w).");
            var value = Attribute(GpuOrientation.Attribute, GpuType.Float4);
            var length = Emit(GpuOp.Length, GpuType.Float, [value]);
            return Emit(GpuOp.Select, GpuType.Float4, [Emit(GpuOp.GreaterThan, GpuType.Bool, [length, Scalar(1e-12)]),
                Emit(GpuOp.Div, GpuType.Float4, [value, length]), identity]);
        }

        public KernelGraph Build(RenderGraphCompilation.LoweredGraph lowered)
        {
            var graph = lowered.Graph;
            var definitions = GraphNodeDefinition.All.ToDictionary(item => item.Kind);
            var byId = graph.Nodes.ToDictionary(node => node.Id);
            var inputs = lowered.Inputs.ToDictionary(input => input.NodeId);
            var outputs = lowered.Outputs.ToDictionary(output => output.NodeId);
            var values = new Dictionary<(Guid, string), string>();
            var incoming = graph.Nodes.ToDictionary(node => node.Id, _ => new List<GraphConnectionSnapshot>());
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

            var writes = new List<AttributeWrite>();
            foreach (var node in order)
            {
                var definition = definitions[node.Kind];
                var name = definition.Namespace == "LiberaFx" ? definition.TypeName : definition.QualifiedName;
                var type = PortType(node.PortType, node.Name);
                string? Source(string? port)
                {
                    var matches = incoming[node.Id].Where(edge => edge.TargetPortId == port).ToArray();
                    if (matches.Length > 1)
                        throw new InvalidDataException($"'{node.Name}' has multiple connections to one input.");
                    if (matches.Length == 0) return null;
                    var edge = matches[0];
                    if (values.TryGetValue((edge.SourceNodeId, edge.SourcePortId ?? ""), out var value) ||
                        edge.SourcePortId is null && values.TryGetValue((edge.SourceNodeId, ""), out value))
                        return value;
                    throw new InvalidDataException($"'{node.Name}' reads an output that is not available on the GPU.");
                }
                string Input(string port, GpuType expected)
                {
                    if (Source(port) is { } source) return Coerce(source, expected);
                    return Constant(expected, Default(definition, node, port, Width(expected)));
                }
                void Output(string value, string? port = null)
                {
                    values[(node.Id, port ?? "")] = value;
                    if (port is null)
                        foreach (var output in definition.OutputPorts ?? [])
                            values[(node.Id, output.Id)] = value;
                }
                string Unary(GpuOp op) => Emit(op, type, [Input("a", type)]);
                string Binary(GpuOp op) => Emit(op, type, [Input("a", type), Input("b", type)]);

                if (inputs.TryGetValue(node.Id, out var binding))
                {
                    Output(binding.Source switch
                    {
                        RenderGraphInputSource.Particle => ParticleInput(binding.Index),
                        RenderGraphInputSource.ParticleCustom when ribbon =>
                            throw new InvalidDataException($"A GPU ribbon point has no custom slots ('{renderer.Name}')."),
                        RenderGraphInputSource.ParticleCustom when topology => binding.Index < GpuRenderKernel.MaximumTopologyInputs
                            ? Emit(GpuOp.ReadUniform, GpuType.Float, uniform: $"topologyInput{binding.Index}")
                            : throw new InvalidDataException($"Custom Topology '{renderer.Name}' uses more than {GpuRenderKernel.MaximumTopologyInputs} point inputs."),
                        RenderGraphInputSource.ParticleCustom when cpuParticles =>
                            CpuInput(CpuSpriteAttribute.Custom(binding.Index), "custom", binding.Index, GpuType.Float),
                        RenderGraphInputSource.ParticleCustom => binding.Index is >= 0 and <= 2
                            ? Attribute($"Custom{binding.Index}", GpuType.Float)
                            : throw new InvalidDataException("GPU particles expose Render Particle Custom slots 0 to 2 (Custom0-2)."),
                        RenderGraphInputSource.ViewRow => Uniform($"viewRow{binding.Index}"),
                        RenderGraphInputSource.DrawRow => Uniform($"drawRow{binding.Index}"),
                        RenderGraphInputSource.ViewProjection => Uniform("viewProjection"),
                        _ => throw new InvalidDataException("Unknown Render Graph input.")
                    });
                    continue;
                }
                if (outputs.TryGetValue(node.Id, out var slot))
                {
                    var target = Vector(slot.Width);
                    var value = Source(null) is { } connected ? Coerce(connected, target)
                        : Constant(target, Default(definition, node, "value", slot.Width));
                    writes.Add(new AttributeWrite($"w{writes.Count}", GpuRenderKernel.OutputPrefix + slot.Offset, value));
                    continue;
                }
                switch (name)
                {
                    case "Float" or "FloatX2" or "FloatX3" or "FloatX4" or "Color":
                        Output(Source(null) is { } passthrough ? Coerce(passthrough, type) : Constant(type, Default(definition, node, "value", Width(type))));
                        break;
                    case "Add" or "AddVector2" or "AddVector3" or "AddVector4": Output(Binary(GpuOp.Add)); break;
                    case "Subtract" or "SubtractVector2" or "SubtractVector3" or "SubtractVector4": Output(Binary(GpuOp.Sub)); break;
                    case "Multiply" or "MultiplyVector2" or "MultiplyVector3" or "MultiplyVector4": Output(Binary(GpuOp.Mul)); break;
                    case "Divide" or "DivideVector2" or "DivideVector3" or "DivideVector4": Output(Binary(GpuOp.Div)); break;
                    case "Min" or "MinVector2" or "MinVector3" or "MinVector4": Output(Binary(GpuOp.Min)); break;
                    case "Max" or "MaxVector2" or "MaxVector3" or "MaxVector4": Output(Binary(GpuOp.Max)); break;
                    case "Pow": Output(Binary(GpuOp.Pow)); break;
                    case "Modulo": Output(Binary(GpuOp.Mod)); break;
                    case "Sin": Output(Unary(GpuOp.Sin)); break;
                    case "Cos": Output(Unary(GpuOp.Cos)); break;
                    case "Tan": Output(Emit(GpuOp.Div, type, [Unary(GpuOp.Sin), Unary(GpuOp.Cos)])); break;
                    // #144 Fast math: the FSin family, GPU opcodes 70-76 (LiberaMath.lsl LiberaMathF*).
                    case "FSin": Output(Unary(GpuOp.FSin)); break;
                    case "FCos": Output(Unary(GpuOp.FCos)); break;
                    case "FTan": Output(Unary(GpuOp.FTan)); break;
                    case "FExp": Output(Unary(GpuOp.FExp)); break;
                    case "FLog": Output(Unary(GpuOp.FLog)); break;
                    case "FAtan2": Output(Emit(GpuOp.FAtan2, type, [Input("a", type), Input("b", type)])); break;
                    case "FPow": Output(Binary(GpuOp.FPow)); break;
                    case "Abs" or "AbsVector2" or "AbsVector3" or "AbsVector4": Output(Unary(GpuOp.Abs)); break;
                    case "Ceil": Output(Unary(GpuOp.Ceil)); break;
                    case "Truncate":
                        {
                            var value = Input("a", type);
                            Output(Emit(GpuOp.Select, type, [Emit(GpuOp.GreaterThan, GpuType.Bool, [value, Scalar(0)]),
                                Emit(GpuOp.Floor, type, [value]), Emit(GpuOp.Ceil, type, [value])]));
                            break;
                        }
                    case "Round": Output(Unary(GpuOp.Round)); break;
                    case "Fraction": Output(Unary(GpuOp.Frac)); break;
                    case "Sign": Output(Unary(GpuOp.Sign)); break;
                    case "Sqrt": Output(Unary(GpuOp.Sqrt)); break;
                    case "Exp": Output(Unary(GpuOp.Exp)); break;
                    case "Log": Output(Unary(GpuOp.Log)); break;
                    case "Saturate": Output(Unary(GpuOp.Saturate)); break;
                    case "Smoothstep": Output(Emit(GpuOp.Smoothstep, type, [Input("b", type), Input("c", type), Input("a", type)])); break;
                    case "InverseLerp":
                        {
                            var start = Input("b", type);
                            Output(Emit(GpuOp.Div, type, [Emit(GpuOp.Sub, type, [Input("a", type), start]),
                                Emit(GpuOp.Sub, type, [Input("c", type), start])]));
                            break;
                        }
                    case "Step":
                        Output(Emit(GpuOp.Select, type, [Emit(GpuOp.LessThan, GpuType.Bool, [Input("a", type), Input("b", type)]),
                            Scalar(0), Scalar(1)]));
                        break;
                    case "Ease":
                        Output(Emit(GpuOp.Ease, GpuType.Float, [Input("t", GpuType.Float),
                            Scalar(Default(definition, node, "type", 1)[0])]));
                        break;
                    case "Exp2": Output(Emit(GpuOp.Pow, type, [Constant(type, Enumerable.Repeat(2d, Width(type)).ToArray()), Input("a", type)])); break;
                    case "Log10": Output(Emit(GpuOp.Mul, type, [Unary(GpuOp.Log), Scalar(1 / Math.Log(10))])); break;
                    case "DegToRad": Output(Emit(GpuOp.Mul, type, [Input("a", type), Scalar(Math.PI / 180)])); break;
                    case "RadToDeg": Output(Emit(GpuOp.Mul, type, [Input("a", type), Scalar(180 / Math.PI)])); break;
                    case "PI": Output(Scalar(Math.PI)); break;
                    case "TwoPI": Output(Scalar(2 * Math.PI)); break;
                    // #151 2b: a CPU sprite's F-Curve reads what the CPU VM reads: the same table (#270, one CurveLut
                    // instruction with the same lookup), or with the table off its keys (LbVfxRuntimeValueInternal.h
                    // evaluateCurve), in float.
                    case "FloatFCurve" when cpuParticles:
                    {
                        if (node.Curve is null) throw new InvalidDataException($"Node '{node.Name}' has no F-Curve data.");
                        var time = Source("time") is { } source ? Coerce(source, GpuType.Float) : Scalar(0);
                        var settings = CurveLutSettings.Current.For(node);
                        Output(settings.Enabled ? CurveTable(FCurveLut.Bake(node.Curve, settings.Samples, settings.Bits), time)
                            : CurveFromKeys(FCurve.ExpandWeightedCurves(node.Curve.Keys), time));
                        break;
                    }
                        break;
                    // #151 2b: the CPU Render Graph evaluator updates at time 0; CPU particles on the GPU path read the same.
                    case "Time" when cpuParticles: Output(Scalar(0)); break;
                    case "Time": Output(Emit(GpuOp.ReadUniform, GpuType.Float, uniform: "time")); break;
                    // #109: the same tier select as GPU programs, on the render-graph qualityTier uniform (slot 22).
                    case "Scalability" or "QualityTier" or "FinishState" when topology:
                        throw new InvalidDataException($"'{node.Name}' is not available in a GPU Custom Topology ('{renderer.Name}').");
                    case "Scalability":
                        Output(Emit(GpuOp.Scalability, GpuType.Float, value: new[] { "low", "medium", "high", "ultra", "cinematic" }
                            .Select(tier => Default(definition, node, tier, 1)[0]).ToArray()));
                        break;
                    case "FinishState": // #290
                        foreach (var (port, uniform) in GpuFinishUniforms.Ports)
                            Output(Emit(GpuOp.ReadUniform, GpuType.Float, uniform: uniform), port);
                        break;
                    case "QualityTier": Output(Emit(GpuOp.ReadUniform, GpuType.Float, uniform: GpuScalabilityLowering.TierUniform)); break;
                    case "Floor":
                        {
                            var step = Input("b", type);
                            Output(Emit(GpuOp.Mul, type, [Emit(GpuOp.Floor, type, [Emit(GpuOp.Div, type, [Input("a", type), step])]), step]));
                            break;
                        }
                    case "Clamp": Output(Emit(GpuOp.Clamp, type, [Input("a", type), Input("b", type), Input("c", type)])); break;
                    case "Mad": Output(Emit(GpuOp.Add, type, [Emit(GpuOp.Mul, type, [Input("a", type), Input("b", type)]), Input("c", type)])); break;
                    case "Lerp" or "LerpVector2" or "LerpVector3" or "LerpVector4":
                        Output(Emit(GpuOp.Lerp, type, [Input("a", type), Input("b", type), Input("c", GpuType.Float)]));
                        break;
                    case "NormalizeVector2" or "NormalizeVector3" or "NormalizeVector4": Output(Unary(GpuOp.Normalize)); break;
                    case "LengthVector2" or "LengthVector3" or "LengthVector4":
                        Output(Emit(GpuOp.Length, GpuType.Float, [Input("a", Vector(name[^1] - '0'))]));
                        break;
                    case "DotVector2" or "DotVector3" or "DotVector4":
                        {
                            var vector = Vector(name[^1] - '0');
                            Output(Emit(GpuOp.Dot, GpuType.Float, [Input("a", vector), Input("b", vector)]));
                            break;
                        }
                    case "CrossVector3": Output(Emit(GpuOp.Cross, GpuType.Float3, [Input("a", GpuType.Float3), Input("b", GpuType.Float3)])); break;
                    case "ComposeVector4":
                        Output(Emit(GpuOp.Compose, GpuType.Float4, new[] { "r", "g", "b", "a" }.Select(port => Input(port, GpuType.Float)).ToArray()));
                        break;
                    case "BreakVector2" or "BreakVector3" or "BreakVector4":
                        {
                            var vector = Input("a", Vector(name[^1] - '0'));
                            string[] ports = ["x", "y", "z", "w"];
                            for (var lane = 0; lane < Width(_types[vector]); lane++) Output(Component(vector, lane), ports[lane]);
                            break;
                        }
                    case "ScalarToVector2" or "ScalarToVector3" or "ScalarToVector4": Output(Coerce(Input("a", GpuType.Float), type)); break;
                    case "Vector2ToVector3" or "Vector2ToVector4" or "Vector3ToVector4":
                        Output(Coerce(Input("a", Vector(name[6] - '0')), type, Default(definition, node, "fill", 1)[0]));
                        break;
                    case "Vector3ToVector2" or "Vector4ToVector2" or "Vector4ToVector3":
                        Output(Coerce(Input("a", Vector(name[6] - '0')), type));
                        break;
                    case "ColorToVector4" or "Vector4ToColor": Output(Input("a", GpuType.Float4)); break;
                    // #182: Decompose Transform's row form (GraphMatrixLowering) is the interpreter's opcode 66 per output.
                    case "MatrixRuntimeDecomposePosition" or "MatrixRuntimeDecomposeRotation" or "MatrixRuntimeDecomposeQuaternion"
                        or "MatrixRuntimeDecomposeScale" or "MatrixRuntimeDecomposeValid":
                        {
                            var selector = GpuOperationRegistry.DecomposeOutputs.ToList().IndexOf(name["MatrixRuntimeDecompose".Length..].ToLowerInvariant());
                            Output(Emit(GpuOp.DecomposeTransform, GpuOperationRegistry.DecomposeType(selector),
                                Enumerable.Range(0, 4).Select(row => Input($"row{row}", GpuType.Float4)).ToArray(), component: selector));
                            break;
                        }
                    // Which nodes reach this point is decided by the definitions (places.gpuRender, #121) before
                    // lowering; NodeAvailabilityTests check that every such node has a translation here.
                    default:
                        throw new InvalidDataException(
                            $"'{node.Name}' ({definition.Name}) has no GPU translation; it is not usable in {NodeAvailability.PlaceName(NodePlace.GpuRender)}.");
                }
            }
            return new KernelGraph { Id = renderer.Id.ToString("D"), Stage = KernelStage.Render, Nodes = _nodes, Writes = writes };
        }

        private static GpuType PortType(string portType, string node) => portType switch
        {
            "Float" or "Bool" => GpuType.Float,
            "FloatX2" => GpuType.Float2,
            "FloatX3" => GpuType.Float3,
            "FloatX4" or "Color" => GpuType.Float4,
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
