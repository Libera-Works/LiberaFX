using System.Numerics;
using System.Text.Json.Nodes;
using LiberaFx.Converter.Gpu;

// Constraint System (#108, #193 stage C, docs/design/constraint-domain.md) on GPU particles: settings validation,
// lowering (InvMass, hidden solver words), export metadata, and a managed twin of the GpuConstraint kernels
// (Core/Shared/Shaders/GpuConstraint/GpuConstraint.lsl) that runs the sample programs step by step on
// slot-addressed buffers laid out by the compiled metadata, in float32 like the GPU. The links come from topologies the
// twin builds before Update (the first Constraint) and before each further Constraint, as an engine builds the link topology draws: a GPU Chain (ring order, younger
// next, segments past ChainBreak split) or the cloth's grid; Reset, Gather and Link then fill the link slots.
internal static partial class Program
{
    private static void VerifyConstraintModel()
    {
        // Validation.
        var rope = GpuConstraintSamples.CreateRope();
        Check(GpuCompiler.Validate(rope).Count == 0, "The rope sample validates.");
        Reject(rope with { Constraints = [rope.Constraints![0] with { StretchTopology = " " }] }, "ConstraintLinks");
        Reject(rope with { Constraints = [rope.Constraints![0] with { BendTopology = GpuConstraintSamples.Links }] }, "ConstraintBendTopology");
        Reject(rope with { Constraints = [rope.Constraints![0] with { TetherTopology = GpuConstraintSamples.Links }] }, "ConstraintTetherTopology");
        Reject(rope with { Constraints = [rope.Constraints![0] with { TetherLength = 0 }] }, "ConstraintTetherLength");
        Reject(rope with { Constraints = [rope.Constraints![0] with { Shapes = [new() { Normal = [0, 0, 0] }] }] }, "ConstraintShape");
        Reject(rope with { Constraints = [rope.Constraints![0] with { Shapes = [new() { Offset = double.NaN }] }] }, "ConstraintShape");
        Reject(rope with { Constraints = [rope.Constraints![0] with { Shapes = [new() { Shape = "cone" }] }] }, "ConstraintShape");
        Reject(rope with { Constraints = [rope.Constraints![0] with { Shapes = [new() { Shape = "sphere", Radius = -1 }] }] }, "ConstraintShape");
        Reject(rope with { Constraints = [rope.Constraints![0] with { Shapes = [.. Enumerable.Repeat(new ConstraintShapeSettings(), 9)] }] }, "ConstraintShapes");
        Check(GpuCompiler.Validate(rope with { Constraints = [rope.Constraints![0] with { Shapes = [.. Enumerable.Repeat(new ConstraintShapeSettings(), 8)] }] }).Count == 0,
            "Eight shapes are allowed.");
        Reject(rope with { Constraints = [rope.Constraints![0] with { CollideRadius = -0.1 }] }, "ConstraintCollideRadius");
        Reject(rope with { Constraints = [rope.Constraints![0] with { CollideFriction = 1.1 }] }, "ConstraintCollideFriction");
        Reject(rope with { Attributes = [.. rope.Attributes, new(GpuConstraints.TensionAttribute, GpuType.Float3)] }, "ConstraintAttribute");
        Reject(rope with { Constraints = [rope.Constraints![0] with { Iterations = 0 }] }, "ConstraintIterations");
        Reject(rope with { Constraints = [rope.Constraints![0] with { Iterations = 33 }] }, "ConstraintIterations");
        Reject(rope with { Constraints = [rope.Constraints![0] with { Substeps = 9 }] }, "ConstraintSubsteps");
        Reject(rope with { Constraints = [rope.Constraints![0] with { Compliance = -1 }] }, "ConstraintCompliance");
        Reject(rope with { Constraints = [rope.Constraints![0] with { BendCompliance = double.NaN }] }, "ConstraintCompliance");
        Reject(rope with { Constraints = [rope.Constraints![0] with { Damping = 1.5 }] }, "ConstraintDamping");
        Reject(rope with { Constraints = [rope.Constraints![0] with { BreakStretch = 1 }] }, "ConstraintBreak");
        Reject(rope with { Flow = rope.Flow.Where(f => f.Kind != FlowKind.Update).ToList(),
            Kernels = rope.Kernels.Where(k => k.Stage != KernelStage.Update).ToList() }, "ConstraintFlow");
        Reject(rope with { Attributes = [.. rope.Attributes.Where(a => a.Id != GpuConstraints.InvMassAttribute),
            new(GpuConstraints.InvMassAttribute, GpuType.Float3)], Kernels = [GpuSamples.CreateEmitter().Kernels[0], rope.Kernels[1] with { Writes = [], Nodes = [] }] },
            "ConstraintAttribute");
        var plain = GpuSamples.CreateEmitter();
        Reject(plain with { Attributes = [.. plain.Attributes, new(GpuConstraints.IdAttribute, GpuType.UInt)] }, "ConstraintAttribute");

        // Lowering and metadata.
        var compiled = GpuCompiler.Compile(rope);
        var metadata = compiled.Constraints!.Single();
        Check(compiled.Record.NamedNumbers == 1 + 1 + 3 + 8 + 8, "InvMass, id, start position, eight link words and eight rest lengths are 21 numbers.");
        Check(metadata.RestOffset + 8 <= compiled.Record.Words && metadata.LinkOffset + 8 <= compiled.Record.Words &&
            metadata.PrevOffset + 3 <= compiled.Record.Words &&
            new[] { metadata.IdOffset, metadata.InvMassOffset, metadata.PrevOffset, metadata.RestOffset, metadata.LinkOffset }.Distinct().Count() == 5,
            "Solver words are distinct and inside the particle.");
        Check(metadata is { StretchTopology: GpuConstraintSamples.Links, BendTopology: "", Iterations: 16, Substeps: 1, ScratchFloat4PerParticle: 5,
            RestScaleOffset: -1, TensionOffset: -1 } && metadata.Shapes.Length == 0, "Metadata carries the settings.");
        var withShapes = GpuCompiler.Compile(rope with
        {
            Attributes = [.. rope.Attributes, new(GpuConstraints.TensionAttribute, GpuType.Float), new(GpuConstraints.RestScaleAttribute, GpuType.Float)],
            Constraints = [rope.Constraints![0] with
            {
                Substeps = 2, CollideRadius = 0.1, CollideFriction = 0.75,
                Shapes = [new() { Normal = [0, 2, 0], Offset = -0.5 }, new() { Shape = "sphere", Center = [1, 2, 3], Radius = 4, Inside = true },
                    new() { Shape = "box", Center = [1, 2, 3], HalfSize = [4, 5, -6] }]
            }]
        }).Constraints!.Single();
        Check(withShapes.Shapes[0].SequenceEqual([0, -0.5, 0, 0, 0, 1, 0, 0]) && withShapes.Shapes[1].SequenceEqual([1, 2, 3, 5, 4, 0, 0, 0]) &&
            withShapes.Shapes[2].SequenceEqual([1, 2, 3, 2, 4, 5, 0, 0]) && withShapes.CollideRadius == 0.1 &&
            Math.Abs(withShapes.CollideFriction - 0.5) < 1e-12 && withShapes.TensionOffset >= 0 && withShapes.RestScaleOffset >= 0,
            "Shapes are written as the kernel reads them, the friction as a substep's share; Tension and RestScale attributes are found.");
        // A declared RestScale that Spawn does not write starts at 1, like InvMass (a zeroed word would shrink the links to 0).
        AttributeWrite[] RestScaleWrites(GpuProgram program) => [.. GpuConstraints.Lower(program).Kernels.SelectMany(kernel => kernel.Writes)
            .Where(write => write.Attribute == GpuConstraints.RestScaleAttribute)];
        Check(RestScaleWrites(rope).Length == 0 && RestScaleWrites(rope with { Attributes = [.. rope.Attributes, new(GpuConstraints.RestScaleAttribute, GpuType.Float)] }).Length == 1,
            "Spawn writes a declared RestScale once, and nothing when the program has none.");
        var json = JsonNode.Parse(compiled.ExportMetadataJson())!;
        Check(json["constraints"]?[0]?["restOffset"]?.GetValue<int>() == metadata.RestOffset && json["version"]!.GetValue<int>() == GpuExportMetadata.CurrentVersion,
            "The export metadata has a list of constraints (metadata version 1).");
        Check(!GpuCompiler.Serialize(rope).Contains(GpuConstraints.IdAttribute, StringComparison.Ordinal),
            "The authored program JSON keeps no hidden solver attributes.");
        Check(GpuCompiler.Compile(plain).Constraints is null && !GpuCompiler.Compile(plain).ExportMetadataJson().Contains("constraints"),
            "A program without constraints has no constraint metadata.");
        // Spawn writes InvMass = 1 when it does not write it (and keeps an authored write).
        var noInvMass = plain with { Constraints = [new GpuConstraintSettings { StretchTopology = GpuConstraintSamples.Links }] };
        var lowered = GpuConstraints.Lower(noInvMass);
        var spawn = lowered.Kernels.Single(k => k.Stage == KernelStage.Spawn);
        var write = spawn.Writes.Single(w => w.Attribute == GpuConstraints.InvMassAttribute);
        Check(spawn.Nodes.Single(n => n.Id == write.Value).Value.SequenceEqual([1.0]), "Spawn writes InvMass = 1 by default.");
        Check(GpuConstraints.Lower(rope).Kernels.Single(k => k.Stage == KernelStage.Spawn).Writes.Count(w => w.Attribute == GpuConstraints.InvMassAttribute) == 1,
            "An authored InvMass write is kept.");
        Check(GpuCompiler.Compile(noInvMass).Constraints is not null, "Constraints compile without an authored InvMass.");

        // Two Constraints (#469): 16 more words, the particle's other words are shared.
        var two = GpuCompiler.Compile(GpuConstraintSamples.CreateTwo());
        Check(two.Record.NamedNumbers == compiled.Record.NamedNumbers + 16 && two.Constraints is [var first, var second] && first.IdOffset == second.IdOffset &&
            first.PrevOffset == second.PrevOffset && first.InvMassOffset == second.InvMassOffset &&
            new[] { first.LinkOffset, first.RestOffset, second.LinkOffset, second.RestOffset }.Order().ToArray() is var words &&
            words.Zip(words.Skip(1)).All(pair => pair.Second - pair.First >= 8), "Each Constraint has link words of its own.");
        Reject(rope with { Constraints = [.. Enumerable.Repeat(rope.Constraints![0], 9)] }, "ConstraintCount");
        Reject(rope with { Constraints = [rope.Constraints![0], rope.Constraints[0] with { Damping = 2 }] }, "ConstraintDamping");

        Check(GpuConstraints.Cost(GpuConstraintSamples.CreateCloth()) == 64UL * 8 * 16, "Cost = particles x 8 links x iterations x substeps.");
    }

    private static void VerifyConstraintSolve()
    {
        // A hanging rope: the pinned ends stay put and every link stays near its rest length.
        var rope = new ConstraintTwin(GpuConstraintSamples.CreateRope(strand: 8, strands: 4), ConstraintTwin.Chain);
        rope.Run(180, 1f / 60);
        for (var s = 0; s < 4; s++)
        {
            var pin = rope.Position(s * 8);
            Check(Vector3.Distance(pin, new Vector3(0, 0, s * 0.5f)) < 1e-6f, $"Pinned particle {s * 8} stays at its spawn position.");
        }
        var worst = rope.WorstStretch();
        Console.WriteLine($"  rope worst stretch {worst:P3}, end y {rope.Position(7).Y}");
        Check(worst < 0.06f, $"A 16-iteration rope stays within 6% of its rest lengths (worst {worst:P2}).");
        Check(rope.Position(7).Y < -0.3f, "The free end hangs down under gravity.");
        Check(MathF.Abs(rope.Position(7).Z - rope.Position(8).Z) > 0.4f && rope.Slot(7, 8) < 0, "Strands do not join (the Chain breaks between 7 and 8).");
        Check(rope.Slot(3, 2) == 0 && rope.Slot(3, 4) == 1 && rope.LinkCount(0) == 1, "Link slots hold the topology's partners, sorted by spawn id.");
        Check(rope.AllFinite(), "The rope stays finite.");

        // Without the solver the same rope falls freely: the links really hold it.
        var loose = new ConstraintTwin(GpuConstraintSamples.CreateRope(strand: 8, strands: 1) with { Constraints = null }, ConstraintTwin.Chain);
        loose.Run(60, 1f / 60);
        Check(loose.Position(7).Y < -4f, "An unconstrained particle falls freely.");

        // Substeps and bend still converge; a cloth pinned along its top row hangs without tearing apart.
        var cloth = new ConstraintTwin(GpuConstraintSamples.CreateCloth(8, 8), ConstraintTwin.Grid(8));
        cloth.Run(120, 1f / 60);
        Console.WriteLine($"  cloth worst stretch {cloth.WorstStretch():P3}");
        Check(cloth.WorstStretch() < 0.1f, $"The cloth stays within 10% of its rest lengths (worst {cloth.WorstStretch():P2}).");
        Check(cloth.LinkCount(18) == 8 && cloth.Bend(18, 2) && !cloth.Bend(18, 10), "An inner cloth particle has 4 Stretch and 4 Bend links.");
        for (var column = 0; column < 8; column++)
            Check(Vector3.Distance(cloth.Position(column), new Vector3(column * 0.1f, 0, 0)) < 1e-6f, "The top row stays pinned.");
        var substepped = new ConstraintTwin(GpuConstraintSamples.CreateRope(strand: 8, strands: 1) is var r
            ? r with { Constraints = [r.Constraints![0] with { Substeps = 4, Iterations = 4, Compliance = 1e-6 }] } : r, ConstraintTwin.Chain);
        substepped.Run(120, 1f / 60);
        Check(substepped.WorstStretch() < 0.1f && substepped.AllFinite(), "Substeps with a small compliance converge.");

        // Tethers (#174): every particle of a long rope of few iterations goes no farther from its pinned root than it was born.
        ConstraintTwin Long(bool tethered, double length = 1, double? floor = null)
        {
            var source = GpuConstraintSamples.CreateRope(strand: 32, strands: 1);
            var settings = source.Constraints![0] with { Iterations = 4, TetherTopology = tethered ? "Tethers" : "", TetherLength = length,
                Shapes = floor is { } height ? [new() { Offset = height }] : [] };
            var run = new ConstraintTwin(source with { Constraints = [settings] }, twin => ConstraintTwin.Unbroken(twin)
                .Concat(tethered ? Enumerable.Range(1, 31).Select(k => (k, 0, 2)) : []));
            run.Run(180, 1f / 60);
            return run;
        }
        static float Reach(ConstraintTwin run) => Enumerable.Range(1, 31).Max(i => Vector3.Distance(run.Position(i), run.Position(0)) / (i * 0.1f));
        var (free, held, slack) = (Long(false), Long(true), Long(true, 1.2));
        Console.WriteLine($"  long rope, farthest from its root: {Reach(free):P1} without, {Reach(held):P1} with tethers, {Reach(slack):P1} with a Tether Length of 1.2");
        Check(Reach(free) > 1.3f && Reach(held) < 1.03f && Reach(slack) is > 1.05f and < 1.23f, "Tethers hold the rope at their length.");
        Check(held.AllFinite() && Vector3.Distance(held.Position(0), Vector3.Zero) < 1e-6f && held.LinkCount(0) == 1 && held.LinkCount(5) == 3 && held.LinkCount(1) == 2,
            "The root of 31 tethers keeps its one Stretch link; a pair that is Stretch and Tether is Stretch.");
        // A tether only pulls: a particle may come nearer.
        var lying = Long(true, floor: -1);
        var nearest = Enumerable.Range(2, 30).Min(i => Vector3.Distance(lying.Position(i), lying.Position(0)) / (i * 0.1f));
        Console.WriteLine($"  over a floor: nearest {nearest:P1}");
        Check(nearest < 0.99f && Reach(lying) < 1.03f, "Particles may be nearer to the root than their tethers are long.");

        // XPBD: with a soft compliance the multipliers converge to C = -alpha~ lambda, so the sag depends on the
        // compliance, not on the iteration count (the old averaged projection got stiffer with more iterations).
        float SoftSag(int iterations)
        {
            var soft = new ConstraintTwin(GpuConstraintSamples.CreateRope(strand: 8, strands: 1) is var o
                ? o with { Constraints = [o.Constraints![0] with { Iterations = iterations, Compliance = 1e-3 }] } : o, ConstraintTwin.Unbroken);
            soft.Run(240, 1f / 60);
            return soft.Position(7).Y;
        }
        var sag8 = SoftSag(8);
        var sag32 = SoftSag(32);
        Console.WriteLine($"  soft rope end y: 8 iterations {sag8}, 32 iterations {sag32}");
        Check(MathF.Abs(sag8 - sag32) < 0.02f * MathF.Abs(sag32), $"A soft rope's sag does not depend on the iteration count ({sag8} vs {sag32}).");

        // A Plane shape holds the linked particles (the pins never move).
        var floored = new ConstraintTwin(GpuConstraintSamples.CreateRope(strand: 8, strands: 1) is var f
            ? f with { Constraints = [f.Constraints![0] with { Shapes = [new() { Offset = -0.3 }] }] } : f, ConstraintTwin.Chain);
        floored.Run(180, 1f / 60);
        Check(Enumerable.Range(1, 7).All(i => floored.Position(i).Y >= -0.3f - 1e-4f) && floored.Position(7).Y < -0.29f,
            $"The rope lies on the plane (end y {floored.Position(7).Y}).");
        // A ball holds the rope its radius and the Collide radius out (the engine fixture gpu-constraint-ball).
        var draped = new ConstraintTwin(GpuConstraintSamples.CreateBall(), ConstraintTwin.Chain);
        draped.Run(120, 1f / 60);
        var gaps = Enumerable.Range(1, 7).Select(i => (draped.Position(i) - new Vector3(0.2f, -0.3f, 0)).Length() - 0.17f).ToArray();
        Console.WriteLine($"  rope over a ball: nearest {gaps.Min()}, end {draped.Position(7)}");
        Check(gaps.Min() is > -1e-3f and < 1e-2f, $"The rope lies on the ball (nearest {gaps.Min()}).");
        Check(Enumerable.Range(0, 7).All(i => MathF.Abs((draped.Position(i) - draped.Position(i + 1)).Length() - 0.1f) < 0.008f), "Its links keep their length within 8%.");

        // Two Constraints: the second one's floor wins over the first one's ball, and its links hold too (gpu-constraint-two).
        var two = new ConstraintTwin(GpuConstraintSamples.CreateTwo(), ConstraintTwin.Chain, ConstraintTwin.Chain);
        two.Run(120, 1f / 60);
        Console.WriteLine($"  two constraints: end {two.Position(7)}, worst stretch {two.WorstStretch():P3}");
        Check(Enumerable.Range(1, 7).All(i => two.Position(i).Y >= -0.4f - 1e-4f) && two.Position(7).Y < -0.39f && draped.Position(7).Y < -0.45f,
            $"The floor of the lower Constraint holds the rope's end (y {two.Position(7).Y}, without it {draped.Position(7).Y}).");
        Check(two.LinkCount(3) == 2 && two.LinkCount(3, 1) == 2 && two.WorstStretch() < 0.1f, "Both Constraints hold links of their own.");

        // Break: links rest at the distance of the birth (0.1); the push from step 3 stretches them past 1.5 x rest.
        var pairs = new ConstraintTwin(GpuConstraintSamples.CreateBreak(), ConstraintTwin.Chain);
        pairs.Run(1, 1f / 60);
        Check(pairs.LinkCount(1) == 1, "The first step's topology gives the link.");
        Check(MathF.Abs(pairs.Rest(1, 0) - 0.1f) < 1e-5f && MathF.Abs(pairs.Rest(0, 0) - 0.1f) < 1e-5f, "Both ends capture the same rest length.");
        pairs.Run(2, 1f / 60);
        Check(pairs.Rest(1, 0) == GpuConstraints.Broken && pairs.Rest(0, 0) == GpuConstraints.Broken, "Both ends break the link in the same pass.");
        pairs.Run(8, 1f / 60);
        Check(MathF.Abs(pairs.Position(1).X - 1.0f) < 1e-4f, $"After breaking the particle moves freely ({pairs.Position(1).X}).");
        Check(pairs.Rest(1, 0) == GpuConstraints.Broken, "A broken link stays broken while both ends live, even when the topology gives it again.");
        Check(Vector3.Distance(pairs.Position(0), Vector3.Zero) < 1e-6f, "The pinned end stays put.");

        // Only the second of two Constraints on the same links can break (the gpu-event-points fixture): each pair gives one broken link.
        var snap = new ConstraintTwin(GpuConstraintSamples.CreateSnap(), ConstraintTwin.PairLinks, ConstraintTwin.PairLinks);
        snap.Run(14, 1f / 60);
        Check(snap.BrokenLinks(0) == 0 && snap.BrokenLinks(1) == 0, "The pairs hold until 0.25 s.");
        snap.Run(6, 1f / 60);
        Check(snap.BrokenLinks(0) == 0 && snap.BrokenLinks(1) == 4, $"The second Constraint breaks the four links, the first none ({snap.BrokenLinks(0)}, {snap.BrokenLinks(1)}).");

        // The engine rules fixture: substeps keep the rope together; the lone particle keeps its Update velocity.
        var rules = new ConstraintTwin(GpuConstraintSamples.CreateRules(), ConstraintTwin.Chain);
        rules.Run(30, 1f / 60);
        Console.WriteLine($"  rules worst stretch {rules.WorstStretch():P3}, lone particle x {rules.Position(4).X} v {rules.Velocity(4)}");
        Check(rules.WorstStretch() < 0.08f && Vector3.Distance(rules.Position(0), Vector3.Zero) < 1e-6f, "The substepped rope holds and its pin stays.");
        Check(rules.Velocity(4) == new Vector3(1, 0, 0) && MathF.Abs(rules.Position(4).X - 0.5f) < 1e-4f,
            "A particle without a live link keeps its Update velocity and position (not solved or damped).");
        Check(rules.LinkCount(4) == 0, "The Chain does not reach the lone particle.");

        // Ids bind from the ring cursor; a recycled slot never inherits a link.
        var twin = new ConstraintTwin(GpuConstraintSamples.CreateRope(strand: 4, strands: 2), ConstraintTwin.Chain);
        twin.Run(2, 1f / 60);
        Check(twin.Rest(1, 1) > 0.09f && twin.Rest(1, 1) < 0.11f && twin.LinkCount(0) == 1, "Rest lengths are captured; an end particle has one link.");
        Check(Enumerable.Range(0, 8).All(i => twin.BoundId(i) == i), "A burst binds slot i to spawn id i.");
        // Capacity 8, cursor back at slot 0 after the burst. Slot 2 dies; the next spawns skip live slots 0 and 1
        // (ids 8 and 9 are lost) and id 10 takes slot 2.
        twin.Kill(2);
        twin.Spawn(3);
        twin.Run(1, 1f / 60, spawn: false);
        Check(twin.BoundId(2) == 10, "A recycled slot binds the new spawn id.");
        Check(twin.SlotOfId(1, 2) < 0 && twin.SlotOfId(3, 2) < 0, "No link names the dead particle's id.");
        var moved = twin.Position(1);
        twin.Run(1, 1f / 60, spawn: false);
        Check(twin.AllFinite() && twin.Position(1) != moved, "Particle 1 keeps simulating after its partners died or were recycled.");
    }

    /// <summary>
    /// Runs a constraint program like an engine: Spawn, Begin, the links of the first Constraint (a topology's pair list in slots, as the
    /// engines' link topology draws give it, through Reset, Gather and Link), Update, Solve x passes, Finish; then each further
    /// Constraint's links, Solve and Finish.
    /// </summary>
    private sealed class ConstraintTwin
    {
        private readonly GpuProgram program;
        private readonly KernelGraph spawnKernel, updateKernel;
        private readonly IReadOnlyList<GpuConstraintMetadata> constraints;
        private GpuConstraintMetadata? constraint; // the one that runs
        private readonly Func<ConstraintTwin, IEnumerable<(int A, int B, int Kind)>>[] topologies; // one a Constraint
        private readonly int capacity, stride;
        private readonly Dictionary<string, (int Offset, GpuType Type)> customs = new(StringComparer.Ordinal);
        private readonly Vector4[] positionAge, velocityLifetime, scratch;
        private readonly bool[] alive;
        private readonly uint[] custom, links;
        private uint cursor, total, pendingBurst, firstNew = 1;
        private float time;

        public ConstraintTwin(GpuProgram source, params Func<ConstraintTwin, IEnumerable<(int A, int B, int Kind)>>[] topologies)
        {
            var compiled = GpuCompiler.Compile(source);
            program = GpuConstraints.Lower(GpuGoalLowering.Lower(source));
            spawnKernel = program.Kernels.Single(k => k.Stage == KernelStage.Spawn);
            updateKernel = program.Kernels.Single(k => k.Stage == KernelStage.Update);
            constraints = compiled.Constraints ?? [];
            constraint = constraints.FirstOrDefault();
            this.topologies = topologies;
            capacity = (int)program.Capacity;
            stride = compiled.Record.Words; // the fixed attributes are in the arrays below, and their words here stay 0
            foreach (var (id, place) in compiled.Record.Named) customs[id] = place;
            positionAge = new Vector4[capacity];
            velocityLifetime = new Vector4[capacity];
            scratch = new Vector4[GpuConstraints.ScratchFloat4PerParticle * capacity];
            alive = new bool[capacity];
            custom = new uint[capacity * Math.Max(stride, 1)];
            links = new uint[GpuConstraints.LinkHeaderWords + GpuConstraints.LinkWordsPerParticle * capacity];
            pendingBurst = source.InitialBurst ?? 0;
        }

        /// <summary>The GPU Chain rule (GpuTopology.lsl): the next live slot in ring order (within 64) when it is younger
        /// (or the same age in a later slot), unless the segment is longer than ChainBreak.</summary>
        public static IEnumerable<(int A, int B, int Kind)> Chain(ConstraintTwin t) => ChainPairs(t, GpuConstraintSamples.ChainBreak);
        /// <summary>A Chain that never breaks (a single soft rope may stretch past ChainBreak).</summary>
        public static IEnumerable<(int A, int B, int Kind)> Unbroken(ConstraintTwin t) => ChainPairs(t, 0);

        private static IEnumerable<(int A, int B, int Kind)> ChainPairs(ConstraintTwin t, double maxSegment)
        {
            for (var s = 0; s < t.capacity; s++)
            {
                if (!t.alive[s]) continue;
                var next = -1;
                for (var step = 1; step <= 64 && step < t.capacity; step++)
                    if (t.alive[(s + step) % t.capacity]) { next = (s + step) % t.capacity; break; }
                if (next < 0 || next == s) continue;
                var younger = t.positionAge[next].W < t.positionAge[s].W || (t.positionAge[next].W == t.positionAge[s].W && next > s);
                if (younger && (maxSegment <= 0 || Vector3.Distance(t.Position(s), t.Position(next)) <= maxSegment)) yield return (s, next, 0);
            }
        }

        /// <summary>The cloth's Custom Topologies on a burst (rank = slot): the next in the row and the one below (Stretch),
        /// the same two away (Bend).</summary>
        public static Func<ConstraintTwin, IEnumerable<(int A, int B, int Kind)>> Grid(int width) => t => Pairs(t, width);

        /// <summary>Slots 0 and 1, 2 and 3, ... whatever their distance.</summary>
        public static IEnumerable<(int A, int B, int Kind)> PairLinks(ConstraintTwin t) => Enumerable.Range(0, t.capacity / 2).Select(k => (2 * k, 2 * k + 1, 0));
        private static IEnumerable<(int A, int B, int Kind)> Pairs(ConstraintTwin t, int width)
        {
            for (var k = 0; k < t.capacity; k++)
                foreach (var reach in new[] { 1, 2 })
                {
                    if (k % width + reach < width && k + reach < t.capacity && t.alive[k] && t.alive[k + reach]) yield return (k, k + reach, reach - 1);
                    if (k + reach * width < t.capacity && t.alive[k] && t.alive[k + reach * width]) yield return (k, k + reach * width, reach - 1);
                }
        }

        public Vector3 Position(int slot) => new(positionAge[slot].X, positionAge[slot].Y, positionAge[slot].Z);
        public Vector3 Velocity(int slot) => new(velocityLifetime[slot].X, velocityLifetime[slot].Y, velocityLifetime[slot].Z);
        public float Rest(int slot, int link) => BitConverter.UInt32BitsToSingle(custom[slot * stride + constraint!.RestOffset + link]);
        private uint LinkWord(int slot, int link) => custom[slot * stride + constraint!.LinkOffset + link];
        public long BoundId(int slot) => (long)custom[slot * stride + constraint!.IdOffset] - 1;
        /// <summary>The link slot of <paramref name="slot"/> whose partner is spawn id <paramref name="id"/>, or -1.</summary>
        public int SlotOfId(int slot, long id) => Enumerable.Range(0, 8).FirstOrDefault(l => (LinkWord(slot, l) & GpuConstraints.LinkPartnerMask) == id + 1, -1);
        /// <summary>The link slot naming the particle in <paramref name="partner"/> (bound ids = slots in a burst), or -1.</summary>
        public int Slot(int slot, int partner) => SlotOfId(slot, BoundId(partner));
        public int LinkCount(int slot, int of = 0) => Enumerable.Range(0, 8).Count(l => custom[slot * stride + constraints[of].LinkOffset + l] != 0);
        /// <summary>The links that Constraint <paramref name="of"/> broke, each counted at the end with the lower spawn id (LiberaConstraintRecordBreak).</summary>
        public int BrokenLinks(int of) => Enumerable.Range(0, capacity).Sum(slot => Enumerable.Range(0, 8).Count(l =>
            BitConverter.UInt32BitsToSingle(custom[slot * stride + constraints[of].RestOffset + l]) == GpuConstraints.Broken &&
            custom[slot * stride + constraints[of].IdOffset] < (custom[slot * stride + constraints[of].LinkOffset + l] & GpuConstraints.LinkPartnerMask)));
        public bool Bend(int slot, int partner) => Slot(slot, partner) is var l && l >= 0 && LinkWord(slot, l) >> GpuConstraints.LinkKindShift == 1;
        public void Kill(int slot) => alive[slot] = false;
        public bool AllFinite() => Enumerable.Range(0, capacity).All(i => !alive[i] || float.IsFinite(positionAge[i].X + positionAge[i].Y + positionAge[i].Z));

        /// <summary>Largest |(|d| - r) / r| over live captured links.</summary>
        public float WorstStretch()
        {
            var worst = 0f;
            for (var i = 0; i < capacity; i++)
            {
                if (!alive[i] || custom[i * stride + constraint!.IdOffset] == 0) continue;
                for (var link = 0; link < 8; link++)
                {
                    var word = LinkWord(i, link);
                    var rest = Rest(i, link);
                    if (word == 0 || rest <= 0) continue;
                    var j = PartnerSlot(word);
                    if (j < 0) continue;
                    worst = Math.Max(worst, MathF.Abs(Vector3.Distance(Position(i), Position(j)) - rest) / rest);
                }
            }
            return worst;
        }

        /// <summary>Spawns <paramref name="count"/> particles at the ring cursor (alive slots are skipped, as the GPU does).</summary>
        public void Spawn(uint count)
        {
            for (var n = 0u; n < count; n++)
            {
                var slot = (int)((cursor + n) % capacity);
                if (alive[slot]) continue;
                alive[slot] = true;
                positionAge[slot] = new(0, 0, 0, 0);
                velocityLifetime[slot] = new(0, 0, 0, 1);
                for (var c = 0; c < stride; c++) custom[slot * stride + c] = 0;
                Evaluate(spawnKernel, slot, 0);
            }
            cursor = (cursor + count) % (uint)capacity;
            total += count;
        }

        public void Run(int steps, float dt, bool spawn = true)
        {
            for (var step = 0; step < steps; step++)
            {
                if (spawn && pendingBurst > 0) { Spawn(pendingBurst); pendingBurst = 0; }
                time += dt;
                constraint = constraints.FirstOrDefault();
                if (constraint is not null)
                {
                    for (var i = 0; i < capacity; i++) Begin(i);
                    LinkUp(0);
                }
                for (var i = 0; i < capacity; i++)
                {
                    if (!alive[i]) continue;
                    positionAge[i].W += dt;
                    Evaluate(updateKernel, i, dt);
                }
                for (var k = 0; k < constraints.Count; k++)
                {
                    constraint = constraints[k];
                    if (k > 0) LinkUp(k);
                    var passes = constraint.Iterations * constraint.Substeps;
                    // Jacobi: every slot reads the previous pass and writes its own entry of the other half.
                    for (var pass = 0; pass < passes; pass++)
                        for (var i = 0; i < capacity; i++) Solve(i, (uint)pass, dt);
                    for (var i = 0; i < capacity; i++) Finish(i, (uint)passes, dt);
                }
                constraint = constraints.FirstOrDefault();
                firstNew = total + 1;
            }
        }

        // A Constraint's link topology through Reset, Gather (both ends) and Link.
        private void LinkUp(int k)
        {
            links[0] = 0;
            for (var i = 0; i < capacity; i++) links[LinkRow(i)] = 0;
            foreach (var (a, b, kind) in topologies[k](this))
            {
                var word = (uint)kind << GpuConstraints.LinkKindShift;
                if (kind != 2 || InvMass(a) > 0) Append(a, (uint)b | word);
                if (kind != 2 || InvMass(b) > 0) Append(b, (uint)a | word);
            }
            for (var i = 0; i < capacity; i++) Link(i);
        }

        private uint Word(int slot, int offset) => custom[slot * stride + offset];
        private void Store(int slot, int offset, uint value) => custom[slot * stride + offset] = value;
        private float InvMass(int slot)
        {
            var w = BitConverter.UInt32BitsToSingle(Word(slot, constraint!.InvMassOffset));
            return float.IsFinite(w) && w > 0 ? w : 0;
        }
        private bool Holds(int slot, uint idPlusOne) => alive[slot] && Word(slot, constraint!.IdOffset) == idPlusOne;
        // The partner slot a link word names when that slot still holds the partner, else -1.
        private int PartnerSlot(uint word)
        {
            var partner = (word & GpuConstraints.LinkPartnerMask) - 1;
            var j = (int)(partner % (uint)capacity);
            return Holds(j, partner + 1) ? j : -1;
        }
        private static int LinkRow(int slot) => GpuConstraints.LinkHeaderWords + slot * GpuConstraints.LinkWordsPerParticle;
        private void Append(int slot, uint entry)
        {
            var index = links[LinkRow(slot)]++;
            if (index < 8) links[LinkRow(slot) + 1 + (int)index] = entry;
        }

        // GpuConstraint.lsl LinkMain: merges the gathered partners with the link slots (sorted by partner spawn id).
        private void Link(int i)
        {
            var c = constraint!;
            if (!alive[i] || Word(i, c.IdOffset) == 0) return;
            var row = LinkRow(i);
            var fresh = new List<(uint Id, uint Kind)>();
            for (var e = 0; e < Math.Min(links[row], 8u); e++)
            {
                var entry = links[row + 1 + e];
                var slot = (int)(entry & GpuConstraints.LinkPartnerMask);
                if (slot >= capacity || slot == i || !alive[slot]) continue;
                var partner = Word(slot, c.IdOffset);
                if (partner != 0) fresh.Add((partner, entry >> GpuConstraints.LinkKindShift));
            }
            var old = new List<(uint Id, uint Kind, float Length)>();
            for (var k = 0; k < 8; k++)
            {
                var word = LinkWord(i, k);
                var rest = Rest(i, k);
                var id = word & GpuConstraints.LinkPartnerMask;
                if (word == 0 || (rest < -1.5f && !Holds((int)((id - 1) % (uint)capacity), id))) continue;
                old.Add((id, word >> GpuConstraints.LinkKindShift, rest));
            }
            var picked = fresh.Select(f => f.Id).Concat(old.Where(o => o.Length < -1.5f).Select(o => o.Id)).Distinct().OrderBy(id => id).Take(8).ToArray();
            var degree = 0u;
            for (var k = 0; k < 8; k++)
            {
                var word = 0u;
                var rest = GpuConstraints.NotCaptured;
                if (k < picked.Length)
                {
                    var id = picked[k];
                    var given = fresh.Where(f => f.Id == id).ToArray();
                    var kind = given.Length > 0 ? given.Min(f => f.Kind) : 3u;
                    foreach (var o in old.Where(o => o.Id == id))
                    {
                        rest = o.Length;
                        if (given.Length == 0) kind = o.Kind;
                    }
                    word = id | (kind << GpuConstraints.LinkKindShift);
                    if (rest > -1.5f) degree++;
                    // A link of a particle born in this step rests at the distance of the birth places.
                    if (rest == GpuConstraints.NotCaptured && Math.Max(id, Word(i, c.IdOffset)) >= firstNew &&
                        Vector3.Distance(StepStart(i), StepStart((int)((id - 1) % (uint)capacity))) is var born && float.IsFinite(born)) rest = born;
                }
                Store(i, c.LinkOffset + k, word);
                Store(i, c.RestOffset + k, BitConverter.SingleToUInt32Bits(rest));
            }
            if (degree > 0) links[0] |= 1u << (int)degree;
        }

        private void Begin(int i)
        {
            if (!alive[i]) return;
            if (Word(i, constraint!.IdOffset) == 0)
            {
                if (total == 0 || i > total - 1) return;
                var k = total - 1 - (total - 1 - (uint)i) % (uint)capacity;
                Store(i, constraint.IdOffset, k + 1);
            }
            Store(i, constraint.PrevOffset, BitConverter.SingleToUInt32Bits(positionAge[i].X));
            Store(i, constraint.PrevOffset + 1, BitConverter.SingleToUInt32Bits(positionAge[i].Y));
            Store(i, constraint.PrevOffset + 2, BitConverter.SingleToUInt32Bits(positionAge[i].Z));
        }

        private static Vector3 Xyz(Vector4 v) => new(v.X, v.Y, v.Z);
        private static bool Finite(Vector3 v) => float.IsFinite(v.X) && float.IsFinite(v.Y) && float.IsFinite(v.Z);
        private int Row(int row, int slot) => row * capacity + slot;
        private Vector3 StepStart(int slot) => new(BitConverter.UInt32BitsToSingle(Word(slot, constraint!.PrevOffset)),
            BitConverter.UInt32BitsToSingle(Word(slot, constraint.PrevOffset + 1)), BitConverter.UInt32BitsToSingle(Word(slot, constraint.PrevOffset + 2)));

        // GpuConstraint.lsl LiberaConstraintSource: pass 0 predicts substep 0, later passes read the previous half.
        private Vector3 Source(int slot, uint pass)
        {
            if (pass != 0) return Xyz(scratch[Row((int)((pass - 1) & 1), slot)]);
            var updated = Position(slot);
            if (Word(slot, constraint!.IdOffset) == 0) return updated;
            var start = StepStart(slot);
            return Finite(start) ? start + (updated - start) / Math.Max(constraint.Substeps, 1) : updated;
        }

        private float MaxDegree()
        {
            var degree = 1f;
            for (var d = 2; d <= 8; d++) if ((links[0] & (1u << d)) != 0) degree = d;
            return degree;
        }

        // GpuConstraint.lsl LiberaConstraintContact: the normal away from the solid side and the distance along it.
        private static (Vector3 Normal, float Distance) Contact(double[] shape, Vector3 position)
        {
            var size = new Vector3((float)shape[4], (float)shape[5], (float)shape[6]);
            var local = position - new Vector3((float)shape[0], (float)shape[1], (float)shape[2]);
            static Vector3 Direction(Vector3 a) => a.Length() > 1e-6f ? a / a.Length() : Vector3.UnitY;
            var inside = ((int)shape[3] & 4) != 0;
            switch ((int)shape[3] & 3)
            {
                case 0:
                    return (Direction(size), Vector3.Dot(local, Direction(size)));
                case 1:
                    return inside ? (-Direction(local), size.X - local.Length()) : (Direction(local), local.Length() - size.X);
            }
            var room = size - Vector3.Abs(local);
            var least = MathF.Min(room.X, MathF.Min(room.Y, room.Z));
            static float Sign(float v) => v < 0 ? -1 : 1;
            var face = room.X <= least ? new Vector3(Sign(local.X), 0, 0) : room.Y <= least ? new(0, Sign(local.Y), 0) : new(0, 0, Sign(local.Z));
            if (inside) return (-face, least);
            var outside = local - Vector3.Clamp(local, -size, size);
            return outside.Length() > 1e-6f ? (outside / outside.Length(), outside.Length()) : (face, -least);
        }

        private Vector3 PushOut(Vector3 x)
        {
            foreach (var shape in constraint!.Shapes)
                if (Contact(shape, x) is var contact && contact.Distance < (float)constraint.CollideRadius)
                    x += contact.Normal * ((float)constraint.CollideRadius - contact.Distance);
            return x;
        }

        private Vector3 Rub(Vector3 start, Vector3 x)
        {
            var touching = constraint!.Shapes.Select(shape => Contact(shape, x)).Where(contact => contact.Distance < (float)constraint.CollideRadius + 1e-4f).ToArray();
            if (touching.Length == 0) return x;
            var normal = touching[^1].Normal;
            var moved = x - start;
            return PushOut(x - (moved - normal * Vector3.Dot(moved, normal)) * (float)constraint.CollideFriction);
        }

        // GpuConstraint.lsl SolveMain: one Jacobi XPBD iteration with per-link multipliers (rows 2-3) and the
        // substep start (row 4; w = 1 when the particle has a live link this step).
        private void Solve(int i, uint pass, float dt)
        {
            var c = constraint!;
            var xi = Source(i, pass);
            var target = Row((int)(pass & 1), i);
            var bound = Word(i, c.IdOffset);
            if (!alive[i] || bound == 0) { scratch[target] = new(xi, 1); return; }
            var iterations = (uint)Math.Max(c.Iterations, 1);
            var firstIteration = pass % iterations == 0;
            var lastIteration = pass % iterations == iterations - 1;
            var lastPass = pass + 1 >= iterations * (uint)Math.Max(c.Substeps, 1);
            var h = dt / c.Substeps;
            var solving = float.IsFinite(dt) && dt > 0 && float.IsFinite(h) && h > 0;
            var startRow = pass == 0 ? Vector4.Zero : scratch[Row(4, i)];
            var multipliers = new float[8];
            if (!firstIteration)
                for (var link = 0; link < 8; link++) multipliers[link] = scratch[Row(2 + link / 4, i)][link % 4];
            var updated = Position(i);
            var wi = InvMass(i);
            var inverseH2 = h > 0 ? 1 / (h * h) : 0;
            var omega = (float)GpuConstraints.Relaxation / MaxDegree();
            var sum = Vector3.Zero;
            var linked = false;
            for (var link = 0; link < 8; link++)
            {
                var word = LinkWord(i, link);
                if (word == 0) continue;
                var rest = Rest(i, link);
                if (rest < -1.5f) continue;
                var j = PartnerSlot(word);
                if (j < 0) continue;
                if (rest < -0.5f)
                {
                    var captured = Vector3.Distance(updated, Position(j));
                    if (!float.IsFinite(captured)) continue;
                    rest = captured;
                    Store(i, c.RestOffset + link, BitConverter.SingleToUInt32Bits(rest));
                }
                linked = true;
                if (!solving) continue;
                var d = xi - Source(j, pass);
                var len = d.Length();
                var kind = word >> GpuConstraints.LinkKindShift;
                if (kind == 2)
                {
                    // LiberaConstraintTetherStep: the multiplier of all passes together only pulls.
                    var weight = wi + InvMass(j);
                    if (!(len > 0) || !(weight > 0)) continue;
                    var total = MathF.Min(multipliers[link] + omega * (rest * (float)c.TetherLength - len) / weight, 0);
                    sum += d * (wi * (total - multipliers[link]) / len);
                    multipliers[link] = total;
                    continue;
                }
                if (c.BreakStretch > 0 && len > rest * (float)c.BreakStretch)
                {
                    Store(i, c.RestOffset + link, BitConverter.SingleToUInt32Bits(GpuConstraints.Broken));
                    continue;
                }
                if (!(len > 0)) continue;
                var alpha = (float)(kind == 1 ? c.BendCompliance : c.Compliance) * inverseH2;
                var denominator = wi + InvMass(j) + alpha;
                if (!(denominator > 0)) continue;
                var dlambda = omega * (-(len - rest) - alpha * multipliers[link]) / denominator;
                if (!float.IsFinite(dlambda)) continue;
                multipliers[link] += dlambda;
                sum += d * (wi * dlambda / len);
            }
            scratch[Row(2, i)] = new(multipliers[0], multipliers[1], multipliers[2], multipliers[3]);
            scratch[Row(3, i)] = new(multipliers[4], multipliers[5], multipliers[6], multipliers[7]);
            if (pass == 0)
            {
                var x0 = StepStart(i);
                startRow = new(Finite(x0) ? x0 : xi, linked ? 1 : 0);
            }
            var result = xi + sum;
            if (!Finite(result)) result = xi;
            else if (solving && linked && wi > 0)
            {
                result = PushOut(result);
                if (lastIteration && c.CollideFriction > 0) result = Rub(Xyz(startRow), result);
                if (!Finite(result)) result = xi;
            }
            var advance = lastIteration && !lastPass;
            if (advance)
            {
                var predicted = result + (result - Xyz(startRow));
                startRow = new(result, startRow.W);
                if (Finite(predicted)) result = predicted;
            }
            if (pass == 0 || advance) scratch[Row(4, i)] = startRow;
            scratch[target] = new(result, 1);
        }

        // GpuConstraint.lsl FinishMain: for a particle with a live link this step, the solved position and the last
        // substep's velocity; other particles keep their Update position and velocity.
        private void Finish(int i, uint passes, float dt)
        {
            var c = constraint!;
            var h = dt / c.Substeps;
            if (passes == 0 || !(float.IsFinite(dt) && dt > 0 && float.IsFinite(h) && h > 0)) return;
            if (!alive[i] || Word(i, c.IdOffset) == 0) return;
            var startRow = scratch[Row(4, i)];
            if (!(startRow.W > 0.5f)) return;
            var x = Xyz(scratch[Row((int)((passes - 1) & 1), i)]);
            var start = Xyz(startRow);
            var time = h;
            if (!Finite(x))
            {
                x = Position(i);
                start = StepStart(i);
                time = dt;
            }
            if (time > 0 && Finite(start))
            {
                var velocity = (x - start) * ((1 - Math.Clamp((float)c.Damping, 0, 1)) / time);
                if (Finite(velocity)) velocityLifetime[i] = new(velocity, velocityLifetime[i].W);
            }
            positionAge[i] = new(x, positionAge[i].W);
        }

        // The sample kernels' ops on one particle, with the reference math; stores happen last.
        private void Evaluate(KernelGraph kernel, int slot, float dt)
        {
            var values = new Dictionary<string, float[]>(StringComparer.Ordinal);
            var nodes = kernel.Nodes.ToDictionary(node => node.Id, StringComparer.Ordinal);
            float[] Read(string attribute) => attribute switch
            {
                "Position" => [positionAge[slot].X, positionAge[slot].Y, positionAge[slot].Z],
                "Velocity" => [velocityLifetime[slot].X, velocityLifetime[slot].Y, velocityLifetime[slot].Z],
                "Age" => [positionAge[slot].W],
                "Lifetime" => [velocityLifetime[slot].W],
                _ when customs.TryGetValue(attribute, out var c) => Enumerable.Range(0, ParticleAbi.FloatComponentCount(c.Type))
                    .Select(lane => BitConverter.UInt32BitsToSingle(custom[slot * stride + c.Offset + lane])).ToArray(),
                _ => [0, 0, 0, 0]
            };
            float[] Value(string id)
            {
                if (values.TryGetValue(id, out var cached)) return cached;
                var node = nodes[id];
                var inputs = node.Inputs.Select(Value).ToArray();
                var width = ParticleAbi.FloatComponentCount(node.Type);
                float Lane(int input, int lane) => inputs[input].Length == 1 ? inputs[input][0] : inputs[input][lane];
                float[] Map(Func<int, float> lane) => Enumerable.Range(0, width).Select(lane).ToArray();
                var result = node.Op switch
                {
                    GpuOp.Constant => node.Value.Select(value => (float)value).ToArray(),
                    GpuOp.ReadAttribute => Read(node.Attribute!),
                    GpuOp.ReadUniform => node.Uniform switch
                    {
                        "deltaTime" => [dt], "time" => [time], "particleId" => [slot], "emitterPosition" => [0, 0, 0],
                        _ => throw new InvalidOperationException($"The constraint twin has no uniform {node.Uniform}.")
                    },
                    GpuOp.Add => Map(lane => Lane(0, lane) + Lane(1, lane)),
                    GpuOp.Sub => Map(lane => Lane(0, lane) - Lane(1, lane)),
                    GpuOp.Mul => Map(lane => Lane(0, lane) * Lane(1, lane)),
                    GpuOp.Div => Map(lane => Lane(1, lane) == 0 ? 0 : Lane(0, lane) / Lane(1, lane)),
                    GpuOp.Min => Map(lane => Math.Min(Lane(0, lane), Lane(1, lane))),
                    GpuOp.Max => Map(lane => Math.Max(Lane(0, lane), Lane(1, lane))),
                    GpuOp.Saturate => Map(lane => Math.Clamp(Lane(0, lane), 0, 1)),
                    GpuOp.Mod => Map(lane => CoreGpu.Scalar(GpuOp.Mod, Lane(0, lane), Lane(1, lane))),
                    GpuOp.Floor => Map(lane => CoreGpu.Scalar(GpuOp.Floor, Lane(0, lane))),
                    GpuOp.Compose => inputs.SelectMany(input => input).ToArray(),
                    GpuOp.Component => [inputs[0][node.ComponentIndex!.Value]],
                    _ => throw new InvalidOperationException($"The constraint twin does not run {node.Op}.")
                };
                values[id] = result;
                return result;
            }
            var stores = kernel.Writes.Select(write => (write.Attribute, Value: Value(write.Value))).ToArray();
            foreach (var (attribute, value) in stores)
            {
                if (attribute == "Position") positionAge[slot] = new(value[0], value[1], value[2], positionAge[slot].W);
                else if (attribute == "Velocity") velocityLifetime[slot] = new(value[0], value[1], value[2], velocityLifetime[slot].W);
                else if (attribute == "Lifetime") velocityLifetime[slot].W = value[0];
                else if (customs.TryGetValue(attribute, out var c))
                    for (var lane = 0; lane < value.Length; lane++) custom[slot * stride + c.Offset + lane] = BitConverter.SingleToUInt32Bits(value[lane]);
            }
        }
    }
}
