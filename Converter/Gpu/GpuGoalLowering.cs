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

    internal const string IdPrefix = "__gpuGoal_";

    /// <summary>Records Home and the source colour, then lowers the goal ops.</summary>
    public static GpuProgram Lower(GpuProgram program) => GpuLowering.Run(Record(program), GpuOp.Spring);

    /// <summary>Records Home and the source colour in Spawn; GpuCompiler.Lower calls it after the emitter shapes.</summary>
    internal static GpuProgram Record(GpuProgram program) => RecordSourceColor(RecordHome(program));

    internal sealed class Handler : IGpuLoweringHandler, IGpuOperatorChecks
    {
        public void Lower(GpuKernelBuilder kernel, IReadOnlyList<GpuNode> nodes)
        {
            // The kernel reads the time step once for all its springs.
            string? deltaTime = null;
            foreach (var goal in nodes)
            {
                var i = goal.Inputs;
                _ = goal.Op switch
                {
                    GpuOp.Spring => Spring(kernel, ref deltaTime, i[0], i[1], i[2], i[3], i[4], goal.Id),
                    GpuOp.Arrive => kernel.Add(GpuOp.Lerp, GpuType.Float3, [i[0], i[1], Progress(kernel, i[2], i[3], i[4])], goal.Id),
                    // #102: the progress is clamped for colour, so overshooting easings keep colours between the two ends.
                    GpuOp.ArriveColor => kernel.Add(GpuOp.Lerp, GpuType.Float4, [i[0], i[1],
                        kernel.Add(GpuOp.Saturate, GpuType.Float, [Progress(kernel, i[2], i[3], i[4])])], goal.Id),
                    _ => Progress(kernel, i[0], i[1], i[2], goal.Id)
                };
            }
        }

        public void Validate(GpuNode n, GpuNodeCheck check)
        {
            if (check.Stage == KernelStage.Render)
                check.Error(n, "GoalStage", "Spring and Arrive move particles in Spawn and Update kernels, not in render kernels.");
        }
    }

    /// <summary>
    /// Damped spring toward <paramref name="target"/>, as an acceleration that sums with other forces.
    /// k = max(stiffness, 0), c = 2 * max(ratio, 0) * sqrt(k). The acceleration is the implicit-Euler one,
    /// a = (k (target - p) - (c + dt k) v) / (1 + dt c + dt^2 k), so a stiff spring stays stable at any
    /// frame rate and a ratio of 1 arrives without overshoot; at dt = 0 it is the plain k d - c v.
    /// </summary>
    private static string Spring(GpuKernelBuilder b, ref string? deltaTime, string position, string velocity, string target, string stiffness, string ratio, string id)
    {
        var zero = b.Constant(0);
        var k = b.Add(GpuOp.Max, GpuType.Float, [stiffness, zero]);
        var zeta = b.Add(GpuOp.Max, GpuType.Float, [ratio, zero]);
        var c = b.Add(GpuOp.Mul, GpuType.Float, [b.Add(GpuOp.Mul, GpuType.Float, [zeta, b.Add(GpuOp.Sqrt, GpuType.Float, [k])]), b.Constant(2)]);
        var dt = deltaTime ??= b.Uniform("deltaTime", GpuType.Float);
        var damping = b.Add(GpuOp.Add, GpuType.Float, [c, b.Add(GpuOp.Mul, GpuType.Float, [dt, k])]);
        var denominator = b.Add(GpuOp.Add, GpuType.Float, [b.Add(GpuOp.Mul, GpuType.Float, [dt, damping]), b.Constant(1)]);
        var pull = b.Add(GpuOp.Mul, GpuType.Float3, [b.Add(GpuOp.Sub, GpuType.Float3, [target, position]), k]);
        var drag = b.Add(GpuOp.Mul, GpuType.Float3, [velocity, damping]);
        return b.Add(GpuOp.Div, GpuType.Float3, [b.Add(GpuOp.Sub, GpuType.Float3, [pull, drag]), denominator], id);
    }

    /// <summary>Eased progress: Ease(saturate(time / max(arrival, 1e-6)), type).</summary>
    private static string Progress(GpuKernelBuilder b, string time, string arrival, string ease, string? id = null)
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
        var builder = new GpuKernelBuilder(kernel, IdPrefix);
        var color = kernel.Writes.LastOrDefault(write => write.Attribute == "Color")?.Value
            ?? builder.Add(new GpuNode { Id = builder.Id(), Op = GpuOp.ReadAttribute, Type = GpuType.Float4, Attribute = "Color" });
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
        var builder = new GpuKernelBuilder(kernel, IdPrefix);
        var position = kernel.Writes.FirstOrDefault(write => write.Attribute == "Position")?.Value
            // Spawn starts a particle at the emitter position when the kernel does not move it.
            ?? builder.Add(new GpuNode { Id = builder.Id(), Op = GpuOp.ReadUniform, Type = GpuType.Float3, Uniform = "emitterPosition" });
        var kernels = program.Kernels.ToList();
        kernels[index] = kernel with
        {
            Nodes = builder.Nodes,
            Writes = [.. kernel.Writes, new AttributeWrite(builder.Id(), HomeAttribute, position)]
        };
        return program with { Kernels = kernels };
    }
}
