using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// The Spawn and Update of the four particle systems of GpuFireworks. A stage with many nodes has a Graph Group for each thought (#358).
public static partial class ParticleSamples
{
    private static readonly List<AttributeDeclaration> WillowStarAttributes = [.. ParticleAbi.Attributes, new("Twinkle", GpuType.Float)];

    /// <summary>A number from 0 to 1 that the particle keeps, from its seed and the ones after it. It stands beside the groups: in a group the seed goes to a Random as it is.</summary>
    private static string OwnNumber(KernelCards kernel, uint next)
    {
        string Whole(uint value) => kernel.Node(new() { Id = $"own{next}Number{value}", Op = GpuOp.Constant, Type = GpuType.UInt, Value = [value] });
        var seed = kernel.Node(new() { Id = $"own{next}Seed", Op = GpuOp.Add, Type = GpuType.UInt, Inputs = [kernel.Attribute("Seed", GpuType.UInt), Whole(next)] });
        return kernel.Node(new() { Id = $"own{next}", Op = GpuOp.Random, Type = GpuType.Float, Inputs = [seed, Whole(0)] });
    }

    private static KernelCards WillowKernel(string system, string stage, string code, List<AttributeDeclaration>? attributes = null) =>
        new(GpuDsl.Compile(code, stage, stage == "spawn" ? KernelStage.Spawn : KernelStage.Update, options: new DslLoweringOptions { AttributeDeclarations = attributes ?? [.. ParticleAbi.Attributes] }), system);

    // The rocket starts somewhere on the ground and rises almost straight.
    private static (KernelCards Spawn, KernelCards Update) WillowRockets()
    {
        var spawn = WillowKernel("Rockets", "spawn", """
            @Lifetime = 0.9;
            @Size = float2(3.2, 3.2);
            @Color = float4(5, 3.4, 1.2, 1);
            """);
        var part = new KernelPart("Start on the ground", exact: false);
        part.Out("Place", part.Make("ComposeVector3", "On the ground", ("x", part.Less("5 m to the left or right", part.Times("10 m", part.In("Left or right"), 10d), 5d)), ("y", 0d),
            ("z", part.Less("2 m near or far", part.Times("4 m", part.In("Near or far"), 4d), 2d))), "Vector3");
        part.Out("Velocity", part.Make("ComposeVector3", "Up, a little slanted", ("x", part.Less("1.5 m/s to a side", part.Times("3 m/s", part.In("Slant"), 3d), 1.5)),
            ("y", part.Add("19 to 22 m/s up", 19d, part.Times("Up to 3 more", part.In("Slow or fast"), 3d))), ("z", 0d)), "Vector3");
        var start = spawn.Group("start", part.Group, ("Left or right", OwnNumber(spawn, 1)), ("Near or far", OwnNumber(spawn, 2)), ("Slant", OwnNumber(spawn, 3)), ("Slow or fast", OwnNumber(spawn, 4)));
        var emitter = spawn.Node(new() { Id = "emitter", Op = GpuOp.ReadUniform, Type = GpuType.Float3, Uniform = "emitterPosition" });
        spawn.Write("Position", spawn.Node(new() { Id = "atTheEmitter", Op = GpuOp.Add, Type = GpuType.Float3, Inputs = [emitter, start("Place")] }));
        spawn.Write("Velocity", start("Velocity"));
        var update = WillowKernel("Rockets", "update", """
            @Velocity += float3(0, -21, 0) * dt;
            @Position += @Velocity * dt;
            """);
        return (spawn, update);
    }

    private static (KernelCards Spawn, KernelCards Update) WillowFlash()
    {
        var spawn = WillowKernel("Flash", "spawn", """
            let at = pointSetSample("Burst:vertex", floor(spawnIndex));
            @Position = pointSetRead("Position", at);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 0.75;
            @Size = float2(11, 11);
            @Color = float4(3, 1.7, 0.5, 1);
            """);
        var update = WillowKernel("Flash", "update", """
            @Color.a = pow(saturate(1 - @Age / @Lifetime), 5);
            """);
        return (spawn, update);
    }

    // The number of the star says which rocket it comes from, and where on a ball it flies to.
    private static (KernelCards Spawn, KernelCards Update) WillowStars()
    {
        var spawn = WillowKernel("Stars", "spawn", """
            @Size = float2(0.45, 0.45);
            @Color = float4(1, 1, 1, 1);
            """, WillowStarAttributes);
        var which = new KernelPart("Which rocket, which star", exact: false);
        var number = which.Make("CpuParticleSpawnIndex", "Number of this star");
        var rocket = which.Make("Floor", "Its rocket", ("a", which.Make("Divide", $"{WillowStarsPerRocket} stars for each rocket", ("a", number), ("b", (double)WillowStarsPerRocket))));
        which.Out("Rocket", rocket);
        which.Out("Star", which.Less("Number in its rocket", number, which.Times("Stars of the rockets before", rocket, (double)WillowStarsPerRocket)));
        var star = spawn.Group("which", which.Group);
        var at = spawn.Node(new() { Id = "death", Op = GpuOp.PointSetSample, Type = GpuType.Float4, Inputs = [star("Rocket")], Resource = "Burst", ComponentIndex = GpuPointSets.Domains.ToList().IndexOf("vertex") });
        spawn.Write("Position", spawn.Node(new() { Id = "deathPosition", Op = GpuOp.PointSetRead, Type = GpuType.Float3, Inputs = [at], ComponentIndex = 0 }));

        // From the top of the ball to the bottom, each star a golden angle further around.
        var ball = new KernelPart("Even on a ball", exact: false);
        var index = ball.In("Star");
        var height = ball.Less("Height on the ball, 1 to -1", 1d, ball.Make("Divide", "Way from the top", ("a", ball.Add("Middle of its step", ball.Times("Twice", 2d, index), 1d)), ("b", (double)WillowStarsPerRocket)));
        var radius = ball.Make("Sqrt", "Radius there", ("a", ball.Less("Rest to the radius 1", 1d, ball.Times("Height squared", height, height))));
        var angle = ball.Times("Golden angle", index, 2.399963);
        ball.Out("Direction", ball.Make("ComposeVector3", "Direction", ("x", ball.Times("To the side", ball.Make("Cos", "Cosine", ("a", angle)), radius)), ("y", height),
            ("z", ball.Times("Forward", ball.Make("Sin", "Sine", ("a", angle)), radius))), "Vector3");
        var direction = spawn.Group("ball", ball.Group, ("Star", star("Star")))("Direction");

        var own = new KernelPart("Own speed and life", exact: false);
        own.Out("Velocity", own.Times("Thrown out", own.In("Direction", vector: true), own.Add("11.5 to 14 m/s", 11.5, own.Times("Up to 2.5 more", own.In("Slow or fast"), 2.5))), "Vector3");
        own.Out("Life", own.Add("2 to 2.8 seconds", 2d, own.Times("Up to 0.8 more", own.In("Short or long"), .8)));
        var made = spawn.Group("own", own.Group, ("Direction", direction), ("Slow or fast", OwnNumber(spawn, 1)), ("Short or long", OwnNumber(spawn, 2)));
        spawn.Write("Velocity", made("Velocity"));
        spawn.Write("Lifetime", made("Life"));
        spawn.Write("Twinkle", OwnNumber(spawn, 3));

        var update = new KernelCards(new KernelGraph { Id = "update", Stage = KernelStage.Update }, "Stars");
        var fall = new KernelPart("Fall, braked by the air", exact: false);
        var step = fall.Particle("stepDelta");
        var braked = fall.Times("Braked by the air", fall.In("Velocity", vector: true), fall.Make("Exp", "Speed that stays", ("a", fall.Times("Air in this step", -1.75, step))));
        var speed = fall.Add("Speed now", braked, fall.Times("Fall in this step", fall.Vector("Gravity", 0, -4.8, 0), step));
        fall.Out("Velocity", speed, "Vector3");
        fall.Out("Place", fall.Add("Place now", fall.In("Position", vector: true), fall.Times("Way in this step", speed, step)), "Vector3");
        var after = update.Group("fall", fall.Group, ("Velocity", update.Attribute("Velocity", GpuType.Float3)), ("Position", update.Attribute("Position", GpuType.Float3)));
        update.Write("Velocity", after("Velocity"));
        update.Write("Position", after("Place"));

        var fade = new KernelPart("Dark at the end", exact: false);
        var colour = fade.Make("BreakVector4", "Red, green, blue", ("a", fade.In("Color", "Vector4"))).Node;
        var part = fade.Make("Saturate", "Part of its life, 0 to 1", ("a", fade.Make("Divide", "Part of its life", ("a", fade.Particle("age")), ("b", fade.Particle("life")))));
        fade.Out("Faded", fade.Make("ComposeVector4", "With the new alpha", ("r", new Pin(colour, "x")), ("g", new Pin(colour, "y")), ("b", new Pin(colour, "z")),
            ("a", fade.Less("Bright for long", 1d, fade.Times("Squared", part, part)))), "Vector4");
        update.Write("Color", update.Group("fade", fade.Group, ("Color", update.Attribute("Color", GpuType.Float4)))("Faded"));

        // The count of whole turns goes up by one three times a second.
        var glitter = new KernelPart("Three times a second", exact: false);
        var turns = glitter.Add("Turns so far", glitter.Times("Three a second", glitter.Particle("age"), 3d), glitter.In("Twinkle"));
        var before = glitter.Less("Turns before this step", turns, glitter.Times("Turns in this step", glitter.Particle("stepDelta"), 3d));
        glitter.Out("Now", glitter.Less("1 when a turn is full", glitter.Make("Floor", "Whole turns", ("a", turns)), glitter.Make("Floor", "Whole turns before", ("a", before))));
        update.Node(new() { Id = "glitterEvent", Op = GpuOp.EmitEvent, Type = GpuType.Float, Inputs = [update.Group("glitter", glitter.Group, ("Twinkle", update.Attribute("Twinkle", GpuType.Float)))("Now")] });
        return (spawn, update);
    }

    private static (KernelCards Spawn, KernelCards Update) WillowGlitter()
    {
        var spawn = WillowKernel("Glitter", "spawn", """
            let at = pointSetSample("Sparkle:vertex", floor(spawnIndex));
            @Position = pointSetRead("Position", at);
            @Size = float2(0.34, 0.34);
            @Color = float4(6, 3.6, 1.2, 1);
            """);
        var part = new KernelPart("A small push, a short life", exact: false);
        Pin Either(string name) => part.Less(name, part.In(name + ", 0 to 1"), .5);
        part.Out("Velocity", part.Times("Up to 0.3 m/s", part.Make("ComposeVector3", "To any side", ("x", Either("Left or right")), ("y", Either("Down or up")), ("z", Either("Near or far"))), .6), "Vector3");
        part.Out("Life", part.Add("0.35 to 0.85 seconds", .35, part.Times("Up to 0.5 more", part.In("Short or long"), .5)));
        var made = spawn.Group("push", part.Group, ("Left or right, 0 to 1", OwnNumber(spawn, 1)), ("Down or up, 0 to 1", OwnNumber(spawn, 2)), ("Near or far, 0 to 1", OwnNumber(spawn, 3)), ("Short or long", OwnNumber(spawn, 4)));
        spawn.Write("Velocity", made("Velocity"));
        spawn.Write("Lifetime", made("Life"));
        var update = WillowKernel("Glitter", "update", """
            @Velocity += float3(0, -0.7, 0) * dt;
            @Position += @Velocity * dt;
            @Color.a = 1 - saturate(@Age / @Lifetime);
            """);
        return (spawn, update);
    }
}
