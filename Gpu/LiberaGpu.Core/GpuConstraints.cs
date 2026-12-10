namespace LiberaGpu.Core;

/// <summary>How a particle's constraint partners follow from spawn order (docs/design/constraints.md).</summary>
public enum GpuConstraintPattern { Chain = 0, Grid = 1 }

/// <summary>
/// The Constraints section of a GPU program (#108 stage 1): an XPBD distance solver that runs after the
/// Update kernel, S substeps x N Jacobi iterations, each thread writing only its own particle. Names and
/// defaults are the shared CPU/GPU contract.
/// </summary>
public sealed record GpuConstraintSettings
{
    public GpuConstraintPattern Pattern { get; init; } = GpuConstraintPattern.Chain;
    /// <summary>Particles per Chain strand (spawn ids k / strand share a strand). Ignored by Grid.</summary>
    public int Strand { get; init; } = 16;
    /// <summary>Particles per Grid row. Ignored by Chain.</summary>
    public int Width { get; init; } = 16;
    /// <summary>Adds links two apart (and two rows apart on Grid) with <see cref="BendCompliance"/>.</summary>
    public bool Bend { get; init; }
    public int Iterations { get; init; } = 8;
    public int Substeps { get; init; } = 1;
    /// <summary>XPBD compliance (inverse stiffness) of the distance links; 0 = rigid.</summary>
    public double Compliance { get; init; }
    public double BendCompliance { get; init; } = 0.001;
    /// <summary>Velocity damping applied after the solve: v *= 1 - damping.</summary>
    public double Damping { get; init; } = 0.01;
    /// <summary>0 = never; otherwise a link breaks for good once it stretches past rest x breakStretch (&gt; 1).</summary>
    public double BreakStretch { get; init; }
}

/// <summary>What the engines need to dispatch the GpuConstraint kernels: the settings and where the
/// solver state lives in each particle's custom words (offsets count 32-bit words).</summary>
public sealed record GpuConstraintMetadata(
    int Pattern, int Strand, int Width, bool Bend, int Iterations, int Substeps,
    double Compliance, double BendCompliance, double Damping, double BreakStretch,
    int IdOffset, int PrevOffset, int RestOffset, int InvMassOffset)
{
    /// <summary>Scratch the engine allocates per particle (float4s): two ping-pong position rows, two rows of link multipliers, the substep start.</summary>
    public int ScratchFloat4PerParticle { get; init; } = GpuConstraints.ScratchFloat4PerParticle;
}

/// <summary>
/// Validation, lowering and export metadata of <see cref="GpuProgram.Constraints"/>. The compiled snapshot gains
/// a Float <c>InvMass</c> (written 1 in Spawn unless the Spawn kernel writes it) and four hidden custom attributes:
/// the bound spawn id + 1 (0 = not bound yet; Spawn zeroes custom words), the position at the start of the step,
/// and eight link rest lengths (-1 not captured, -2 broken, else the captured length).
/// </summary>
public static class GpuConstraints
{
    public const string InvMassAttribute = "InvMass";
    public const string ReservedPrefix = "__Constraint";
    public const string IdAttribute = "__ConstraintId";
    public const string PrevAttribute = "__ConstraintPrev";
    public const string RestAttribute0 = "__ConstraintRest0";
    public const string RestAttribute1 = "__ConstraintRest1";
    public const int MaximumLinks = 8;
    public const int MaximumIterations = 32;
    public const int MaximumSubsteps = 8;
    public const int MaximumSize = 1_000_000;
    public const int ScratchFloat4PerParticle = 5;
    /// <summary>Jacobi over-relaxation the engines pass as the kernel's Relaxation: each XPBD multiplier step is
    /// scaled by Relaxation / (links a particle has in the pattern). Speeds convergence; the solution is the same.</summary>
    public const double Relaxation = 1.5;
    /// <summary>Rest-length sentinels stored in the link words.</summary>
    public const float NotCaptured = -1f, Broken = -2f;

    public static IReadOnlyList<AttributeDeclaration> HiddenAttributes { get; } = Array.AsReadOnly(new[]
    {
        new AttributeDeclaration(IdAttribute, GpuType.UInt), new(PrevAttribute, GpuType.Float3),
        new(RestAttribute0, GpuType.Float4), new(RestAttribute1, GpuType.Float4)
    });

    /// <summary>Link slots: 0 k-1, 1 k+1, 2 k-width, 3 k+width, 4 k-2, 5 k+2, 6 k-2width, 7 k+2width (4-7 bend).</summary>
    public static bool IsBendSlot(int slot) => slot >= 4;

    /// <summary>The partner spawn id of link <paramref name="slot"/> of spawn id <paramref name="k"/>, or null.</summary>
    public static long? Partner(GpuConstraintSettings s, long k, int slot)
    {
        if (IsBendSlot(slot) && !s.Bend) return null;
        if (s.Pattern == GpuConstraintPattern.Chain)
        {
            var position = k % s.Strand;
            return slot switch
            {
                0 when position >= 1 => k - 1,
                1 when position + 1 < s.Strand => k + 1,
                4 when position >= 2 => k - 2,
                5 when position + 2 < s.Strand => k + 2,
                _ => null
            };
        }
        var column = k % s.Width;
        return slot switch
        {
            0 when column >= 1 => k - 1,
            1 when column + 1 < s.Width => k + 1,
            2 when k >= s.Width => k - s.Width,
            3 => k + s.Width,
            4 when column >= 2 => k - 2,
            5 when column + 2 < s.Width => k + 2,
            6 when k >= 2L * s.Width => k - 2L * s.Width,
            7 => k + 2L * s.Width,
            _ => null
        };
    }

    /// <summary>Links a particle can hold: Chain 2 (4 with bend), Grid 4 (8 with bend).</summary>
    public static int LinksPerParticle(GpuConstraintSettings s) =>
        (s.Pattern == GpuConstraintPattern.Chain ? 2 : 4) * (s.Bend ? 2 : 1);

    /// <summary>Link evaluations per step at full capacity: particles x links x iterations x substeps.</summary>
    public static ulong Cost(GpuProgram program) => program.Constraints is { } s
        ? (ulong)program.Capacity * (ulong)LinksPerParticle(s) * (ulong)Math.Max(s.Iterations, 0) * (ulong)Math.Max(s.Substeps, 0)
        : 0;

    internal static void Validate(GpuProgram p, IReadOnlyDictionary<string, GpuType> attributes, List<GpuDiagnostic> d)
    {
        void Add(string code, string message) => d.Add(new(code, message));
        foreach (var (id, type) in attributes)
        {
            if (!id.StartsWith(ReservedPrefix, StringComparison.Ordinal)) continue;
            var hidden = HiddenAttributes.FirstOrDefault(a => a.Id == id);
            if (p.Constraints is null || hidden is null || hidden.Type != type)
                Add("ConstraintAttribute", $"Attribute names starting with '{ReservedPrefix}' are reserved for the constraint solver ('{id}').");
        }
        if (p.Constraints is not { } s) return;
        if (attributes.TryGetValue(InvMassAttribute, out var invMass) && invMass != GpuType.Float)
            Add("ConstraintAttribute", "InvMass must be a Float attribute (1 moves freely, 0 pins the particle).");
        if (!Enum.IsDefined(s.Pattern))
            Add("ConstraintPattern", "Constraint pattern must be Chain or Grid.");
        else if (s.Pattern == GpuConstraintPattern.Chain && s.Strand is < 2 or > MaximumSize)
            Add("ConstraintSize", $"A Chain needs a strand of 2 to {MaximumSize} particles.");
        else if (s.Pattern == GpuConstraintPattern.Grid && s.Width is < 2 or > MaximumSize)
            Add("ConstraintSize", $"A Grid needs a row width of 2 to {MaximumSize} particles.");
        if (s.Iterations is < 1 or > MaximumIterations)
            Add("ConstraintIterations", $"Constraint iterations must be 1 to {MaximumIterations}.");
        if (s.Substeps is < 1 or > MaximumSubsteps)
            Add("ConstraintSubsteps", $"Constraint substeps must be 1 to {MaximumSubsteps}.");
        if (!Finite(s.Compliance) || s.Compliance < 0 || !Finite(s.BendCompliance) || s.BendCompliance < 0)
            Add("ConstraintCompliance", "Compliance and bend compliance must be finite and 0 or more.");
        if (!Finite(s.Damping) || s.Damping is < 0 or > 1)
            Add("ConstraintDamping", "Constraint damping must be 0 to 1.");
        if (!Finite(s.BreakStretch) || s.BreakStretch != 0 && s.BreakStretch <= 1)
            Add("ConstraintBreak", "Break stretch is 0 (never) or more than 1.");
        if (p.Flow is not null && !p.Flow.Any(f => f?.Kind == FlowKind.Update))
            Add("ConstraintFlow", "The constraint solver runs after the Update kernel; add an Update step.");
    }

    private static bool Finite(double value) => double.IsFinite(value) && float.IsFinite((float)value);

    /// <summary>Adds InvMass (written 1 by Spawn unless authored) and the hidden solver attributes.</summary>
    public static GpuProgram Lower(GpuProgram program)
    {
        if (program.Constraints is null) return program;
        var attributes = program.Attributes.ToList();
        if (!attributes.Any(a => a.Id == InvMassAttribute)) attributes.Add(new(InvMassAttribute, GpuType.Float));
        foreach (var hidden in HiddenAttributes)
            if (!attributes.Any(a => a.Id == hidden.Id)) attributes.Add(hidden);
        var kernels = program.Kernels.ToList();
        var spawn = program.Flow.FirstOrDefault(flow => flow.Kind == FlowKind.Spawn);
        var index = spawn is null ? -1 : kernels.FindIndex(kernel => kernel.Id == spawn.Kernel);
        if (index >= 0 && !kernels[index].Writes.Any(write => write.Attribute == InvMassAttribute))
        {
            var kernel = kernels[index];
            var used = kernel.Nodes.Select(n => n.Id).Concat(kernel.Writes.Select(w => w.Id)).ToHashSet(StringComparer.Ordinal);
            string Fresh(string stem)
            {
                var id = stem;
                for (var n = 1; used.Contains(id); n++) id = stem + "_" + n;
                used.Add(id);
                return id;
            }
            var one = new GpuNode { Id = Fresh("__constraintInvMass"), Op = GpuOp.Constant, Type = GpuType.Float, Value = [1] };
            kernels[index] = kernel with
            {
                Nodes = [.. kernel.Nodes, one],
                Writes = [.. kernel.Writes, new AttributeWrite(Fresh("__constraintInvMassWrite"), InvMassAttribute, one.Id)]
            };
        }
        return program with { Attributes = attributes, Kernels = kernels };
    }

    /// <summary>The engines' dispatch contract for a lowered program, or null without constraints.</summary>
    public static GpuConstraintMetadata? Metadata(GpuProgram lowered)
    {
        if (lowered.Constraints is not { } s) return null;
        var offsets = ParticleAbi.ComputeExtendedLayout(lowered.Attributes).Offsets;
        var rest0 = offsets[RestAttribute0].FloatOffset;
        if (offsets[RestAttribute1].FloatOffset != rest0 + 4)
            throw new InvalidOperationException("Constraint rest lengths must be contiguous custom words.");
        return new GpuConstraintMetadata((int)s.Pattern, s.Strand, s.Width, s.Bend, s.Iterations, s.Substeps,
            s.Compliance, s.BendCompliance, s.Damping, s.BreakStretch,
            offsets[IdAttribute].FloatOffset, offsets[PrevAttribute].FloatOffset, rest0, offsets[InvMassAttribute].FloatOffset);
    }
}
