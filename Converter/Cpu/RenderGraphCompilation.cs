using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Converter.Cpu;

/// <summary>Host-sampled Render Graph inputs. Values match the C++ RenderGraphInputSource.</summary>
public enum RenderGraphInputSource : byte
{
    Particle = 0,
    ParticleCustom = 1,
    ViewRow = 2,
    DrawRow = 3,
    /// <summary>#124: the Render View's projection, one Float4 (mode, vertical size, aspect, near).</summary>
    ViewProjection = 4,
    /// <summary>#562: a clock of the scope that is drawn, by its number (C++ ScopeClock::shared): the age of the effect, its real age, the real age of the scope,
    /// the step, the age of the scope from 0 to 1. The age of the scope is a Time node.</summary>
    Clock = 5
}

/// <summary>
/// One host-provided value of a Render Graph. <paramref name="Live"/>: some Render Output slot depends on it (#285: an
/// unconnected Render View does not make the draw depend on the camera). <paramref name="Attribute"/>: the named attribute a
/// Render Particle Custom of GPU particles reads (#225), and Type its type in the graph; Index is unused then.
/// </summary>
public sealed record RenderGraphInputBinding(Guid NodeId, RenderGraphInputSource Source, int Width, int Index, bool Live = true,
    string? Attribute = null, LiberaFx.Converter.Gpu.GpuType Type = LiberaFx.Converter.Gpu.GpuType.Float)
{
    /// <summary>What it is in the head of a program, under the names that the GPU's kernels use too.</summary>
    internal IrUse Use => Source switch
    {
        RenderGraphInputSource.Particle => new(IrUseKind.ReadsAttribute, RenderGraphContract.ParticleAttributes[Index].Id is "life" ? "Lifetime" : Capital(RenderGraphContract.ParticleAttributes[Index].Id)),
        RenderGraphInputSource.ParticleCustom => new(IrUseKind.ReadsAttribute, Attribute ?? $"Custom {Index}"),
        RenderGraphInputSource.ViewRow => new(IrUseKind.Uniform, $"viewRow{Index}"),
        RenderGraphInputSource.DrawRow => new(IrUseKind.Uniform, $"drawRow{Index}"),
        RenderGraphInputSource.ViewProjection => new(IrUseKind.Uniform, "viewProjection"),
        _ => new(IrUseKind.Uniform, $"clock{Index}")
    };

    private static string Capital(string id) => char.ToUpperInvariant(id[0]) + id[1..];
}
public sealed record RenderGraphOutputBinding(Guid NodeId, string Id, int Width, RenderGraphSpace Space, int Offset);

/// <summary>
/// Compiles a renderer's Render Graph into the generic "LFRG" binary: one ordinary
/// VFX VM program plus a table of host-sampled input value nodes and output value
/// nodes. Context nodes are lowered to plain value nodes, so the VM is unchanged and
/// every numeric/matrix node works inside a Render Graph. The Core runtime evaluates
/// it per Renderer x View x Particle; engines only read the declared output slots.
/// </summary>
public static class RenderGraphCompilation
{
    public const uint Magic = 0x4752464c; // "LFRG" little-endian
    public const ushort Version = 1;
    public const int MaximumBinaryBytes = 1024 * 1024;
    /// <summary>What a Render View's Projection reads before the engine sets a view (C++ defaultRenderProjection).</summary>
    public static readonly double[] DefaultProjection = [0, Math.PI / 2, 1, 0.1];

    /// <summary>The columns of a Matrix output, in the order of its Float3 outputs (the outputs of Matrix Axes).</summary>
    public static readonly IReadOnlyList<string> MatrixColumns = ["xAxis", "yAxis", "zAxis", "translation"];

    public sealed record Result(byte[] Binary, IReadOnlyList<RenderGraphInputBinding> Inputs,
        IReadOnlyList<RenderGraphOutputBinding> Outputs, int Stride)
    {
        /// <summary>What the program uses, and what of it the outputs depend on.</summary>
        public required IrHead Head { get; init; }
        public required IrHead Results { get; init; }
    }

    /// <summary>
    /// Backend-neutral front end: context nodes become plain value nodes (listed in Inputs),
    /// Render Output becomes one value node per contract slot (listed in Outputs) and matrices
    /// are lowered to rows. The CPU VM and the GPU register compiler both consume this graph.
    /// </summary>
    public sealed record LoweredGraph(GraphSnapshot Graph, IReadOnlyList<RenderGraphInputBinding> Inputs,
        IReadOnlyList<RenderGraphOutputBinding> Outputs, int Stride);

    public static Result Compile(GraphNodeSnapshot renderer, IRenderResourceBindingContext? resources = null,
        VfxCompileOptions? options = null)
    {
        var lowered = Lower(renderer, requireUsable: true, typedMatrices: true);
        var inputs = lowered.Inputs;
        var outputs = lowered.Outputs;
        var offset = lowered.Stride;
        var program = VfxProgram.CompileForPackage(lowered.Graph, out var render, resourceContext: resources, options: options);
        if (render.Length != 0 && lowered.Graph.Nodes.Any(node => RenderProgramBindings.IsRenderNode(node.Kind)))
        {
            throw new InvalidDataException("A Render Graph cannot contain Draw nodes.");
        }
        return Write(renderer, program, inputs, outputs, offset);
    }

    public static LoweredGraph Lower(GraphNodeSnapshot renderer) => Lower(renderer, requireUsable: true);

    /// <summary><paramref name="requireUsable"/> false skips the node places check (#121); only tests compare the compilers with the definitions.</summary>
    /// <paramref name="typedMatrices"/> keeps matrix nodes typed for the VM (#144); the GPU Render Graph reads the row form.
    internal static LoweredGraph Lower(GraphNodeSnapshot renderer, bool requireUsable, bool typedMatrices = false)
    {
        RenderGraphSchema.Validate(renderer);
        if (requireUsable) RenderGraphSchema.RequireUsable(renderer);
        renderer = MetaballRenderer.WithoutUnusedShape(renderer);
        var contract = RenderGraphSchema.Contract(renderer);
        var graph = GroupBoundaryLowering.Lower(RerouteLowering.Lower(renderer.ChildGraph!));
        graph = graph with { Nodes = graph.Nodes.Where(node => node.Kind != GraphNodeKind.Comment).ToArray() };
        // #127: Facing, Roll Axes and Orient Axes become vector math (and the Render View / Render Particle reads
        // they need) before the context nodes below are lowered.
        graph = RenderGraphCameraWrapLowering.Lower(graph); // #128, before Facing (which may read its position)
        graph = RenderGraphOrientationLowering.Lower(graph);
        // #172: unconnected Random Seeds read the particle's Seed.
        graph = ParticleRandomLowering.Lower(graph, NodePlace.CpuRender);
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        var inputs = new List<RenderGraphInputBinding>();
        var definitions = GraphNodeDefinition.All.ToDictionary(item => item.Kind);

        GraphNodeSnapshot Value(Guid id, string portType, string name, double x, double y, double[]? value = null)
        {
            var definition = definitions.Values.Single(item => item.Namespace == "LiberaFx" && item.TypeName == portType);
            var parameterType = portType switch
            {
                "Float" => "float",
                "FloatX2" => "vector2",
                "FloatX3" => "vector3",
                "FloatX4" => "vector4",
                "Color" => "color",
                _ => throw new InvalidDataException($"Render Graph value type '{portType}' is not numeric.")
            };
            var width = RenderGraphContract.Width(portType);
            var values = value ?? (portType == "Color" ? [1, 1, 1, 1] : new double[width]);
            object element = width == 1 ? values[0] : values;
            return new GraphNodeSnapshot(id, definition.Kind, name, x, y, definition.PortType, definition.PortCategory,
                Parameters: [new NodeParameterSnapshot("value", parameterType, JsonSerializer.SerializeToElement(element))]);
        }

        // Particle attribute reads: one host-sampled value node per used attribute.
        var particleValues = new Dictionary<string, Guid>(StringComparer.Ordinal);
        Guid ParticleValue(string attribute, double x, double y)
        {
            if (particleValues.TryGetValue(attribute, out var existing))
            {
                return existing;
            }
            if (attribute.StartsWith(ModelParticleValues.CustomPrefix, StringComparison.Ordinal)) // #337
            {
                var read = Id($"LiberaFx.render.particle:{renderer.Id:D}:{attribute}");
                nodes.Add(Value(read, "Float", $"Render Particle: {attribute}", x, y));
                inputs.Add(new(read, RenderGraphInputSource.ParticleCustom, 1, int.Parse(attribute.AsSpan(ModelParticleValues.CustomPrefix.Length))));
                particleValues.Add(attribute, read);
                return read;
            }
            var type = RenderGraphContract.ParticleAttributeType(attribute)
                ?? throw new InvalidDataException($"Unknown Render Particle attribute '{attribute}'.");
            // #128: only ribbon hosts know a point's strip direction.
            if (attribute == "tangent" && GraphNodeDefinition.Find(renderer.Kind)?.RenderGraph?.Strip != true)
                throw new InvalidDataException(
                    $"'{renderer.Name}': Render Particle Tangent and Ribbon Facing are only available in a ribbon's Render Graph.");
            var index = RenderGraphContract.ParticleAttributes.ToList().FindIndex(item => item.Id == attribute);
            var id = Id($"LiberaFx.render.particle:{renderer.Id:D}:{attribute}");
            nodes.Add(Value(id, type, $"Render Particle: {attribute}", x, y));
            inputs.Add(new(id, RenderGraphInputSource.Particle, RenderGraphContract.Width(type), index));
            particleValues.Add(attribute, id);
            return id;
        }
        foreach (var particle in graph.Nodes.Where(node => node.Kind.Value == RenderGraphSchema.ParticleKind))
        {
            nodes.Remove(particle);
            for (var index = 0; index < edges.Count; index++)
            {
                var edge = edges[index];
                if (edge.SourceNodeId != particle.Id)
                {
                    continue;
                }
                var attribute = edge.SourcePortId ?? throw new InvalidDataException("A Render Particle connection needs an attribute.");
                edges[index] = edge with { SourceNodeId = ParticleValue(attribute, particle.X, particle.Y), SourcePortId = null };
            }
        }
        var namedAttributes = NodeAvailability.ChildPlace(renderer.Kind, NodePlace.Effect) == NodePlace.GpuRender;
        foreach (var custom in graph.Nodes.Where(node => node.Kind.Value == RenderGraphSchema.ParticleCustomKind))
        {
            nodes.Remove(custom);
            var id = Id($"LiberaFx.render.custom:{custom.Id:D}");
            if (namedAttributes)
            {
                // A node that was just added has no attribute and no wire yet.
                if (graph.Connections.All(edge => edge.SourceNodeId != custom.Id)) continue;
                var name = RenderParticleCustomSchema.Name(custom.Parameters);
                if (name.Length == 0)
                    throw new InvalidDataException($"'{custom.Name}' in the Render Graph of '{renderer.Name}' has no attribute: choose one of the GPU Particle's. " +
                        RenderParticleCustomSchema.ByName);
                var type = RenderParticleCustomSchema.TypeOf(custom.Parameters);
                var portType = RenderParticleCustomSchema.PortType(type)!;
                nodes.Add(Value(id, portType, custom.Name, custom.X, custom.Y));
                inputs.Add(new(id, RenderGraphInputSource.ParticleCustom, RenderGraphContract.Width(portType), 0, Attribute: name, Type: type));
            }
            else
            {
                // A place among the particle's custom channels, from ParticleAttributeLowering.
                var slot = CpuParticleCompilation.Parameter(custom, RenderParticleCustomSchema.Slot).GetInt32();
                if (slot is < 0 or > 1_000_000)
                {
                    throw new InvalidDataException("Render Particle Custom slot must be 0..1000000.");
                }
                nodes.Add(Value(id, "Float", custom.Name, custom.X, custom.Y));
                inputs.Add(new(id, RenderGraphInputSource.ParticleCustom, 1, slot));
            }
            for (var index = 0; index < edges.Count; index++)
            {
                if (edges[index].SourceNodeId == custom.Id)
                {
                    edges[index] = edges[index] with { SourceNodeId = id, SourcePortId = null };
                }
            }
        }

        // #124: Render View's Projection is one host-sampled Float4 shared by every Render View node.
        Guid? projection = null;
        foreach (var view in graph.Nodes.Where(node => node.Kind.Value == RenderGraphSchema.ViewKind))
        {
            for (var index = 0; index < edges.Count; index++)
            {
                var edge = edges[index];
                if (edge.SourceNodeId != view.Id || edge.SourcePortId != "projection")
                {
                    continue;
                }
                if (projection is null)
                {
                    projection = Id($"LiberaFx.render.projection:{renderer.Id:D}");
                    nodes.Add(Value(projection.Value, "FloatX4", "Render View: projection", view.X, view.Y, DefaultProjection));
                    inputs.Add(new(projection.Value, RenderGraphInputSource.ViewProjection, 4, 0));
                }
                edges[index] = edge with { SourceNodeId = projection.Value, SourcePortId = null };
            }
        }

        // #562: each output of an age and of Delta Time that is read is one number of the scope's clocks; the age of the scope itself is what Time gives.
        foreach (var clock in graph.Nodes.Where(node => node.Kind.Value is "EffectAge" or "InstanceAge" or "InstanceNormalizedAge" or "DeltaTime"))
        {
            nodes.Remove(clock);
            var read = new Dictionary<int, Guid>();
            for (var index = 0; index < edges.Count; index++)
            {
                if (edges[index].SourceNodeId != clock.Id) continue;
                var real = edges[index].SourcePortId == "real";
                var number = clock.Kind.Value switch { "EffectAge" => real ? 1 : 0, "InstanceAge" => real ? 2 : -1, "DeltaTime" => 3, _ => 4 };
                if (number >= 0 && (LiberaFx.Converter.Cpu.CustomTopologyCompilation.IsCustom(renderer.Kind) || PointAttributeCompilation.IsOwner(renderer.Kind)))
                    throw new InvalidDataException($"'{renderer.Name}': '{clock.Name}' is not available here. Only Time and the scaled output of Instance Age are.");
                if (!read.TryGetValue(number, out var id))
                {
                    read.Add(number, id = Id($"LiberaFx.render.clock:{clock.Id:D}:{number}"));
                    if (number < 0) nodes.Add(clock with { Id = id, Kind = GraphNodeKind.Time, Parameters = null });
                    else
                    {
                        nodes.Add(Value(id, "Float", clock.Name, clock.X, clock.Y));
                        inputs.Add(new(id, RenderGraphInputSource.Clock, 1, number));
                    }
                }
                edges[index] = edges[index] with { SourceNodeId = id, SourcePortId = null };
            }
        }

        // Render Output: one value node per declared slot. Unconnected slots use the declared default; an optional one is left out.
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        nodes.Remove(output);
        var outputs = new List<RenderGraphOutputBinding>();
        var offset = 0;
        foreach (var slot in contract.Outputs)
        {
            var id = Id($"LiberaFx.render.output:{renderer.Id:D}:{slot.Id}");
            var incoming = edges.Where(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == slot.Id).ToArray();
            if (incoming.Length > 1)
            {
                throw new InvalidDataException($"Render Output '{slot.Name}' has more than one source.");
            }
            if (slot.Optional && incoming.Length == 0) continue;
            if (slot.PortType == "Matrix")
            {
                // #187: a matrix leaves as its three axes and its place, four Float3 outputs; the caller puts it together again.
                var axes = Id($"LiberaFx.render.axes:{renderer.Id:D}:{slot.Id}");
                if (incoming.Length == 1)
                {
                    var split = definitions.Values.Single(item => item.Namespace == "LiberaFx" && item.TypeName == "MatrixAxes");
                    nodes.Add(new GraphNodeSnapshot(axes, split.Kind, split.Name, output.X - 100, output.Y, split.PortType, split.PortCategory));
                    edges.Remove(incoming[0]);
                    edges.Add(incoming[0] with { TargetNodeId = axes, TargetPortId = "matrix" });
                }
                for (var column = 0; column < MatrixColumns.Count; column++)
                {
                    var name = MatrixColumns[column];
                    var part = Id($"LiberaFx.render.output:{renderer.Id:D}:{slot.Id}:{name}");
                    var constant = slot.Default.Value!;
                    nodes.Add(Value(part, "FloatX3", $"Render Output: {slot.Id} {name}", output.X, output.Y,
                        [constant[column], constant[4 + column], constant[8 + column]]));
                    if (incoming.Length == 1) edges.Add(new(axes, part, null, name));
                    outputs.Add(new(part, $"{slot.Id}_{name}", 3, slot.Space, offset));
                    offset += 3;
                }
                continue;
            }
            nodes.Add(Value(id, slot.PortType, $"Render Output: {slot.Id}", output.X, output.Y, slot.Default.Value));
            if (incoming.Length == 1)
            {
                edges.Remove(incoming[0]);
                edges.Add(incoming[0] with { TargetNodeId = id, TargetPortId = null });
            }
            else if (slot.Default.Particle is { } attribute)
            {
                edges.Add(new(ParticleValue(attribute, output.X - 200, output.Y), id));
            }
            else if (slot.Default.Lanes is { } lanes)
            {
                var compose = definitions.Values.Single(item => item.Namespace == "LiberaFx" && item.TypeName == "ComposeVector4");
                var composed = Id($"LiberaFx.render.lanes:{renderer.Id:D}:{slot.Id}");
                nodes.Add(new GraphNodeSnapshot(composed, compose.Kind, compose.Name, output.X - 100, output.Y, compose.PortType, compose.PortCategory));
                for (var lane = 0; lane < lanes.Count; lane++)
                    if (lanes[lane].Length != 0) // "" = zero (ModelParticleValues)
                        edges.Add(new(ParticleValue(lanes[lane], output.X - 200, output.Y), composed, compose.InputPorts![lane].Id, null));
                edges.Add(new(composed, id, null, compose.OutputPorts![0].Id));
            }
            outputs.Add(new(id, slot.Id, slot.Width, slot.Space, offset));
            offset += slot.Width;
        }
        if (edges.Any(edge => edge.TargetNodeId == output.Id))
        {
            throw new InvalidDataException("A Render Output connection targets an undeclared slot.");
        }

        // View and draw matrices become four host-sampled rows each after Matrix lowering.
        var matrixNodes = nodes.Where(node => node.Kind.Value is RenderGraphSchema.ViewKind or RenderGraphSchema.ContextKind).ToArray();
        var lowered = GraphPolymorphism.LowerWithOutputs(new GraphSnapshot(nodes, edges), typedMatrices);
        foreach (var matrix in matrixNodes)
        {
            var view = matrix.Kind.Value == RenderGraphSchema.ViewKind;
            if (!lowered.Outputs.TryGetValue((matrix.Id, view ? "matrix" : "drawMatrix"), out var rows) || rows.Count != 4)
            {
                throw new InvalidDataException($"'{matrix.Name}' did not lower to four Matrix rows.");
            }
            for (var row = 0; row < 4; row++)
            {
                inputs.Add(new(rows[row].NodeId, view ? RenderGraphInputSource.ViewRow : RenderGraphInputSource.DrawRow, 4, row));
            }
        }

        // #285: which inputs reach a Render Output slot (the rest are evaluated but change nothing).
        var feeding = lowered.Graph.Connections.ToLookup(edge => edge.TargetNodeId, edge => edge.SourceNodeId);
        var live = new HashSet<Guid>();
        var pending = new Stack<Guid>(outputs.Select(output => output.NodeId));
        while (pending.Count > 0)
        {
            var id = pending.Pop();
            if (!live.Add(id)) continue;
            foreach (var source in feeding[id]) pending.Push(source);
        }
        for (var index = 0; index < inputs.Count; index++)
            if (!live.Contains(inputs[index].NodeId)) inputs[index] = inputs[index] with { Live = false };
        return new LoweredGraph(lowered.Graph, inputs.AsReadOnly(), outputs.AsReadOnly(), offset);
    }

    private static Result Write(GraphNodeSnapshot renderer, VfxProgram program, IReadOnlyList<RenderGraphInputBinding> inputs,
        IReadOnlyList<RenderGraphOutputBinding> outputs, int offset)
    {
        var (bytes, head, results) = program.ToPackage(new(PinnedNodes: outputs.Select(output => output.NodeId).ToHashSet(),
            HostNodes: inputs.ToDictionary(input => input.NodeId, input => input.Use)));
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, Encoding.UTF8, true))
        {
            writer.Write(Magic);
            writer.Write(Version);
            writer.Write((ushort)0);
            writer.Write(bytes.Length);
            writer.Write(bytes);
            writer.Write(inputs.Count);
            foreach (var input in inputs)
            {
                WriteGuid(writer, input.NodeId);
                writer.Write((byte)input.Source);
                writer.Write((byte)input.Width);
                writer.Write((ushort)0);
                writer.Write(input.Index);
            }
            writer.Write(outputs.Count);
            foreach (var slot in outputs)
            {
                WriteGuid(writer, slot.NodeId);
                writer.Write((byte)slot.Width);
                writer.Write((byte)slot.Space);
                writer.Write((ushort)0);
                writer.Write(slot.Offset);
                var name = Encoding.UTF8.GetBytes(slot.Id);
                writer.Write((byte)name.Length);
                writer.Write(name);
            }
            writer.Write(offset);
        }
        var binary = stream.ToArray();
        if (binary.Length > MaximumBinaryBytes)
        {
            throw new InvalidDataException($"The Render Graph of '{renderer.Name}' exceeds {MaximumBinaryBytes} bytes.");
        }
        return new Result(binary, inputs, outputs, offset) { Head = head, Results = results };
    }

    private static Guid Id(string seed)
    {
        var hash = SHA256.HashData(Encoding.UTF8.GetBytes(seed));
        return new Guid(hash.AsSpan(0, 16), true);
    }

    private static void WriteGuid(BinaryWriter writer, Guid id)
    {
        Span<byte> bytes = stackalloc byte[16];
        id.TryWriteBytes(bytes, bigEndian: true, out _);
        writer.Write(bytes);
    }
}
