using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Gpu;

/// <summary>
/// Register kernels for a GPU renderer's Render Graph. A render kernel runs once per
/// renderer x view over every live particle, reads particles and the view/draw rows,
/// and writes only the renderer's output row ("output:N" = float offset N). It never
/// writes particle state, so it is compiled outside the simulation program.
/// </summary>
public static class GpuRenderKernel
{
    public const string OutputPrefix = "output:";
    public const int MaximumOutputFloats = 64;
    public const int MaximumNodes = 4096;

    private static readonly HashSet<string> Uniforms =
    [
        "time", "sizeScale", "viewRow0", "viewRow1", "viewRow2", "viewRow3", "drawRow0", "drawRow1", "drawRow2", "drawRow3",
        // #109: the live quality tier (render slot 22, QualityTier constant = tier + 1, 0 reads High). Render Graphs only.
        GpuScalabilityLowering.TierUniform,
        GpuFinishUniforms.Finishing, GpuFinishUniforms.Time, GpuFinishUniforms.Progress, // #290, not in a Custom Topology
        // #124: the view's projection (render slot 23): mode, vertical FOV or orthographic height, aspect, near.
        "viewProjection",
        // #562: the clocks of the scope but its age, which is "time" (RenderGraphInputSource.Clock).
        "clock0", "clock1", "clock2", "clock3", "clock4"
    ];

    public const int MaximumTopologyInputs = 32;

    /// <summary>#128: a GPU ribbon's Render Graph (GpuTopologyRender) reads each strip point's unit tangent here
    /// (render slot 24). Only ribbon kernels may read it.</summary>
    public const string RibbonTangentUniform = "ribbonTangent";
    /// <summary>#225: a GPU ribbon's packet declares the lanes its points carry of their particles, all Float (GpuShared/RibbonPointValues.lsl):
    /// lane n is its attribute word n.</summary>
    public static AttributeDeclaration PointValue(int lane) => new($"PointValue{lane:D2}", GpuType.Float);

    /// <summary>
    /// #128: the Ribbon contract's output row, as GpuTopologyRender reads it: position 0-2, size 3-4 (Width = X),
    /// color 5-8, normal 9-11 and, only when the graph writes one (#494), width direction 12-14. The CPU front end lays
    /// the contract out in this order.
    /// </summary>
    public static IReadOnlyList<(string Id, int Offset, int Width)> RibbonOutputs { get; } =
        [("position", 0, 3), ("size", 3, 2), ("color", 5, 4), ("normal", 9, 3)];
    public const int RibbonStride = 12;
    public static IReadOnlyList<(string Id, int Offset, int Width)> SlantedRibbonOutputs { get; } = [.. RibbonOutputs, ("widthDirection", 12, 3)];
    public const int SlantedRibbonStride = 15;

    /// <summary>The index of a Custom Topology input uniform ("topologyInput7" → 7), or null.</summary>
    public static uint? TopologyInput(string? uniform) =>
        uniform is not null && uniform.StartsWith("topologyInput", StringComparison.Ordinal) &&
        uint.TryParse(uniform.AsSpan("topologyInput".Length), out var index) && index < MaximumTopologyInputs ? index : null;

    public static uint OutputOffset(string attribute) =>
        attribute.StartsWith(OutputPrefix, StringComparison.Ordinal) &&
        uint.TryParse(attribute.AsSpan(OutputPrefix.Length), out var offset) && offset < MaximumOutputFloats
            ? offset
            : throw new InvalidOperationException($"Render kernel write '{attribute}' is not an output slot.");

    /// <summary>Sprite contract output row: position 0-2, right 3-5, up 6-8, size 9-10, color 11-14.</summary>
    public static IReadOnlyList<(string Id, int Offset, int Width, string Space)> SpriteOutputs { get; } =
        [("position", 0, 3, "Position"), ("right", 3, 3, "Direction"), ("up", 6, 3, "Direction"),
            ("size", 9, 2, "Length"), ("color", 11, 4, "None")];
    public const int SpriteStride = 15;

    /// <summary>
    /// The default Sprite Render Graph (Facing Camera -> Roll Axes by Rotation -> Right/Up, particle Position,
    /// Size and Color) as a render kernel, for source-only exports that carry no authored graph.
    /// The editor compiles the same default graph from its nodes.
    /// </summary>
    public static KernelGraph DefaultSprite()
    {
        var nodes = new List<GpuNode>();
        string Node(GpuOp op, GpuType type, string[]? inputs = null, double[]? value = null,
            string? attribute = null, string? uniform = null, int? component = null)
        {
            var id = $"d{nodes.Count:D3}";
            nodes.Add(new GpuNode { Id = id, Op = op, Type = type, Inputs = [.. inputs ?? []], Value = [.. value ?? []],
                Attribute = attribute, Uniform = uniform, ComponentIndex = component });
            return id;
        }
        var position = Node(GpuOp.ReadAttribute, GpuType.Float3, attribute: "Position");
        var one = Node(GpuOp.Constant, GpuType.Float, value: [1]);
        var point = Node(GpuOp.Compose, GpuType.Float4, [
            Node(GpuOp.Component, GpuType.Float, [position], component: 0),
            Node(GpuOp.Component, GpuType.Float, [position], component: 1),
            Node(GpuOp.Component, GpuType.Float, [position], component: 2), one]);
        var world = Node(GpuOp.Compose, GpuType.Float3, Enumerable.Range(0, 3).Select(row =>
            Node(GpuOp.Dot, GpuType.Float, [Node(GpuOp.ReadUniform, GpuType.Float4, uniform: $"drawRow{row}"), point])).ToArray());
        string Axis(int column) => Node(GpuOp.Compose, GpuType.Float3, Enumerable.Range(0, 3).Select(row =>
            Node(GpuOp.Component, GpuType.Float, [Node(GpuOp.ReadUniform, GpuType.Float4, uniform: $"viewRow{row}")], component: column)).ToArray());
        // #127: the camera axes rolled by the particle's Rotation (radians): Right turns toward Up.
        var cameraRight = Axis(0);
        var cameraUp = Axis(1);
        var rotation = Node(GpuOp.ReadAttribute, GpuType.Float, attribute: "Rotation");
        var cos = Node(GpuOp.Cos, GpuType.Float, [rotation]);
        var sin = Node(GpuOp.Sin, GpuType.Float, [rotation]);
        var right = Node(GpuOp.Add, GpuType.Float3, [Node(GpuOp.Mul, GpuType.Float3, [cameraRight, cos]),
            Node(GpuOp.Mul, GpuType.Float3, [cameraUp, sin])]);
        var up = Node(GpuOp.Sub, GpuType.Float3, [Node(GpuOp.Mul, GpuType.Float3, [cameraUp, cos]),
            Node(GpuOp.Mul, GpuType.Float3, [cameraRight, sin])]);
        // #240: Size is the full width and height in metres, as on CPU particles.
        var size = Node(GpuOp.Mul, GpuType.Float2, [Node(GpuOp.ReadAttribute, GpuType.Float2, attribute: "Size"),
            Node(GpuOp.ReadUniform, GpuType.Float, uniform: "sizeScale")]);
        var color = Node(GpuOp.ReadAttribute, GpuType.Float4, attribute: "Color");
        return new KernelGraph
        {
            Id = "defaultSprite", Stage = KernelStage.Render, Nodes = nodes,
            Writes = [new("w0", OutputPrefix + 0, world), new("w1", OutputPrefix + 3, right), new("w2", OutputPrefix + 6, up),
                new("w3", OutputPrefix + 9, size), new("w4", OutputPrefix + 11, color)]
        };
    }

    /// <summary>
    /// Validates and compiles a render kernel that reads the particles of a simulation program.
    /// Scalability (#109) lowers to the qualityTier uniform first; a Custom Topology rule kernel
    /// (<paramref name="topology"/>) runs in the topology shader, which has no tier, so it rejects both.
    /// </summary>
    public static CompiledRegisterKernel Compile(KernelGraph kernel, GpuParticleRecord record, bool topology = false)
    {
        ArgumentNullException.ThrowIfNull(record);
        return Compile(kernel, record.Attributes, _ => record, topology);
    }

    /// <summary>The Render Graph of a GPU ribbon: it reads the points, which carry <paramref name="lanes"/> numbers of their particles.</summary>
    public static CompiledRegisterKernel CompileRibbon(KernelGraph kernel, int lanes)
    {
        var record = GpuParticleRecord.OfPoints([.. Enumerable.Range(0, lanes).Select(PointValue)]);
        return Compile(kernel, record.Attributes, _ => record, ribbon: true);
    }

    /// <summary>#394: for uploaded CPU particles, which have the fixed rows and, as named attributes, those of <paramref name="inputs"/> that the packet reads.</summary>
    public static CompiledRegisterKernel CompileUploaded(KernelGraph kernel, IEnumerable<AttributeDeclaration> inputs)
    {
        AttributeDeclaration[] attributes = [.. ParticleAbi.Attributes, .. inputs];
        return Compile(kernel, attributes, lowered =>
        {
            var read = lowered.Program.Head.Names(IrUseKind.ReadsAttribute).ToHashSet(StringComparer.Ordinal);
            return GpuParticleRecord.Of([.. attributes.Where(item => ParticleAbi.IsBuiltinAttribute(item.Id) || read.Contains(item.Id))],
                GpuParticleLayout.UploadedBit | GpuParticleLayout.Of(read));
        });
    }

    private static CompiledRegisterKernel Compile(KernelGraph kernel, IReadOnlyList<AttributeDeclaration> attributes,
        Func<GpuIrKernel, GpuParticleRecord> record, bool topology = false, bool ribbon = false)
    {
        ArgumentNullException.ThrowIfNull(kernel);
        var errors = new List<GpuDiagnostic>();
        void Add(string message, string? node = null) => errors.Add(new("RenderGraph", message, kernel.Id, node));
        foreach (var node in kernel.Nodes.Where(node => node.Op == GpuOp.Scalability ||
                     node.Op == GpuOp.ReadUniform && node.Uniform == GpuScalabilityLowering.TierUniform))
        {
            if (topology) Add("Scalability and Quality Tier are not available in a GPU Custom Topology.", node.Id);
            else if (node.Op == GpuOp.Scalability && (node.Type != GpuType.Float || node.Inputs.Count != 0 ||
                     node.Value.Count != GpuScalabilityLowering.TierCount || node.Value.Any(v => !double.IsFinite(v) || Math.Abs(v) > float.MaxValue)))
                Add("Scalability needs five finite values (Low, Medium, High, Ultra, Cinematic).", node.Id);
        }
        if (errors.Count != 0) throw new GpuValidationException(errors);
        kernel = GpuScalabilityLowering.LowerKernel(NodePackFormula.Expand(GpuOwners.Declare(kernel), attributes));
        if (kernel.Stage != KernelStage.Render) Add("A render kernel must use the Render stage.");
        if (kernel.Nodes.Count > MaximumNodes) Add($"A GPU Render Graph is limited to {MaximumNodes} operations.");
        var declared = attributes.ToDictionary(a => a.Id, a => a.Type, StringComparer.Ordinal);
        var ids = new HashSet<string>(StringComparer.Ordinal);
        foreach (var node in kernel.Nodes)
        {
            if (!ids.Add(node.Id)) Add("Duplicate render operation.", node.Id);
            if (topology && node.Op == GpuOp.ReadUniform && GpuFinishUniforms.Is(node.Uniform))
                Add("Finish State is not available in a GPU Custom Topology.", node.Id);
            if (node.Op == GpuOp.ReadUniform && node.Uniform == GpuBirthNumber.Uniform)
            {
                if (!declared.ContainsKey(GpuBirthNumber.Attribute)) Add("Render Particle ID is not available here: these particles do not keep the number of their birth.", node.Id);
                continue;
            }
            if (!GpuOperationRegistry.InRenderGraph(node.Op)) Add($"'{(GpuOperatorNames.IsFromPack(node.Op) ? GpuOperatorNames.FullName(node.Op) : node.Op)}' is not available in a GPU Render Graph.", node.Id);
            if (node.Op == GpuOp.ReadUniform && (node.Uniform is null || !Uniforms.Contains(node.Uniform) && TopologyInput(node.Uniform) is null &&
                    !(ribbon && node.Uniform == RibbonTangentUniform)))
                Add($"Uniform '{node.Uniform}' is not available in a GPU Render Graph.", node.Id);
            // #128: a GPU ribbon point (GpuTopologyRender) is a position, a size (width, width) and a colour.
            if (ribbon && node.Op == GpuOp.ReadAttribute && node.Attribute is not ("Position" or "Color" or "Size" or "Age" or "Lifetime") &&
                    (node.Attribute is null || ParticleAbi.IsBuiltinAttribute(node.Attribute)))
                Add($"A GPU ribbon point has no attribute '{node.Attribute}' (Position, Size, Color, Age, Lifetime and its point values only).", node.Id);
            if (node.Op == GpuOp.ReadAttribute && (node.Attribute is null || !declared.TryGetValue(node.Attribute, out var type) || type != node.Type))
                Add($"Particle attribute '{node.Attribute}' is not declared with type {node.Type}.", node.Id);
            if (node.Inputs.Any(input => input == "" || !kernel.Nodes.Any(other => other.Id == input)))
                Add("A render operation has an unconnected input.", node.Id);
        }
        var offsets = new HashSet<uint>();
        foreach (var write in kernel.Writes)
        {
            uint offset;
            try { offset = OutputOffset(write.Attribute); }
            catch (InvalidOperationException exception) { Add(exception.Message, write.Id); continue; }
            var value = kernel.Nodes.FirstOrDefault(node => node.Id == write.Value);
            if (value is null) { Add("A render output has no source.", write.Id); continue; }
            var width = (uint)ParticleAbi.FloatComponentCount(value.Type);
            if (!GpuOperationRegistry.Float(value.Type) || offset + width > MaximumOutputFloats)
                Add("A render output must be a float vector inside the output row.", write.Id);
            for (var lane = 0u; lane < width; ++lane)
                if (!offsets.Add(offset + lane)) Add("Render outputs overlap.", write.Id);
        }
        if (kernel.Writes.Count == 0) Add("A render kernel writes at least one output.");
        if (errors.Count == 0 && GpuCompiler.Topological(kernel.Nodes.ToDictionary(n => n.Id, StringComparer.Ordinal)).Count != kernel.Nodes.Count)
            Add("The GPU Render Graph contains a cycle.");
        if (errors.Count != 0) throw new GpuValidationException(errors);
        var lowered = GpuIr.Lower(kernel);
        return new CompiledRegisterKernel(lowered, [], record(lowered));
    }
}
