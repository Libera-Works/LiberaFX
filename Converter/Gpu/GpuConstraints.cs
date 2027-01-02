namespace LiberaFx.Converter.Gpu;

/// <summary>
/// One Constraint of a GPU program (#108, #193 stage C, #469): an XPBD distance solver that runs after the
/// Update kernel, S substeps x N Jacobi iterations, each thread writing only its own particle. Its links come from
/// Topology: <see cref="StretchTopology"/> (and optionally <see cref="BendTopology"/> and <see cref="TetherTopology"/>) name ◆ topologies of the cards above
/// it in the particle's stage Connect (docs/design/constraint-domain.md). Names and defaults are the shared CPU/GPU contract.
/// </summary>
public sealed record GpuConstraintSettings
{
    /// <summary>The ◆ topology whose pairs are the Stretch links (Chain, Spatial, Shortest Path, Propagation, Sequential or Custom).</summary>
    public string StretchTopology { get; init; } = "";
    /// <summary>The ◆ topology whose pairs are the Bend links (stiffness <see cref="BendCompliance"/>); empty = none.</summary>
    public string BendTopology { get; init; } = "";
    /// <summary>The ◆ topology whose pairs are tethers: they go no farther apart than <see cref="TetherLength"/> times the distance at
    /// which the topology joined them, and come as near as they like; empty = none.</summary>
    public string TetherTopology { get; init; } = "";
    public double TetherLength { get; init; } = 1;
    public int Iterations { get; init; } = 8;
    public int Substeps { get; init; } = 1;
    /// <summary>XPBD compliance (inverse stiffness) of the distance links; 0 = rigid.</summary>
    public double Compliance { get; init; }
    public double BendCompliance { get; init; } = 0.001;
    /// <summary>Velocity damping applied after the solve: v *= 1 - damping.</summary>
    public double Damping { get; init; } = 0.01;
    /// <summary>0 = never; otherwise a link breaks for good once it stretches past rest x breakStretch (&gt; 1).</summary>
    public double BreakStretch { get; init; }
    /// <summary>Shapes inside the iterations, in their order (at most <see cref="ConstraintShapes.Maximum"/>): linked
    /// particles that can move are held outside (or inside) each.</summary>
    public IReadOnlyList<ConstraintShapeSettings> Shapes { get; init; } = [];
    /// <summary>For all shapes: the metres a particle keeps from every surface.</summary>
    public double CollideRadius { get; init; }
    /// <summary>For all shapes: the share of its sliding a resting particle loses a step (0 to 1).</summary>
    public double CollideFriction { get; init; }
}

/// <summary>What the engines need to dispatch the GpuConstraint kernels for one Constraint: the settings and where the solver state
/// lives in each particle's custom words (offsets count 32-bit words; -1 = the program has no such attribute).
/// Shapes: eight numbers a Constraint Shape, as the Solve kernel reads them (center, kind, size, 0); CollideFriction is the
/// share a substep takes. LinkOffset and RestOffset are this Constraint's own words, the others the particle's. The topology draws
/// that build the links name the Constraint by its place in the list (GpuConstraintLinks).</summary>
public sealed record GpuConstraintMetadata(
    string StretchTopology, string BendTopology, string TetherTopology, int Iterations, int Substeps,
    double Compliance, double BendCompliance, double Damping, double BreakStretch,
    double CollideRadius, double CollideFriction, double TetherLength, double[][] Shapes,
    int IdOffset, int PrevOffset, int LinkOffset, int RestOffset, int InvMassOffset, int RestScaleOffset, int TensionOffset)
{
    /// <summary>Scratch the engine allocates per particle (float4s): two ping-pong position rows, two rows of link multipliers, the substep start.</summary>
    public int ScratchFloat4PerParticle { get; init; } = GpuConstraints.ScratchFloat4PerParticle;
    /// <summary>Words of the persistent Links buffer: a header of 4, then 9 a particle (gathered count and 8 entries).</summary>
    public int LinkWordsPerParticle { get; init; } = GpuConstraints.LinkWordsPerParticle;
}

/// <summary>
/// Validation, lowering and export metadata of <see cref="GpuProgram.Constraints"/>. The compiled snapshot gains
/// a Float <c>InvMass</c> (written 1 in Spawn unless the Spawn kernel writes it, as is a declared <c>RestScale</c>) and hidden custom attributes:
/// the bound spawn id + 1 (0 = not bound yet; Spawn zeroes custom words), the position at the start of the step, and for each
/// Constraint eight link words (partner spawn id + 1, bits 30 and 31 = what the link does; 0 = empty) and eight rest lengths (-1 not captured,
/// -2 broken, else the captured length). Optional Float attributes <c>RestScale</c> (read) and <c>Tension</c>
/// (written by the solver after each step) work as on CPU.
/// </summary>
public static class GpuConstraints
{
    public const string InvMassAttribute = "InvMass";
    public const string RestScaleAttribute = "RestScale";
    public const string TensionAttribute = "Tension";
    public const string ReservedPrefix = "__Constraint";
    public const string IdAttribute = "__ConstraintId";
    public const string PrevAttribute = "__ConstraintPrev";
    /// <summary>The most Constraints of one system: each needs at least one of its eight topology draws.</summary>
    public const int Maximum = 8;
    public const int MaximumLinks = 8;
    public const int MaximumIterations = 32;
    public const int MaximumSubsteps = 8;
    public const int ScratchFloat4PerParticle = 5;
    public const int LinkHeaderWords = 4, LinkWordsPerParticle = 9;
    /// <summary>Jacobi over-relaxation the engines pass as the kernel's Relaxation: each XPBD multiplier step is
    /// scaled by Relaxation / (the most live links a particle of the system has this step), as on CPU.</summary>
    public const double Relaxation = 1.5;
    /// <summary>Rest-length sentinels stored in the rest words.</summary>
    public const float NotCaptured = -1f, Broken = -2f;
    /// <summary>A link word: the partner's spawn id + 1 in the low bits, and above them what the link does (0 Stretch, 1 Bend, 2 Tether).</summary>
    public const int LinkKindShift = 30;
    public const uint LinkPartnerMask = (1u << LinkKindShift) - 1;

    // The first (half 0) or last four link words or rest lengths of a Constraint. The layout puts them in the order of the names.
    private static string LinkAttribute(int constraint, int half) => $"{ReservedPrefix}Link{constraint}_{half}";
    private static string RestAttribute(int constraint, int half) => $"{ReservedPrefix}Rest{constraint}_{half}";

    /// <summary>The attributes the solver keeps for a system with <paramref name="constraints"/> Constraints.</summary>
    public static IReadOnlyList<AttributeDeclaration> HiddenAttributes(int constraints) =>
        [new(IdAttribute, GpuType.UInt), new(PrevAttribute, GpuType.Float3), .. Enumerable.Range(0, constraints).SelectMany(k => new AttributeDeclaration[]
        {
            new(LinkAttribute(k, 0), GpuType.Float4), new(LinkAttribute(k, 1), GpuType.Float4),
            new(RestAttribute(k, 0), GpuType.Float4), new(RestAttribute(k, 1), GpuType.Float4)
        })];

    /// <summary>Link evaluations per step at full capacity (an upper bound): particles x 8 links x iterations x substeps.</summary>
    public static ulong Cost(GpuProgram program) => (program.Constraints ?? []).Aggregate(0ul, (sum, s) =>
        sum + (ulong)program.Capacity * MaximumLinks * (ulong)Math.Max(s.Iterations, 0) * (ulong)Math.Max(s.Substeps, 0));

    internal static void Validate(GpuProgram p, IReadOnlyDictionary<string, GpuType> attributes, List<GpuDiagnostic> d)
    {
        void Add(string code, string message) => d.Add(new(code, message));
        var count = p.Constraints?.Count ?? 0;
        foreach (var (id, type) in attributes)
        {
            if (!id.StartsWith(ReservedPrefix, StringComparison.Ordinal)) continue;
            var hidden = HiddenAttributes(count).FirstOrDefault(a => a.Id == id);
            if (count == 0 || hidden is null || hidden.Type != type)
                Add("ConstraintAttribute", $"Attribute names starting with '{ReservedPrefix}' are reserved for the constraint solver ('{id}').");
        }
        if (count == 0) return;
        if (attributes.TryGetValue(InvMassAttribute, out var invMass) && invMass != GpuType.Float)
            Add("ConstraintAttribute", "InvMass must be a Float attribute (1 moves freely, 0 pins the particle).");
        foreach (var (name, label) in new[] { (RestScaleAttribute, "RestScale"), (TensionAttribute, "Tension") })
            if (attributes.TryGetValue(name, out var type) && type != GpuType.Float)
                Add("ConstraintAttribute", $"{label} must be a Float attribute.");
        if (count > Maximum) Add("ConstraintCount", $"A GPU particle has at most {Maximum} Constraints.");
        foreach (var settings in p.Constraints!) Validate(settings, Add);
        if (p.Flow is not null && !p.Flow.Any(f => f?.Kind == FlowKind.Update))
            Add("ConstraintFlow", "The constraint solver runs after the Update kernel; add an Update step.");
    }

    private static void Validate(GpuConstraintSettings s, Action<string, string> Add)
    {
        if (string.IsNullOrWhiteSpace(s.StretchTopology))
            Add("ConstraintLinks", "The constraint solver needs its links: name a ◆ topology of these particles as Stretch links (for example Source → Chain → Topology Output).");
        else if (s.BendTopology.Trim() == s.StretchTopology.Trim())
            Add("ConstraintBendTopology", $"◆ {s.StretchTopology.Trim()} is both the Stretch and the Bend links. Pick a different topology for Bend, or none.");
        if (s.TetherTopology.Trim() is { Length: > 0 } tether && (tether == s.StretchTopology.Trim() || tether == s.BendTopology.Trim()))
            Add("ConstraintTetherTopology", $"◆ {tether} is the Tether links and also the Stretch or the Bend links. Pick a different topology for Tether, or none.");
        if (!Finite(s.TetherLength) || (float)s.TetherLength <= 0)
            Add("ConstraintTetherLength", "Tether length must be above 0.");
        if (s.Shapes is null)
            Add("ConstraintShapes", "The constraint solver's shapes must be a list.");
        else if (s.Shapes.Count > ConstraintShapes.Maximum)
            Add("ConstraintShapes", ConstraintShapes.TooMany($"Shape {ConstraintShapes.Maximum + 1}", "the Constraint"));
        else
            for (var index = 0; index < s.Shapes.Count; index++)
                try { ConstraintShapes.Compile(s.Shapes[index], $"Shape {index + 1} of the Constraint"); }
                catch (InvalidDataException problem) { Add("ConstraintShape", problem.Message); }
        if (!Finite(s.CollideRadius) || s.CollideRadius < 0)
            Add("ConstraintCollideRadius", "Collide radius must be 0 or more.");
        if (!Finite(s.CollideFriction) || s.CollideFriction is < 0 or > 1)
            Add("ConstraintCollideFriction", "Collide friction must be 0 to 1.");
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
    }

    private static bool Finite(double value) => double.IsFinite(value) && float.IsFinite((float)value);

    /// <summary>Adds InvMass and the hidden solver attributes; Spawn writes InvMass and a declared RestScale 1 unless authored.</summary>
    public static GpuProgram Lower(GpuProgram program)
    {
        if (program.Constraints is not { Count: > 0 } constraints) return program;
        var attributes = program.Attributes.ToList();
        if (!attributes.Any(a => a.Id == InvMassAttribute)) attributes.Add(new(InvMassAttribute, GpuType.Float));
        foreach (var hidden in HiddenAttributes(constraints.Count))
            if (!attributes.Any(a => a.Id == hidden.Id)) attributes.Add(hidden);
        var kernels = program.Kernels.ToList();
        var spawn = program.Flow.FirstOrDefault(flow => flow.Kind == FlowKind.Spawn);
        var index = spawn is null ? -1 : kernels.FindIndex(kernel => kernel.Id == spawn.Kernel);
        foreach (var name in new[] { InvMassAttribute, RestScaleAttribute })
        {
            if (index < 0 || !attributes.Any(a => a.Id == name) || kernels[index].Writes.Any(write => write.Attribute == name)) continue;
            var kernel = kernels[index];
            var used = kernel.Nodes.Select(n => n.Id).Concat(kernel.Writes.Select(w => w.Id)).ToHashSet(StringComparer.Ordinal);
            string Fresh(string stem)
            {
                var id = stem;
                for (var n = 1; used.Contains(id); n++) id = stem + "_" + n;
                used.Add(id);
                return id;
            }
            var one = new GpuNode { Id = Fresh("__constraint" + name), Op = GpuOp.Constant, Type = GpuType.Float, Value = [1] };
            kernels[index] = kernel with
            {
                Nodes = [.. kernel.Nodes, one],
                Writes = [.. kernel.Writes, new AttributeWrite(Fresh("__constraint" + name + "Write"), name, one.Id)]
            };
        }
        return program with { Attributes = attributes, Kernels = kernels };
    }

    /// <summary>The engines' dispatch contract for a lowered program: its Constraints in the order they run, or null without any.</summary>
    public static IReadOnlyList<GpuConstraintMetadata>? Metadata(GpuProgram lowered)
    {
        if (lowered.Constraints is not { Count: > 0 } constraints) return null;
        var places = GpuStoredAttributes.Record(lowered).Named;
        int Optional(string id) => places.TryGetValue(id, out var place) && place.Type == GpuType.Float ? place.Word : -1;
        int Eight(string first, string second)
        {
            var start = places[first].Word;
            return places[second].Word == start + 4 ? start
                : throw new InvalidOperationException("The link words and the rest lengths of a Constraint must be two rows, one after the other.");
        }
        return constraints.Select((s, k) =>
        {
            double[][] shapes = [.. s.Shapes.Select((shape, index) => ConstraintShapes.Compile(shape, $"Shape {index + 1}"))
                .Select(shape => (double[])[.. shape.Center, shape.Kind, .. shape.Size, 0])];
            return new GpuConstraintMetadata(s.StretchTopology.Trim(), s.BendTopology.Trim(), s.TetherTopology.Trim(), s.Iterations, s.Substeps,
                s.Compliance, s.BendCompliance, s.Damping, s.BreakStretch,
                s.CollideRadius, 1 - Math.Pow(1 - s.CollideFriction, 1.0 / s.Substeps), s.TetherLength, shapes,
                places[IdAttribute].Word, places[PrevAttribute].Word, Eight(LinkAttribute(k, 0), LinkAttribute(k, 1)),
                Eight(RestAttribute(k, 0), RestAttribute(k, 1)), places[InvMassAttribute].Word,
                Optional(RestScaleAttribute), Optional(TensionAttribute));
        }).ToArray();
    }
}
