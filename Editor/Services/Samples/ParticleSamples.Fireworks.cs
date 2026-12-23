using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// The fireworks, one kind of shell each: the rocket's death is the burst, the light is bigger than the thing that gives it,
// and every star throws out evenly, brakes hard, falls, changes colour and leaves glitter.
//   CpuEventFireworks: a round shell. Event Points twice: the rockets' deaths, and Emit Event of the stars and the rockets.
//   CpuPointSetFireworks: a shell thrown out round, whose stars each have a Goal on the outline of a Point Set.
//   GpuFireworks: a willow, all on the GPU (#212): stars that fall on long trails.
//   Fireworks: the shell of two Spawnable Groups; Destroy of the first spawns the second.
public static partial class ParticleSamples
{
    public const string PointSetFireworksName = "CpuPointSetFireworks";
    public const int FireworkStarsPerRocket = 130, WillowStarsPerRocket = 96;
    private static readonly double[] RocketColour = [5, 3.2, 1.4, 1];

    private static GraphSnapshot EventFireworks()
    {
        var root = new Builder();
        var sets = new Builder();
        FireRockets(root, sets, rate: .6);
        FireFlash(root, [3.2, 1.1, .4, 1]);
        // Full and round: amber at the burst, violet at the end.
        FireStars(root, sets, FireworkStarsPerRocket, [7, 2, .3, 1], [2.6, .35, 8, 1]);
        FireGlitter(root, [4.6, 3.6, 5.2, 1]);
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", sets.Graph);
        root.Comment("CpuEventFireworks · Event Points (Deaths, Emit Event) → Emission (Events so far × K) → Spawn (Point Set Sample by Spawn Index)\n" +
            "1. Rockets rise and die after 0.9 s. Event Points \"Burst\" holds the rockets that died in the last frame.\n" +
            $"2. The Emission of Sparks adds Point Set Count (Events so far) × {FireworkStarsPerRocket} to its Requested total, so each death spawns {FireworkStarsPerRocket} sparks one frame later. In Spawn, " +
            $"Point Set Sample picks vertex Floor(Spawn Index ÷ {FireworkStarsPerRocket}) of Burst, so each group starts where its rocket died. The remainder, 0 to {FireworkStarsPerRocket - 1}, gives each spark its own direction, evenly over a sphere. Flash does the same with 1 per event.\n" +
            "3. A rocket in each step, and a spark now and then, goes through Emit Event. \"Rising\" and \"Sparkle\" hold those events: the Tail and the Glitter start there.\n" +
            "1. ロケットは上昇して 0.9 秒で消えます。イベントの点「Burst」には、直前のフレームで消えたロケットが入ります。\n" +
            $"2. Sparks の Emission は、Point Set Count（これまでのイベント数）× {FireworkStarsPerRocket} を Requested total に足します。ロケットが 1 つ消えると、1 フレーム後に {FireworkStarsPerRocket} 個の火花が出ます。Spawn では Point Set Sample が Burst の頂点 " +
            $"Floor(生成インデックス ÷ {FireworkStarsPerRocket}) を選ぶので、ロケットが消えた場所から始まります。割った余り（0〜{FireworkStarsPerRocket - 1}）で、火花ごとの向きを球の上に均等に決めます。Flash は 1 イベントに 1 個で、同じしくみです。\n" +
            "3. ロケットは毎ステップ、火花はときどき、Emit Event を通ります。その点が「Rising」と「Sparkle」に入り、Tail と Glitter がそこから始まります。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    private static GraphSnapshot PointSetFireworks()
    {
        const int count = 140;
        const double reach = 5.2;
        var root = new Builder();
        var sets = new Builder();
        FireRockets(root, sets, rate: .45);
        FireFlash(root, [.9, 1.2, 3.4, 1]);
        double[] from = [5.5, 3.6, 1.5, 1], to = [5.5, 2, .8, 1];
        var spawn = new FireStage(false);
        var (read, index) = spawn.AtEvent("Burst", count);
        spawn.Set("position", read, "Position");
        var along = spawn.G.Add("Divide", "Place on the outline", ("b", "float", (double)count));
        spawn.G.Wire(index, along, "a", "value");
        var point = spawn.G.Add("PointSetCurveSample", "The shape's outline", ("pointSet", "string", "Shape"));
        spawn.G.Wire(along, point, "u");
        // The Goal: the spark's own place on the shape, around the point where its rocket died.
        var place = spawn.G.Add("MultiplyVector3", "Size of the shape", ("b", "vector3", new[] { reach, reach, reach }));
        spawn.G.Wire(point, place, "a", "position");
        spawn.Set("target", spawn.Sum(read, "Position", place, null), null);
        // Every spark leaves equally fast, so the burst opens round; only the Goal makes it a star.
        var way = spawn.G.Add("NormalizeVector3", "Straight out");
        spawn.G.Wire(point, way, "a", "position");
        spawn.Set("velocity", spawn.Scale(way, "value", spawn.Random("Speed", 4, 21, 23), "Thrown out round"), null);
        spawn.Init((2.1, 2.7), [.8, .8], .4, from);
        var update = new FireStage(true, sparkleChance: .1);
        update.ToGoal(stiffness: 16, damping: 1);
        update.Size([.8, .8], .4, 1, .6, twinkle: 5);
        update.Colour(from, to, [(0, 1), (.75, .9), (1, 0)]);
        FireSystem(root, "Outline", 1024, Emission(0, "Burst", count), spawn, update, FireMaterial(root, "Glint material", GlintMaterial));
        FireEvents(sets, "Sparkle", "Outline", "emitted");
        FireGlitter(root, [3.4, 1.9, .8, 1]);
        var knots = sets.Add("PointSetProceduralSpline", "Star outline", ("closed", "bool", true), ("knots", "string", StarKnots()));
        sets.Wire(knots, sets.Add(PointSetTable.OutputKind, "Shape", ("name", "string", "Shape")), "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", sets.Graph);
        root.Comment("CpuPointSetFireworks · a Point Set as the Goal of a burst\n" +
            $"The Attribute Graph holds the Point Set \"Shape\": a closed Procedural Spline, here a star of radius 1. Each rocket that dies spawns {count} sparks (see CpuEventFireworks). In Spawn, spark number n of its group reads the outline at " +
            $"n ÷ {count} (Sample Curve): that place, {reach} m around the burst, is its Target, and it leaves in that direction, all sparks equally fast. In Update a Spring pulls each spark to its Target. So the burst opens round from the centre and turns into the star. Glitter stays behind on the way. Change the knots for another shape.\n" +
            $"アトリビュートグラフの Point Set「Shape」は、閉じた Procedural Spline（半径 1 の星）です。消えたロケット 1 つにつき {count} 個の火花が出ます（CpuEventFireworks を参照）。Spawn では、組の中の n 番目の火花が輪郭の n ÷ {count} の位置を読みます（Sample Curve）。" +
            $"その場所（破裂した点のまわり {reach} m）が Target で、全員が同じ速さでその向きへ飛び出します。Update では Spring が火花を Target へ引きます。中央から丸く開き、飛びながら星の形になります。通った道には Glitter が残ります。点を動かせば別の形になります。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // #212: GpuFireworks. The rockets, their deaths, the stars, their trails and the glitter never reach the CPU.
    private static GraphSnapshot GpuWillow()
    {
        var root = new Builder();
        var rockets = FireGpu(root, "Rockets", 16, ParticleEmission.Create(Guid.NewGuid(), .4, 1), """
            @Position = emitterPosition + float3(random(@Seed + 1u) * 10 - 5, 0, random(@Seed + 2u) * 4 - 2);
            @Velocity = float3(random(@Seed + 3u) * 3 - 1.5, 19 + random(@Seed + 4u) * 3, 0);
            @Lifetime = 0.9;
            @Size = float2(3.2, 3.2);
            @Color = float4(5, 3.4, 1.2, 1);
            """, """
            @Velocity += float3(0, -21, 0) * dt;
            @Position += @Velocity * dt;
            """);
        root.SetParameter(rockets, TopologyLayer.ProducerParameter, "string", "Rockets");
        var flash = FireGpu(root, "Flash", 8, OnEvents("Burst", 1), """
            let at = pointSetSample("Burst:vertex", floor(spawnIndex));
            @Position = pointSetRead("Position", at);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 0.75;
            @Size = float2(11, 11);
            @Color = float4(3, 1.7, 0.5, 1);
            """, """
            @Color.a = pow(saturate(1 - @Age / @Lifetime), 5);
            """);
        var stars = FireGpu(root, "Stars", 1024, OnEvents("Burst", WillowStarsPerRocket), FormattableString.Invariant($"""
            let at = pointSetSample("Burst:vertex", floor(spawnIndex / {WillowStarsPerRocket}));
            let number = spawnIndex - floor(spawnIndex / {WillowStarsPerRocket}) * {WillowStarsPerRocket};
            let height = 1 - (2 * number + 1) / {WillowStarsPerRocket};
            let radius = sqrt(1 - height * height);
            let angle = number * 2.399963;
            @Position = pointSetRead("Position", at);
            @Velocity = float3(cos(angle) * radius, height, sin(angle) * radius) * (11.5 + random(@Seed + 1u) * 2.5);
            @Lifetime = 2 + random(@Seed + 2u) * 0.8;
            @Size = float2(0.3, 0.3);
            @Color = float4(7, 3.7, 0.95, 1);
            @Custom0 = random(@Seed + 3u);
            """), """
            @Velocity = @Velocity * exp(-1.75 * dt) + float3(0, -4.8, 0) * dt;
            @Position += @Velocity * dt;
            let part = saturate(@Age / @Lifetime);
            @Color = float4(lerp(7, 4.2, part), lerp(3.7, 1.5, part), lerp(0.95, 0.3, part), 1 - part * part);
            let turns = @Age * 3 + @Custom0;
            let fired = emitEvent(floor(turns) - floor(turns - dt * 3));
            """);
        root.SetParameter(stars, TopologyLayer.ProducerParameter, "string", "Stars");
        var glitter = FireGpu(root, "Glitter", 2048, OnEvents("Sparkle", 1), """
            let at = pointSetSample("Sparkle:vertex", floor(spawnIndex));
            @Position = pointSetRead("Position", at);
            @Velocity = float3(random(@Seed + 1u) - 0.5, random(@Seed + 2u) - 0.5, random(@Seed + 3u) - 0.5) * 0.6;
            @Lifetime = 0.35 + random(@Seed + 4u) * 0.5;
            @Size = float2(0.34, 0.34);
            @Color = float4(6, 3.6, 1.2, 1);
            """, """
            @Velocity += float3(0, -0.7, 0) * dt;
            @Position += @Velocity * dt;
            @Color.a = 1 - saturate(@Age / @Lifetime);
            """);
        var glint = FireMaterial(root, "Glint material", GlintMaterial);
        root.WireGpu(glint, rockets);
        root.WireGpu(glint, stars);
        root.WireGpu(glint, glitter);
        root.WireGpu(FireMaterial(root, "Soft glow material", SoftMaterial), flash);
        var trail = FireMaterial(root, "Trail material", TrailFireMaterial);
        FireTrails(root, stars, trail);
        var sets = new Builder();
        FireEvents(sets, "Burst", "Rockets", "death");
        FireEvents(sets, "Sparkle", "Stars", "emitted");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", sets.Graph);
        root.Comment("GpuFireworks (#212) · GPU Rockets die → Burst (GPU Event Points) → GPU Stars, born on the GPU\n" +
            $"A willow: the stars fall on long trails. The Emission of Stars counts Burst (Events so far × {WillowStarsPerRocket}), so each rocket that dies spawns {WillowStarsPerRocket} stars on the GPU, with no CPU in between. In Spawn, " +
            $"Floor(Spawn Index ÷ {WillowStarsPerRocket}) picks the rocket's death and the remainder gives the direction. Each star's Topology graph keeps a Trail that the GPU Ribbon Renderer draws. Three times a second a star goes through Emit Event, and the Glitter is born there.\n" +
            $"柳の花火です。星が長い尾を引いて落ちます。Stars の Emission が Burst を数える（これまでのイベント数 × {WillowStarsPerRocket}）ので、GPU のロケットが 1 つ消えるたびに、CPU を通さずに {WillowStarsPerRocket} 個の星が GPU で生まれます。Spawn では " +
            $"Floor(生成インデックス ÷ {WillowStarsPerRocket}) が消えたロケットを選び、割った余りが向きになります。星の Topology グラフの Trail を GPU Ribbon Renderer が描きます。星は 1 秒に 3 回 Emit Event を通り、そこで Glitter が生まれます。");
        return root.Graph with { AutoDestroyWhenIdle = false };

        static GraphNodeSnapshot OnEvents(string set, int each) =>
            ParticleEmission.Create(Guid.NewGuid(), 0, 0) with { ChildGraph = Emission(0, set, each) };
    }

    private static Guid FireGpu(Builder root, string name, uint capacity, GraphNodeSnapshot emission, string spawn, string update)
    {
        var program = GpuSamples.CreateEmitter(capacity) with
        {
            Id = "fireworks" + name, Kernels = [GpuDsl.Compile(spawn, "spawn", KernelStage.Spawn), GpuDsl.Compile(update, "update", KernelStage.Update)]
        };
        var child = new GraphSnapshot([emission], []);
        var state = GpuParticleEditorService.WithEmissionDefaults(new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } }, child);
        return root.AddChild("GpuParticle", name, child,
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
    }

    // A Trail of each star drawn by a GPU Ribbon Renderer, thinner and darker toward its old end.
    private static void FireTrails(Builder root, Guid system, Guid material)
    {
        var particle = GraphLayers.EnsureParticleTopology(root.Node(system), out var container);
        var source = container.ChildGraph!.Nodes.Single(node => node.Kind == TopologyLayer.SourceKind);
        var rules = new Builder();
        var rule = rules.Add(TopologyLayer.TrailKind.Value, "Trail of each star", ("points", "int", 64), ("maxAge", "float", 1.1),
            ("tailWidth", "float", 1d), ("tailAlpha", "float", 1d));
        rules.Wire(rule, rules.Add(TopologyLayer.OutputKind.Value, "Topology Output", (TopologyLayer.OutputParameter, "string", "Trails")), TopologyLayer.DrawPort);
        var made = rules.Graph;
        var topology = new GraphSnapshot([source, .. made.Nodes.Select(node => node with { Y = node.Y + 200 })],
            [new(source.Id, rule, TopologyLayer.DrawPort), .. made.Connections]);
        var flow = new Builder();
        flow.Add(RibbonRendererSchema.GpuKindName, "GPU Ribbon Renderer", (TopologyLayer.DrawParameter, "string", "Trails"), ("width", "float", 2.6));
        var card = flow.Graph.Nodes.Single();
        var ribbon = card with { X = 720, Y = 600, ChildGraph = TaperAlongRibbon(card.ChildGraph!) };
        var child = particle.ChildGraph!;
        child = Builder.WithRendererInputs(child with
        {
            Nodes = [.. child.Nodes.Select(node => node.Id == container.Id ? container with { ChildGraph = topology } : node), ribbon]
        });
        root.Replace(system, particle with { ChildGraph = child });
        var pin = child.Connections.Single(edge => edge.TargetNodeId == ribbon.Id && edge.TargetPortId == RendererInputs.MaterialPort).SourceNodeId;
        root.Wire(material, system, CpuParticleSchema.PortId(pin), "value");
    }

    // Two Spawnable Groups: "Launch" (a rocket, 1.2 s) hands its end point to "Burst" when it is destroyed. A Sequence and a
    // Delay spawn Launch a second time (docs/site/fireworks.md reads this graph).
    private static GraphSnapshot Fireworks()
    {
        const double rise = 1.2, height = 9.5, wait = .7;
        var root = new Builder();
        var start = root.Add("OnStart", "Ignite");
        var split = root.Add("Sequence", "Split the cue");
        var delay = root.Add("Delay", "Wait 0.7 seconds", ("seconds", "float", wait));

        var launch = new Builder();
        launch.Add("LifeTime", "Launch duration", ("seconds", "float", rise));
        var owner = launch.Add(OwnerMatrixLowering.KindName, "Owner Matrix");
        var end = launch.Add("Transform", "Launch end point", ("position", "vector3", new[] { 0, height, 0 }));
        launch.Wire(owner, end, "parent", "value");
        launch.Wire(end, launch.Add(SpawnInputMatrixLowering.OutputKindName, "Burst centre"), "a", "value");
        var up = new FireStage(false);
        // Slows to a stop at the end point: v = 2 h / t, g = −v / t.
        up.AtEmitter(null, up.G.Add("FloatX3", "Launch velocity", ("value", "vector3", new[] { 0, 2 * height / rise, 0 })));
        up.Init((rise, rise), [3.2, 3.2], 0, RocketColour);
        var rising = new FireStage(true);
        rising.Move(0, -2 * height / (rise * rise));
        rising.Size([3.2, 3.2], 0, 1, .7);
        rising.Colour(RocketColour, RocketColour, [(0, 1), (.9, 1), (1, 0)]);
        var rocket = FireSystem(launch, "Rocket", 4, ParticleEmission.Create(Guid.NewGuid(), 0, 1).ChildGraph!, up, rising,
            FireMaterial(launch, "Glint material", GlintMaterial));
        launch.Wire(owner, rocket, "emitterMatrix", "value");
        var launchGroup = root.AddChild("SpawnableGroup", "Launch", launch.Graph);

        var burst = new Builder();
        burst.Add("LifeTime", "Burst duration", ("seconds", "float", 2.5));
        var anchor = burst.Add(InstanceMatrixLowering.KindName, "Burst centre (Instance Matrix)");
        double[] blue = [.5, 2.2, 7, 1], green = [1.2, 7, 1.6, 1], white = [1.4, 2, 3.2, 1];
        var glow = new FireStage(false);
        glow.AtEmitter(null, null);
        glow.Init((.75, .75), [12, 12], 0, white);
        var fades = new FireStage(true);
        fades.Size([12, 12], 0, .45, 1.15);
        fades.Colour(white, white, FlashFade);
        var flash = FireSystem(burst, "Flash", 4, ParticleEmission.Create(Guid.NewGuid(), 0, 1).ChildGraph!, glow, fades,
            FireMaterial(burst, "Soft glow material", SoftMaterial));
        var thrown = new FireStage(false);
        var number = thrown.G.Add("CpuParticleSpawnIndex", "Spawn Index");
        thrown.AtEmitter(null, thrown.Scale(thrown.EvenDirection(number, FireworkStarsPerRocket), null, thrown.Random("Speed", 4, 35.5, 40.5), "Thrown out"));
        thrown.Init((1.3, 1.9), [.66, .66], .25, blue);
        var falls = new FireStage(true);
        falls.Move(6.8, -2.6);
        falls.Size([.66, .66], .25, 1, .55);
        falls.Colour(blue, green, [(0, 1), (.45, .9), (.8, .35), (1, 0)]);
        var stars = FireSystem(burst, "Stars", 256, ParticleEmission.Create(Guid.NewGuid(), 0, FireworkStarsPerRocket).ChildGraph!, thrown, falls,
            FireMaterial(burst, "Streak material", StreakFireMaterial), stretch: .24);
        burst.Wire(anchor, flash, "emitterMatrix", "value");
        burst.Wire(anchor, stars, "emitterMatrix", "value");
        var burstGroup = root.AddChild("SpawnableGroup", "Burst", burst.Graph);

        root.Wire(start, split, "signal", "then");
        root.Wire(split, launchGroup, "spawn", "then_0");
        root.Wire(split, delay, "signal", "then_1");
        root.Wire(delay, launchGroup, "spawn", "then");
        root.Wire(launchGroup, burstGroup, "spawn", "destroy");
        root.Wire(launchGroup, burstGroup, InstanceMatrixLowering.PortId, SpawnableGroupSchema.OutputPortId(
            launch.Graph.Nodes.Single(node => node.Kind.Value == SpawnInputMatrixLowering.OutputKindName).Id));
        root.Comment("Fireworks · two rockets, two Spawnable Groups\n" +
            "On Start goes into a Sequence. Its output 1 spawns Launch, a rocket that rises for 1.2 s; output 2 waits 0.7 s in a Delay and spawns Launch once more. When a Launch ends, its Destroy (natural) spawns Burst, and its Group Output (Matrix) \"Burst centre\" becomes Burst's Instance Matrix. " +
            $"Inside Burst that matrix is the Emitter Matrix of the Flash and the {FireworkStarsPerRocket} Stars, so they start where the rocket ended. Preview: 60 FPS, frames 0–270.\n" +
            "On Start は Sequence につながります。出力 1 が Launch（1.2 秒上昇するロケット）を生成し、出力 2 は Delay で 0.7 秒待ってから、もう一度 Launch を生成します。Launch が終わると、その Destroy (natural) が Burst を生成し、Group 出力（Matrix）「Burst centre」が Burst の Instance Matrix になります。" +
            $"Burst の中では、その行列が Flash と Stars（{FireworkStarsPerRocket} 個）の Emitter Matrix なので、ロケットが終わった所から始まります。プレビュー：60 FPS、0〜270 フレーム。");
        return root.Graph;
    }

    // Rockets: rise for 0.9 s; each step leaves an event for the Tail, the death is the Burst.
    private static void FireRockets(Builder root, Builder sets, double rate)
    {
        var spawn = new FireStage(false);
        spawn.AtEmitter(spawn.G.Add("RandomVector3", "Mortars", ("sampleIndex", "float", 2d), ("min", "vector3", new double[] { -5, 0, -2 }), ("max", "vector3", new double[] { 5, 0, 2 })),
            spawn.G.Add("RandomVector3", "Launch velocity", ("sampleIndex", "float", 3d), ("min", "vector3", new[] { -1.5, 19, -.5 }), ("max", "vector3", new[] { 1.5, 22, .5 })));
        spawn.Init((.9, .9), [3.2, 3.2], 0, RocketColour);
        var update = new FireStage(true, emitEveryStep: true);
        update.Move(0, -21);
        update.Size([3.2, 3.2], 0, 1, .75);
        update.Colour(RocketColour, RocketColour, [(0, 1), (.94, 1), (1, 0)]); // out a blink before the burst
        var glint = FireMaterial(root, "Rocket material", GlintMaterial);
        FireSystem(root, "Rockets", 16, ParticleEmission.Create(Guid.NewGuid(), rate, 1).ChildGraph!, spawn, update, glint);
        FireEvents(sets, "Burst", "Rockets", "death");
        FireEvents(sets, "Rising", "Rockets", "emitted");

        var tail = new FireStage(false);
        var (position, _) = tail.AtEvent("Rising", 2);
        var back = tail.Scale(position, "Normal", tail.Random("Back along the path", 5, -.33, 0), "Between two steps");
        tail.Set("position", tail.Sum(position, "Position", back, null), null);
        tail.Set("velocity", tail.G.Add("RandomVector3", "Drift", ("sampleIndex", "float", 7d), ("min", "vector3", new[] { -.3, -.5, -.3 }), ("max", "vector3", new[] { .3, .1, .3 })), "value");
        tail.Init((.22, .62), [.34, .34], .7, RocketColour);
        var fall = new FireStage(true);
        fall.Move(1, -1.2);
        fall.Size([.34, .34], .7, 1, .3);
        fall.Colour(RocketColour, [RocketColour[0], RocketColour[1] * .6, RocketColour[2] * .5, 1], [(0, .9), (.5, .6), (1, 0)]);
        FireSystem(root, "Tail", 512, Emission(0, "Rising", 2), tail, fall, glint);
    }

    private static readonly (double, double)[] FlashFade = [(0, .35), (.06, 1), (.2, .16), (.5, .05), (1, 0)];

    private static void FireFlash(Builder root, double[] colour)
    {
        var spawn = new FireStage(false);
        spawn.Set("position", spawn.AtEvent("Burst", 1).Read, "Position");
        spawn.Init((.75, .75), [13, 13], 0, colour);
        var update = new FireStage(true);
        update.Size([13, 13], 0, .45, 1.15);
        update.Colour(colour, colour, FlashFade);
        FireSystem(root, "Flash", 8, Emission(0, "Burst", 1), spawn, update, FireMaterial(root, "Soft glow material", SoftMaterial));
    }

    private static void FireStars(Builder root, Builder sets, int count, double[] from, double[] to)
    {
        var spawn = new FireStage(false);
        var (read, index) = spawn.AtEvent("Burst", count);
        spawn.Set("position", read, "Position");
        spawn.Set("velocity", spawn.Scale(spawn.EvenDirection(index, count), null, spawn.Random("Speed", 4, 35.5, 40.5), "Thrown out"), null);
        spawn.Init((1.15, 1.5), [.66, .66], .25, from);
        var update = new FireStage(true, sparkleChance: .06);
        update.Move(6.8, -2.6);
        update.Size([.66, .66], .25, 1, .55);
        update.Colour(from, to, [(0, 1), (.45, .9), (.8, .35), (1, 0)]);
        FireSystem(root, "Sparks", 1024, Emission(0, "Burst", count), spawn, update, FireMaterial(root, "Streak material", StreakFireMaterial), stretch: .24);
        FireEvents(sets, "Sparkle", "Sparks", "emitted");
    }

    private static void FireGlitter(Builder root, double[] colour)
    {
        var spawn = new FireStage(false);
        spawn.Set("position", spawn.AtEvent("Sparkle", 1).Read, "Position");
        spawn.Set("velocity", spawn.G.Add("RandomVector3", "Drift", ("sampleIndex", "float", 7d), ("min", "vector3", new[] { -.3, -.3, -.3 }), ("max", "vector3", new[] { .3, .3, .3 })), "value");
        spawn.Init((.45, 1.1), [.4, .4], .6, colour);
        var update = new FireStage(true);
        update.Move(.5, -.7);
        update.Size([.4, .4], .6, 1, .7, twinkle: 9);
        update.Colour(colour, colour, [(0, 1), (.6, .8), (1, 0)]);
        FireSystem(root, "Glitter", 4096, Emission(0, "Sparkle", 1), spawn, update, FireMaterial(root, "Glitter material", GlintMaterial));
    }

    private static void FireEvents(Builder sets, string set, string system, string events)
    {
        var points = sets.Add(PointSetTable.EventsKind, set + " events", ("system", "string", system), ("events", "string", events));
        sets.Wire(points, sets.Add(PointSetTable.OutputKind, set, ("name", "string", set)), "model", "points");
    }

    private static Guid FireMaterial(Builder graph, string name, ProceduralRecipe recipe) => graph.AddProcedural("ProceduralMaterial", name, recipe);

    private static Guid FireSystem(Builder graph, string name, int capacity, GraphSnapshot emission, FireStage spawn, FireStage update, Guid material, double stretch = 0)
    {
        var particle = new Builder();
        particle.AddChild("ParticleEmission", "Emission", emission);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.G.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.G.Graph);
        var slot = particle.Add("CpuParticleInputMaterial", "Material");
        var sprite = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        var render = stretch > 0 ? WithStretch(RenderGraphPresets.Apply(sprite.Kind, null, RenderGraphPresets.StretchBySpeed), stretch) : RenderGraphSchema.CreateDefault(sprite.Kind);
        particle.Wire(slot, particle.AddChild("CpuParticleSpriteDraw", "CPU Sprite Renderer", render), "material", "value");
        var node = graph.AddChild("CpuParticle", name, particle.Graph, ("capacity", "int", capacity));
        graph.Wire(material, node, CpuParticleSchema.PortId(slot), "value");
        return node;
    }

    // The Stretch by Speed preset with another length per m/s.
    private static GraphSnapshot WithStretch(GraphSnapshot graph, double stretch) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.Parameters?.Any(value => value.Id == "b" && value.Value.ValueKind == JsonValueKind.Number &&
            value.Value.GetDouble() == RenderGraphPresets.DefaultStretchPerSpeed) == true
            ? node with { Parameters = [new("b", "float", JsonSerializer.SerializeToElement(stretch))] } : node)]
    };

    // A Spawn or Update card of a firework's system: the standard modules, plus the parts that have no module yet.
    private sealed partial class FireStage
    {
        public readonly Builder G = new();
        private readonly Guid _output;
        private readonly Guid _input;
        public Guid In => _input;
        public Guid Out => _output;

        public FireStage(bool update, bool emitEveryStep = false, double sparkleChance = 0)
        {
            var entry = G.Add("CpuParticleStageEvent", update ? "Update" : "Spawn");
            _output = G.Add("CpuParticleAttributesOutput", update ? "Update output" : "Spawn output");
            if (update) _input = G.Add("CpuParticleAttributesInput", "Particle attributes");
            if (emitEveryStep)
            {
                var emit = G.Add("CpuParticleEmitEvent", "Emit Event every step");
                G.Wire(entry, emit, "signal", "then");
                G.Wire(emit, _output, "signal", "then");
            }
            else G.Wire(entry, _output, "signal", "then");
            if (sparkleChance <= 0) return;
            // Another random number each step: the sample index is the step count.
            var steps = G.Add("Multiply", "Age in steps", ("b", "float", 60d));
            G.Wire(_input, steps, "a", "age");
            var step = G.Add("Floor", "Step");
            G.Wire(steps, step, "a");
            var chance = G.Add("RandomFloat", "Chance", ("min", "float", 0d), ("max", "float", 1d));
            G.Wire(step, chance, "sampleIndex", "value");
            var now = G.Add("Compare", "Now and then", ("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 0),
                ("mode", "enum:e9778c40-209b-4ce8-918d-35c000000011", 1));
            var past = G.Add("Subtract", "Chance − limit", ("b", "float", sparkleChance)); // Compare has no typed B
            G.Wire(chance, past, "a", "value");
            G.Wire(past, now, "a");
            G.Wire(now, G.Add("CpuParticleEmitEvent", "Leaves a spark"), "signal", "event");
        }

        public void Set(string attribute, Guid source, string? port) => G.Wire(source, _output, attribute, port);

        // Starts at the system's Emitter Matrix.
        public void AtEmitter(Guid? offset, Guid? velocity)
        {
            var emitter = G.Add("CpuParticleEmitterInput", "Emitter Input");
            var position = G.Add("TransformPoint", "Place at the emitter", ("point", "vector3", new double[] { 0, 0, 0 }));
            G.Wire(emitter, position, "matrix", "matrix");
            if (offset is { } away) G.Wire(away, position, "point", "value");
            Set("position", position, "value");
            if (velocity is not { } moving) return;
            var turned = G.Add("TransformDirection", "Turn with the emitter");
            G.Wire(emitter, turned, "matrix", "matrix");
            G.Wire(moving, turned, "direction", G.Node(moving).Kind.Value == "RandomVector3" ? "value" : null);
            Set("velocity", turned, "value");
        }

        // The event this particle belongs to (K particles an event) and its own number among the K.
        public (Guid Read, Guid Index) AtEvent(string set, int each)
        {
            var index = G.Add("CpuParticleSpawnIndex", "Spawn Index");
            var group = G.Add("Divide", $"÷ {each} per event", ("b", "float", (double)each));
            G.Wire(index, group, "a", "value");
            var floor = G.Add("Floor", "Event index");
            G.Wire(group, floor, "a");
            var sample = G.Add("PointSetSample", "Its event", ("pointSet", "string", set), ("domain", "string", "vertex"), ("indexMode", "string", "clamp"));
            G.Wire(floor, sample, "index", "value");
            var read = G.Add("PointSetRead", "Event values");
            G.Wire(sample, read, "location", "location");
            var own = G.Add("Modulo", "Own number", ("b", "float", (double)each));
            G.Wire(index, own, "a", "value");
            return (read, own);
        }

        // Golden angle: `count` directions evenly over a sphere.
        public Guid EvenDirection(Guid index, int count)
        {
            var down = G.Add("Multiply", "Two steps of height", ("b", "float", -2d / count));
            G.Wire(index, down, "a", "value");
            var height = G.Add("Add", "Height", ("b", "float", 1 - 1d / count));
            G.Wire(down, height, "a");
            var square = G.Add("Multiply", "Height²");
            G.Wire(height, square, "a"); G.Wire(height, square, "b");
            var rest = G.Add("Subtract", "1 − height²", ("a", "float", 1d));
            G.Wire(square, rest, "b");
            var radius = G.Add("Sqrt", "Radius at that height");
            G.Wire(rest, radius, "a");
            var angle = G.Add("Multiply", "Golden angle", ("b", "float", 2.399963));
            G.Wire(index, angle, "a", "value");
            Guid Side(string kind)
            {
                var wave = G.Add(kind, kind);
                G.Wire(angle, wave, "a");
                var side = G.Add("Multiply", kind + " × radius");
                G.Wire(wave, side, "a", "value"); G.Wire(radius, side, "b", "value");
                return side;
            }
            var direction = G.Add("ComposeVector3", "Even direction");
            G.Wire(Side("Cos"), direction, "x"); G.Wire(height, direction, "y"); G.Wire(Side("Sin"), direction, "z");
            var loose = G.Add("RandomVector3", "A little loose", ("sampleIndex", "float", 9d), ("min", "vector3", new[] { -.09, -.09, -.09 }), ("max", "vector3", new[] { .09, .09, .09 }));
            return Sum(direction, "value", loose, "value");
        }

        public Guid Random(string name, double sample, double min, double max) =>
            G.Add("RandomFloat", name, ("sampleIndex", "float", sample), ("min", "float", min), ("max", "float", max));

        public Guid Scale(Guid vector, string? port, Guid random, string name)
        {
            var three = G.Add("ScalarToVector3", name + " ×3");
            G.Wire(random, three, "a", "value");
            var scaled = G.Add("MultiplyVector3", name);
            G.Wire(vector, scaled, "a", port); G.Wire(three, scaled, "b");
            return scaled;
        }

        public Guid Sum(Guid a, string? aPort, Guid b, string? bPort)
        {
            var sum = G.Add("AddVector3", "Sum");
            G.Wire(a, sum, "a", aPort); G.Wire(b, sum, "b", bPort);
            return sum;
        }

        public void Init((double Min, double Max) life, double[] size, double random, double[] colour)
        {
            var init = G.Module(CpuParticleModuleLibrary.InitializeParticleId, null, ("Life Min", life.Min), ("Life Max", life.Max),
                ("Size", size), ("Size Random", random), ("Color", colour));
            Set("life", init.Node.Id, init.Out("Life")); Set("size", init.Node.Id, init.Out("Size")); Set("color", init.Node.Id, init.Out("Color"));
        }

        public void Move(double drag, double gravity, (double Strength, double Frequency)? noise = null)
        {
            var (moving, port) = (_input, "velocity");
            if (noise is { } wind)
            {
                var force = G.Module(CpuParticleModuleLibrary.NoiseForceId, null, ("Strength", wind.Strength), ("Frequency", wind.Frequency));
                G.Wire(_input, force.Node.Id, force.In("Position"), "position");
                G.Wire(moving, force.Node.Id, force.In("Velocity"), port);
                G.Wire(_input, force.Node.Id, force.In("Delta"), "stepDelta");
                (moving, port) = (force.Node.Id, force.Out("Velocity"));
            }
            if (drag > 0)
            {
                var brake = G.Module(CpuParticleModuleLibrary.DragId, null, ("Drag", drag));
                G.Wire(moving, brake.Node.Id, brake.In("Velocity"), port);
                G.Wire(_input, brake.Node.Id, brake.In("Delta"), "stepDelta");
                (moving, port) = (brake.Node.Id, brake.Out("Velocity"));
            }
            var motion = G.Add("CpuParticleIntegrateMotion", "Move", ("acceleration", "vector3", new[] { 0, gravity, 0 }));
            G.Wire(_input, motion, "position", "position"); G.Wire(moving, motion, "velocity", port); G.Wire(_input, motion, "delta", "stepDelta");
            Set("position", motion, "position"); Set("velocity", motion, "velocity");
        }

        // Pulled to the stored Target, or to a point worked out each step; Damping Ratio 1 stops there without swinging past.
        public void ToGoal(double stiffness, double damping, Guid? target = null)
        {
            var spring = G.Add("CpuParticleSpring", "Spring to the goal", ("goal", "enum:d39718f6-2089-493a-90b6-b9cab4dafad2", 0),
                ("stiffness", "float", stiffness), ("dampingRatio", "float", damping));
            if (target is { } point) G.Wire(point, spring, "target", "value");
            var motion = G.Add("CpuParticleIntegrateMotion", "Move");
            G.Wire(_input, motion, "position", "position"); G.Wire(_input, motion, "velocity", "velocity");
            G.Wire(_input, motion, "delta", "stepDelta"); G.Wire(spring, motion, "acceleration", "acceleration");
            Set("position", motion, "position"); Set("velocity", motion, "velocity");
        }

        public void Size(double[] size, double random, double start, double end, double twinkle = 0)
        {
            var sized = G.Module(CpuParticleModuleLibrary.SizeOverLifeId, null, ("Size", size), ("Size Random", random), ("Start Scale", start), ("End Scale", end));
            if (twinkle <= 0) { Set("size", sized.Node.Id, sized.Out("Size")); return; }
            // Blinks at its own pace: Fraction(age × speed + own start), bright for the last part of each turn.
            var pace = Random("Own pace", 21, twinkle * .6, twinkle * 1.4);
            var turns = G.Add("Multiply", "Turns");
            G.Wire(_input, turns, "a", "age"); G.Wire(pace, turns, "b", "value");
            var shifted = G.Add("Add", "From its own start");
            G.Wire(turns, shifted, "a"); G.Wire(Random("Own start", 22, 0, 1), shifted, "b", "value");
            var part = G.Add("Fraction", "Part of a turn");
            G.Wire(shifted, part, "a");
            var on = G.Add("Smoothstep", "Blink", ("b", "float", .25), ("c", "float", .8));
            G.Wire(part, on, "a", "value");
            var dim = G.Add("Lerp", "Never quite out", ("a", "float", .35), ("b", "float", 1.15));
            G.Wire(on, dim, "c", "value");
            var two = G.Add("ScalarToVector2", "×2");
            G.Wire(dim, two, "a", "value");
            var final = G.Add("MultiplyVector2", "Twinkling size");
            G.Wire(sized.Node.Id, final, "a", sized.Out("Size")); G.Wire(two, final, "b");
            Set("size", final, null);
        }

        public void Colour(double[] from, double[] to, (double, double)[] alpha)
        {
            var colour = G.Module(CpuParticleModuleLibrary.ColorOverLifeId, null, ("Start Color", from), ("End Color", to), ("Alpha Curve", alpha));
            Set("color", colour.Node.Id, colour.Out("Color"));
        }
    }

    // A five-pointed star of radius 1 facing +Z, with knots on its edges so that the curve keeps them straight.
    private static string StarKnots()
    {
        var corners = Enumerable.Range(0, 10).Select(i => (Angle: Math.PI * (.5 + i / 5d), Radius: i % 2 == 0 ? 1 : .46))
            .Select(corner => (X: Math.Cos(corner.Angle) * corner.Radius, Y: Math.Sin(corner.Angle) * corner.Radius)).ToArray();
        var knots = new List<object>();
        for (var i = 0; i < 10; i++)
        {
            var (a, b) = (corners[i], corners[(i + 1) % 10]);
            foreach (var t in new[] { 0, .08, .5, .92 })
                knots.Add(new { position = new[] { Math.Round(a.X + (b.X - a.X) * t, 4), Math.Round(a.Y + (b.Y - a.Y) * t, 4), 0 } });
        }
        return JsonSerializer.Serialize(knots);
    }

    // The colour is white and the shape is in the alpha: additive light = particle colour × shape.
    private static ProceduralRecipe Light(ProceduralPixelOperation[] operations) => ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations = [.. operations, Pixel(1, 0, 0, [1, 1, 1, 1]), Pixel(29, (uint)operations.Length + 1, (uint)operations.Length, [])],
        OutputRegister = (uint)operations.Length + 2, Blend = "additive", DoubleSided = true
    };

    private static ProceduralPixelOperation Grey(float value) => Pixel(1, 0, 0, [value, value, value, value]);

    // A white-hot dot, a faint halo and a wide flat glint.
    private static readonly ProceduralRecipe GlintMaterial = Light(
    [
        Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(25, 1, 0, []), Pixel(23, 2, 0, [14]), Pixel(23, 2, 0, [3]), Grey(.05f), Pixel(18, 4, 5, []),  // 6: halo
        Pixel(3, 0, 0, [1, 26, 0, 0, 0, .5f, .5f]), Pixel(5, 7, 0, [.5f, .5f, 2]), Pixel(25, 8, 0, []), Pixel(23, 9, 0, [3]), Grey(.6f), Pixel(18, 10, 11, []), // 12: glint
        Pixel(17, 3, 6, []), Pixel(17, 13, 12, []), Pixel(24, 14, 0, [])
    ]);

    private static readonly ProceduralRecipe SoftMaterial = Light([Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(25, 1, 0, []), Pixel(23, 2, 0, [3.6f])]);

    // Across: a hot line and a glow. Along: bright at the head (the sprite's top), gone at the tail.
    private static readonly ProceduralRecipe StreakFireMaterial = Light(
    [
        Pixel(3, 0, 0, [1, 0, 0, 0, 0, .5f, .5f]), Pixel(5, 1, 0, [.5f, .5f, 2]), Pixel(25, 2, 0, []),          // 3: 1 in the middle
        Pixel(4, 0, 0, [0, 1, 0]), Pixel(27, 4, 0, [.9f, .9f, .9f, .9f, 0, 0, 0, 0, 0, .2f]),                   // 5: the round head
        Pixel(18, 4, 4, []), Grey(.55f), Pixel(18, 6, 7, []), Pixel(17, 5, 8, []), Pixel(19, 3, 9, []), Pixel(24, 10, 0, []), // 11: thinner at both ends
        Pixel(23, 11, 0, [16]), Pixel(23, 11, 0, [4]), Grey(.13f), Pixel(18, 13, 14, []), Pixel(17, 12, 15, []),  // 16: a hot line and its glow
        Pixel(25, 4, 0, []), Pixel(23, 17, 0, [1.2f]), Pixel(18, 16, 18, []), Pixel(24, 19, 0, [])
    ]);

    private static readonly ProceduralRecipe TrailFireMaterial = Light(
    [
        Pixel(4, 0, 0, [0, 1, -.5f]), Pixel(18, 1, 1, []), Pixel(23, 2, 0, [.5f]), Grey(2), Pixel(18, 3, 4, []), Pixel(25, 5, 0, []),
        Pixel(23, 6, 0, [9]), Pixel(23, 6, 0, [3]), Grey(.06f), Pixel(18, 8, 9, []), Pixel(17, 7, 10, []), Pixel(24, 11, 0, [])
    ]);
}
