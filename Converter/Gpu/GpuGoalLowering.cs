namespace LiberaFx.Converter.Gpu;

/// <summary>
/// Particle Goal (#99, docs/design/particle-goal.md). Spring, Arrive, Arrive Progress and Arrive Color (#102,
/// docs/design/morph-colors.md) are authoring operations: the compiled snapshot replaces them with existing typed
/// math, so the shared interpreter and the engines need no new opcode. A declared Float3 <c>Home</c> attribute
/// records the Spawn position, and a declared Float4 <c>SourceColor</c> the Spawn colour, unless the Spawn kernel
/// writes them itself. The authoring JSON stays as written.
/// </summary>
public static class GpuGoalLowering
{
    /// <summary>The attribute that records where a particle was born (written automatically in Spawn).</summary>
    public const string HomeAttribute = "Home";
    /// <summary>Conventional per-particle target position and colour; written by the user's Spawn kernel.</summary>
    public const string TargetAttribute = "Target";
    public const string TargetColorAttribute = "TargetColor";
    /// <summary>#102: the colour a particle had when Spawn finished (written automatically in Spawn).</summary>
    public const string SourceColorAttribute = "SourceColor";
    /// <summary>Arrival times are clamped to this so a zero time arrives at once instead of dividing by zero.</summary>
    public const double MinimumArrivalTime = 1e-6;

    public static bool IsGoalOp(GpuOp op) => op is GpuOp.Spring or GpuOp.Arrive or GpuOp.ArriveProgress or GpuOp.ArriveColor;

    /// <summary>The input that takes an easing type (EasingType enum), or -1.</summary>
    public static int EaseInput(GpuOp op) => op switch
    {
        GpuOp.Ease => 1,
        GpuOp.Arrive => 4,
        GpuOp.ArriveProgress => 2,
        GpuOp.ArriveColor => 4,
        _ => -1
    };

    /// <summary>Records Home and lowers the goal ops; GpuCompiler.Compile calls it after emitter shapes.</summary>
    public static GpuProgram Lower(GpuProgram program)
    {
        program = RecordSourceColor(RecordHome(program));
        if (!program.Kernels.Any(kernel => kernel.Nodes.Any(node => IsGoalOp(node.Op)))) return program;
        return program with { Kernels = program.Kernels.Select(LowerKernel).ToList() };
    }

    private sealed class Builder(KernelGraph kernel, IEnumerable<GpuNode>? nodes = null)
    {
        private readonly HashSet<string> _used = kernel.Nodes.Select(node => node.Id)
            .Concat(kernel.Writes.Select(write => write.Id)).ToHashSet(StringComparer.Ordinal);
        private int _next;
        private string? _deltaTime;
        public List<GpuNode> Nodes { get; } = (nodes ?? kernel.Nodes).ToList();

        public string Id()
        {
            string value;
            do value = $"__gpuGoal_{_next++}";
            while (!_used.Add(value));
            return value;
        }

        public string Add(GpuOp op, GpuType type, string[] inputs, string? id = null)
        {
            var node = new GpuNode { Id = id ?? Id(), Op = op, Type = type, Inputs = inputs.ToList() };
            Nodes.Add(node);
            return node.Id;
        }

        public string Constant(double value) =>
            AddNode(new GpuNode { Id = Id(), Op = GpuOp.Constant, Type = GpuType.Float, Value = [value] });

        public string DeltaTime() => _deltaTime ??=
            AddNode(new GpuNode { Id = Id(), Op = GpuOp.ReadUniform, Type = GpuType.Float, Uniform = "deltaTime" });

        public string AddNode(GpuNode node)
        {
            Nodes.Add(node);
            return node.Id;
        }
    }

    private static KernelGraph LowerKernel(KernelGraph kernel)
    {
        if (!kernel.Nodes.Any(node => IsGoalOp(node.Op))) return kernel;
        // Unconnected inputs become their inline constants first, as the register compiler would.
        kernel = GpuCompiler.MaterializeUnconnectedDefaults(kernel);
        var goals = kernel.Nodes.Where(node => IsGoalOp(node.Op)).ToArray();
        var builder = new Builder(kernel, kernel.Nodes.Where(node => !IsGoalOp(node.Op)));
        foreach (var goal in goals)
        {
            var i = goal.Inputs;
            // The last generated node keeps the authored ID, so consumers, writes and diagnostics need no rewiring.
            _ = goal.Op switch
            {
                GpuOp.Spring => Spring(builder, i[0], i[1], i[2], i[3], i[4], goal.Id),
                GpuOp.Arrive => builder.Add(GpuOp.Lerp, GpuType.Float3, [i[0], i[1], Progress(builder, i[2], i[3], i[4])], goal.Id),
                // #102: the progress is clamped for colour, so overshooting easings keep colours between the two ends.
                GpuOp.ArriveColor => builder.Add(GpuOp.Lerp, GpuType.Float4, [i[0], i[1],
                    builder.Add(GpuOp.Saturate, GpuType.Float, [Progress(builder, i[2], i[3], i[4])])], goal.Id),
                _ => Progress(builder, i[0], i[1], i[2], goal.Id)
            };
        }
        return kernel with { Nodes = builder.Nodes };
    }

    /// <summary>
    /// Damped spring toward <paramref name="target"/>, as an acceleration that sums with other forces.
    /// k = max(stiffness, 0), c = 2 * max(ratio, 0) * sqrt(k). The acceleration is the implicit-Euler one,
    /// a = (k (target - p) - (c + dt k) v) / (1 + dt c + dt^2 k), so a stiff spring stays stable at any
    /// frame rate and a ratio of 1 arrives without overshoot; at dt = 0 it is the plain k d - c v.
    /// </summary>
    private static string Spring(Builder b, string position, string velocity, string target, string stiffness, string ratio, string id)
    {
        var zero = b.Constant(0);
        var k = b.Add(GpuOp.Max, GpuType.Float, [stiffness, zero]);
        var zeta = b.Add(GpuOp.Max, GpuType.Float, [ratio, zero]);
        var c = b.Add(GpuOp.Mul, GpuType.Float, [b.Add(GpuOp.Mul, GpuType.Float, [zeta, b.Add(GpuOp.Sqrt, GpuType.Float, [k])]), b.Constant(2)]);
        var dt = b.DeltaTime();
        var damping = b.Add(GpuOp.Add, GpuType.Float, [c, b.Add(GpuOp.Mul, GpuType.Float, [dt, k])]);
        var denominator = b.Add(GpuOp.Add, GpuType.Float, [b.Add(GpuOp.Mul, GpuType.Float, [dt, damping]), b.Constant(1)]);
        var pull = b.Add(GpuOp.Mul, GpuType.Float3, [b.Add(GpuOp.Sub, GpuType.Float3, [target, position]), k]);
        var drag = b.Add(GpuOp.Mul, GpuType.Float3, [velocity, damping]);
        return b.Add(GpuOp.Div, GpuType.Float3, [b.Add(GpuOp.Sub, GpuType.Float3, [pull, drag]), denominator], id);
    }

    /// <summary>Eased progress: Ease(saturate(time / max(arrival, 1e-6)), type).</summary>
    private static string Progress(Builder b, string time, string arrival, string ease, string? id = null)
    {
        var duration = b.Add(GpuOp.Max, GpuType.Float, [arrival, b.Constant(MinimumArrivalTime)]);
        var ratio = b.Add(GpuOp.Saturate, GpuType.Float, [b.Add(GpuOp.Div, GpuType.Float, [time, duration])]);
        // A zero (or negative) arrival time has already arrived, even at age 0.
        var instant = b.Add(GpuOp.LessThan, GpuType.Bool, [arrival, b.Constant(MinimumArrivalTime)]);
        var linear = b.Add(GpuOp.Select, GpuType.Float, [instant, b.Constant(1), ratio]);
        return b.Add(GpuOp.Ease, GpuType.Float, [linear, ease], id);
    }

    /// <summary>
    /// #102: a declared Float4 SourceColor attribute that Spawn does not write records the colour Spawn leaves: the
    /// value Spawn writes to Color, else the particle's Color as it is (read in Spawn).
    /// </summary>
    private static GpuProgram RecordSourceColor(GpuProgram program)
    {
        if (program.Attributes.FirstOrDefault(attribute => attribute.Id == SourceColorAttribute) is not { Type: GpuType.Float4 }) return program;
        var spawn = program.Flow.FirstOrDefault(flow => flow.Kind == FlowKind.Spawn);
        var index = spawn is null ? -1 : program.Kernels.FindIndex(kernel => kernel.Id == spawn.Kernel);
        if (index < 0) return program;
        var kernel = program.Kernels[index];
        if (kernel.Writes.Any(write => write.Attribute == SourceColorAttribute)) return program;
        var builder = new Builder(kernel);
        var color = kernel.Writes.LastOrDefault(write => write.Attribute == "Color")?.Value
            ?? builder.AddNode(new GpuNode { Id = builder.Id(), Op = GpuOp.ReadAttribute, Type = GpuType.Float4, Attribute = "Color" });
        var kernels = program.Kernels.ToList();
        kernels[index] = kernel with
        {
            Nodes = builder.Nodes,
            Writes = [.. kernel.Writes, new AttributeWrite(builder.Id(), SourceColorAttribute, color)]
        };
        return program with { Kernels = kernels };
    }

    /// <summary>A declared Float3 Home attribute that Spawn does not write records the Spawn position.</summary>
    private static GpuProgram RecordHome(GpuProgram program)
    {
        if (program.Attributes.FirstOrDefault(attribute => attribute.Id == HomeAttribute) is not { Type: GpuType.Float3 }) return program;
        var spawn = program.Flow.FirstOrDefault(flow => flow.Kind == FlowKind.Spawn);
        var index = spawn is null ? -1 : program.Kernels.FindIndex(kernel => kernel.Id == spawn.Kernel);
        if (index < 0) return program;
        var kernel = program.Kernels[index];
        if (kernel.Writes.Any(write => write.Attribute == HomeAttribute)) return program;
        var builder = new Builder(kernel);
        var position = kernel.Writes.FirstOrDefault(write => write.Attribute == "Position")?.Value
            // Spawn starts a particle at the emitter position when the kernel does not move it.
            ?? builder.AddNode(new GpuNode { Id = builder.Id(), Op = GpuOp.ReadUniform, Type = GpuType.Float3, Uniform = "emitterPosition" });
        var kernels = program.Kernels.ToList();
        kernels[index] = kernel with
        {
            Nodes = builder.Nodes,
            Writes = [.. kernel.Writes, new AttributeWrite(builder.Id(), HomeAttribute, position)]
        };
        return program with { Kernels = kernels };
    }
}
