namespace LiberaFx.Converter.Gpu;

/// <summary>
/// Constraint programs (#108, #193) shared by the .NET tests, the engine fixtures and the docs: every particle spawns
/// in one burst (slot = spawn id), the Spawn kernel lays the strands out from <c>particleId</c>, and Update
/// applies gravity scaled by InvMass so pinned particles stay where they are. Their links are the ◆ topologies
/// <see cref="Links"/> and <see cref="BendLinks"/>.
/// </summary>
public static class GpuConstraintSamples
{
    /// <summary>Spacing between neighbours along a strand or row.</summary>
    public const double Spacing = 0.1;
    /// <summary>
    /// The ◆ topology names the samples link with (#193): the engine fixtures and the docs build them in the particle's
    /// Topology Graph. Rope, break and rules: a Chain that breaks segments longer than <see cref="ChainBreak"/>, so each
    /// strand (or pair) is its own chain. Cloth: Custom Topologies, the next particle in the row merged with the one below
    /// (Links) and the same two away (BendLinks).
    /// </summary>
    public const string Links = "Links", BendLinks = "Bend links";
    public const double ChainBreak = 0.2;

    private static readonly DslLoweringOptions Options = new()
    {
        AttributeDeclarations = ParticleAbi.Attributes.Append(new AttributeDeclaration(GpuConstraints.InvMassAttribute, GpuType.Float)).ToList()
    };

    /// <summary>
    /// <paramref name="strands"/> horizontal ropes of <paramref name="strand"/> particles along +X, 0.5 apart in Z;
    /// the first particle of each strand is pinned (InvMass 0) and the rest hang under gravity.
    /// </summary>
    public static GpuProgram CreateRope(int strand = 8, int strands = 4, bool bend = false)
    {
        var spawn = GpuDsl.Compile($$"""
            let along = mod(particleId, {{strand}});
            let row = floor(particleId / {{strand}});
            @Position = emitterPosition + float3(along * {{Spacing}}, 0, row * 0.5);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 1000;
            @Size = float2(0.03, 0.03);
            @Color = float4(1, 0.8, 0.3, 1);
            @InvMass = min(along, 1);
            """, "spawn", KernelStage.Spawn, options: Options);
        return Program("constraintRope", (uint)(strand * strands), spawn, Gravity(),
            new GpuConstraintSettings { StretchTopology = Links, BendTopology = bend ? BendLinks : "", Iterations = 16 });
    }

    /// <summary>A <paramref name="width"/> x <paramref name="rows"/> cloth in the XY plane hanging from its pinned top row.</summary>
    public static GpuProgram CreateCloth(int width = 8, int rows = 8, bool bend = true)
    {
        var spawn = GpuDsl.Compile($$"""
            let column = mod(particleId, {{width}});
            let row = floor(particleId / {{width}});
            @Position = emitterPosition + float3(column * {{Spacing}}, -row * {{Spacing}}, 0);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 1000;
            @Size = float2(0.03, 0.03);
            @Color = float4(0.4, 0.8, 1, 1);
            @InvMass = min(row, 1);
            """, "spawn", KernelStage.Spawn, options: Options);
        return Program("constraintCloth", (uint)(width * rows), spawn, Gravity(),
            new GpuConstraintSettings { StretchTopology = Links, BendTopology = bend ? BendLinks : "", Iterations = 16 });
    }

    /// <summary>
    /// Pairs: particle 0 of each pair is pinned; from the third step on (Age past 1/24 s) Update pushes particle 1
    /// +X by 6 m/s. The links rest at the distance of the birth (0.1); at 60 Hz the third step stretches them to 0.2 &gt; rest x 1.5, so both ends break them and particle 1
    /// moves freely.
    /// </summary>
    public static GpuProgram CreateBreak(int pairs = 4)
    {
        var update = GpuDsl.Compile("""
            @Position += float3(6, 0, 0) * dt * @InvMass * min(floor(@Age * 24), 1);
            """, "update", KernelStage.Update, options: Options);
        return Program("constraintBreak", (uint)(pairs * 2), PairSpawn(), update,
            new GpuConstraintSettings { StretchTopology = Links, Iterations = 4, Damping = 0, BreakStretch = 1.5 });
    }

    /// <summary>
    /// Pairs whose link snaps at 0.25 s, whatever the frame rate (the gpu-event-points fixture): from then on every step
    /// moves particle 1 of each pair 0.4 further along +X, so the first such step stretches the link from 0.1 to 0.5.
    /// Two Constraints on the same links: only the second one can break them, the first is too soft to hold anything.
    /// </summary>
    public static GpuProgram CreateSnap(int pairs = 4) => Program("constraintSnap", (uint)(pairs * 2), PairSpawn(), GpuDsl.Compile("""
        @Position += float3(0.4, 0, 0) * @InvMass * saturate((@Age - 0.25) * 100000);
        """, "update", KernelStage.Update, options: Options),
        new GpuConstraintSettings { StretchTopology = Links, Iterations = 4, Damping = 0, Compliance = 1e6 }) is var snap ? snap with
    {
        Constraints = [snap.Constraints![0], snap.Constraints[0] with { Compliance = 0, BreakStretch = 1.5 }]
    } : throw new InvalidOperationException();

    /// <summary>
    /// The CPU/GPU solver rules on an engine (docs/design/constraints.md): 5 particles, Chain strand 4, 4 substeps x
    /// 4 iterations, Damping 0.5. Particles 0-3 are a rope pinned at particle 0. Particle 4 is alone (the Chain does
    /// not reach it): it has InvMass 0 and drifts +X at 1 m/s, so with no live link the solver leaves its Update
    /// velocity (1, 0, 0) untouched; a solver that damped it would halve it every step.
    /// </summary>
    public static GpuProgram CreateRules()
    {
        var spawn = GpuDsl.Compile($$"""
            let along = mod(particleId, 4);
            let row = floor(particleId / 4);
            @Position = emitterPosition + float3(along * {{Spacing}}, 0, row * 0.5);
            @Velocity = float3(row, 0, 0);
            @Lifetime = 1000;
            @Size = float2(0.03, 0.03);
            @Color = float4(0.6, 1, 0.4, 1);
            @InvMass = min(along, 1);
            """, "spawn", KernelStage.Spawn, options: Options);
        return Program("constraintRules", 5, spawn, Gravity(),
            new GpuConstraintSettings { StretchTopology = Links, Iterations = 4, Substeps = 4, Damping = 0.5 });
    }

    /// <summary>A rope of 8 pinned at particle 0 that falls over a ball (a Constraint Shape with a Collide radius and friction).</summary>
    public static GpuProgram CreateBall() => CreateRope(strand: 8, strands: 1) is var rope ? rope with
    {
        Id = "constraintBall",
        Constraints = [rope.Constraints![0] with
        {
            CollideRadius = 0.02, CollideFriction = 0.2,
            Shapes = [new() { Shape = "sphere", Center = [0.2, -0.3, 0], Radius = 0.15 }]
        }]
    } : throw new InvalidOperationException();

    /// <summary>The ◆ of the second Topology card of <see cref="CreateTwo"/>.</summary>
    public const string SecondLinks = "Second links";

    /// <summary>Two Constraints (#469): the rope of <see cref="CreateBall"/> over the ball in the first one, and below it a second one
    /// with links of its own (<see cref="SecondLinks"/>, joined where the first one left the particles) and a floor at y = -0.4.</summary>
    public static GpuProgram CreateTwo() => CreateBall() is var ball ? ball with
    {
        Id = "constraintTwo",
        Constraints = [ball.Constraints![0], new() { StretchTopology = SecondLinks, Iterations = 8, Shapes = [new() { Offset = -0.4 }] }]
    } : throw new InvalidOperationException();

    // Pairs 0.1 apart along +X, 0.5 from one to the next in Z; the first particle of each is pinned.
    private static KernelGraph PairSpawn() => GpuDsl.Compile($$"""
        let along = mod(particleId, 2);
        let row = floor(particleId / 2);
        @Position = emitterPosition + float3(along * {{Spacing}}, 0, row * 0.5);
        @Velocity = float3(0, 0, 0);
        @Lifetime = 1000;
        @Size = float2(0.03, 0.03);
        @Color = float4(1, 0.3, 0.3, 1);
        @InvMass = along;
        """, "spawn", KernelStage.Spawn, options: Options);

    private static KernelGraph Gravity() => GpuDsl.Compile("""
        @Velocity += float3(0, -9.81, 0) * dt * @InvMass;
        @Position += @Velocity * dt;
        """, "update", KernelStage.Update, options: Options);

    private static GpuProgram Program(string id, uint count, KernelGraph spawn, KernelGraph update, GpuConstraintSettings constraint) =>
        GpuSamples.CreateEmitter(count) with
        {
            Id = id,
            InitialBurst = count,
            SpawnRate = 0,
            Attributes = Options.AttributeDeclarations!.ToList(),
            Kernels = [spawn, update],
            Constraints = [constraint]
        };
}
