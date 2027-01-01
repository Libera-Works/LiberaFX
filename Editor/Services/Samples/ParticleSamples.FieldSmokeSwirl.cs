using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Samples;

// Toon smoke moved by World Fields only: Pull draws a low layer into a hole, Swirl turns it, Curl frays it and, at
// SmokeClears seconds, Push throws it outward. Flow is their sum, and both particle systems read it.
public static partial class ParticleSamples
{
    public const string SmokeSwirlFlow = "Flow";
    private const double SmokeRim = 7, SmokeClears = 2.5;

    private static GraphSnapshot FieldSmokeSwirl()
    {
        var root = new Builder();
        AddHole(root);
        SmokeLayer(root, "Puffs", burst: 1000, rate: 170, size: 1.75, low: .35, high: .8, PuffMaterial, StillNoise(PuffNoise, .234f, 256), flat: false);
        SmokeLayer(root, "Streaks", burst: 190, rate: 40, size: 1, low: 1.1, high: 1.35, StreakMaterial, StillNoise(StreakNoise, .247f, 256), flat: true);
        root.Comment("FieldSmokeSwirl · four Fields move toon smoke\n" +
            "The smoke has no motion of its own: in Update, Puffs and Streaks read one World Field, Flow, and add its Force to their velocity (with Drag). " +
            "Open the World Field card: Pull, Swirl and Curl draw the smoke into the hole for 2.5 s, then Push clears it away (see the notes 1 to 4). " +
            "The smoke's look is a Masked Procedural Material with two flat tones; its Light and Left values come from Update.\n" +
            "Preview: 60 FPS, frames 0–330.\n" +
            "煙そのものに動きはありません。Puffs と Streaks は Update で World Field の Flow を 1 つだけ読み、Force を速度に足します（Drag 付き）。" +
            "World Field カードを開くと、Pull・Swirl・Curl が 2.5 秒間、煙を穴へ引き込み、その後 Push が吹き払います（メモ 1〜4）。" +
            "煙の見た目は、2 色で塗り分ける「マスク」の Procedural Material です。値 Light と Left は Update が渡します。");
        SmokeFieldNotes(root);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var fieldLayer);
        return WithChild(graph, fieldLayer.Id, SmokeFields()) with { AutoDestroyWhenIdle = false };
    }

    // What each Field does, beside the sample guide (the World Field graph shows its nodes as cards and no comment text).
    private static void SmokeFieldNotes(Builder root)
    {
        void Note(string name, string text) => root.Add("Comment", name, ("text", "string", text), ("width", "float", 680d), ("height", "float", 220d));
        Note("1 Pull", "1 Pull · what draws in (0 to 2.5 s)\n" +
            "A 9 m ball pulls toward its middle, the hole. Time is Burst with Duration 2.5, so it stops when the smoke clears.\n" +
            "引き込む力（0〜2.5 秒）。半径 9 m の球が、真ん中の穴へ引きます。「時間」は「一瞬」、Duration は 2.5 秒なので、煙が晴れるときに止まります。");
        Note("2 Swirl", "2 Swirl · what turns (0 to 2.5 s)\n" +
            "The same ball, but its Push turns around the Y axis. It is stronger than Pull, so the smoke circles more than it falls in.\n" +
            "回す力（0〜2.5 秒）。同じ大きさの球ですが、「押し方」が Y 軸まわりの「渦」です。Pull より強いので、煙は落ちるより大きく回ります。");
        Note("3 Curl", "3 Curl · what frays (always)\n" +
            "Curl noise breaks the even circle into arms and gaps. It has no end, so the last of the smoke still drifts.\n" +
            "乱す力（ずっと）。カール ノイズが、きれいな円を腕とすき間にくずします。終わりがないので、最後に残った煙も漂います。");
        Note("4 Push", "4 Push · what clears (at 2.5 s, for 0.34 s)\n" +
            "A negative Strength pushes out. Delay 2.5 starts it as Pull and Swirl end; Growth 19 and Shell 3 make it a ring that runs outward.\n" +
            "晴らす力（2.5 秒から 0.34 秒間）。「強さ」が負なので外へ押します。Delay 2.5 で Pull と Swirl の終わりに始まり、Growth 19 と Shell 3 で外へ走る輪になります。");
    }

    // Four forces in the order they matter, then their sum.
    private static GraphSnapshot SmokeFields()
    {
        var fields = new Builder();
        Guid Primitive(string title, string name, double radius, double strength, int push, params (string, string, object)[] more) =>
            fields.Add("WorldFieldPublishAttractor", title, [("fieldName", "string", name), ("radius", "float", radius), ("strength", "float", strength),
                ("coreShape", ShapeEnum, 0), ("forceMode", PushEnum, push), ("timeShape", TimeEnum, 1), .. more]);
        Guid Sum(string title, string name, Guid a, Guid b)
        {
            var sum = fields.Add("WorldFieldComposite", title, ("fieldName", "string", name), ("operation", OperationEnum, 0));
            fields.Wire(a, sum, "a", "field");
            fields.Wire(b, sum, "b", "field");
            return sum;
        }
        var pull = Primitive("1 Draws in, 0–2.5 s", "Pull", 9, 4.5, 0, ("duration", "float", SmokeClears));
        var swirl = Primitive("2 Turns, 0–2.5 s", "Swirl", 9, 6.5, 2, ("direction", "vector3", new double[] { 0, 1, 0 }), ("duration", "float", SmokeClears));
        var curl = fields.Add("WorldFieldProcedural", "3 Frays, always", ("fieldName", "string", "Curl"), ("mode", PatternEnum, 0), ("strength", "float", 3d),
            ("frequency", "float", .45), ("octaves", "int", 2), ("speed", "float", .15));
        var push = Primitive("4 Clears, at 2.5 s", "Push", .8, -190, 0, ("offset", "vector3", new double[] { 0, -.1, 0 }), ("delay", "float", SmokeClears),
            ("duration", "float", .34), ("growth", "float", 19d), ("shell", "float", 3d));
        var turning = Sum("1 + 2", "Pull + Swirl", pull, swirl);
        var frayed = Sum("1 + 2 + 3", "Pull + Swirl + Curl", turning, curl);
        Sum("All four: the smoke reads this", SmokeSwirlFlow, frayed, push);
        return fields.Graph;
    }

    // A dark disc on the ground that shrinks to nothing as the push starts.
    private static void AddHole(Builder root)
    {
        var material = ProceduralNode(root, "ProceduralMaterial", "Hole material", ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Operations = [Pixel(1, 0, 0, [.012f, .016f, .06f, 1])], OutputRegister = 1, Blend = "opaque", DoubleSided = true
        });
        var disc = ProceduralNode(root, "ProceduralModel", "Hole disc", new ProceduralRecipe { Shape = 6, SegmentsU = 64, SegmentsV = 1, Size = [1, 1, 1], PivotMode = 3 });
        var child = DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin);
        var draw = root.AddChild(DirectDrawSchema.KindName, "Hole", child);
        root.Replace(draw, DirectDrawAuthoring.WithFade(root.Node(draw), 1e6, [1, 1, 1]));
        root.Wire(disc, draw, modelPin, "value");
        root.Wire(material, draw, materialPin, "value");
        var age = root.Add("InstanceAge", "Seconds since the start");
        var close = root.Add("Smoothstep", "Closes as Push starts", ("b", "float", SmokeClears), ("c", "float", SmokeClears + .15));
        root.Wire(age, close, "a", "value");
        var size = root.Add("LerpVector3", "Hole size", ("a", "vector3", new[] { 5.4, 5.4, 5.4 }), ("b", "vector3", new double[] { 0, 0, 0 }));
        root.Wire(close, size, "c", "value");
        var place = root.Add("Transform", "Hole placement", ("position", "vector3", new[] { 0, .03, 0 }));
        root.Wire(size, place, "scale", "value");
        root.Wire(place, draw, "drawMatrix", "value");
    }

    // burst particles over the whole disc at the start, then rate particles a second at the rim until the push.
    private static void SmokeLayer(Builder root, string name, double burst, double rate, double size, double low, double high,
        ProceduralRecipe material, ProceduralRecipe noise, bool flat)
    {
        var particle = new Builder();
        particle.AddChild("ParticleEmission", "Emission", SmokeEmission(burst, rate));
        particle.AddChild("CpuParticleSpawn", "Spawn", SmokeSpawn(name, size, low, high));
        particle.AddChild("CpuParticleUpdate", "Update", SmokeUpdate(size, flat));
        var slot = particle.Add("CpuParticleInputMaterial", "Material");
        var sprite = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        var card = particle.AddChild("CpuParticleSpriteDraw", "CPU Sprite Renderer",
            flat ? FlatAlongVelocity(sprite.Kind) : RenderGraphSchema.CreateDefault(sprite.Kind));
        particle.Wire(slot, card, "material", "value");
        var system = root.AddChild("CpuParticle", name, particle.Graph, ("capacity", "int", 2048));
        var look = ProceduralNode(root, "ProceduralMaterial", name + " material", material);
        root.Wire(ProceduralNode(root, "ProceduralTexture", name + " noise", noise), look, "texture0", "value");
        root.Wire(look, system, CpuParticleSchema.PortId(slot), "value");
    }

    private static GraphSnapshot SmokeEmission(double burst, double rate)
    {
        var emission = new Builder();
        var started = emission.Add("EmissionStart", "Start");
        var first = emission.Add("EmissionBurst", "The whole layer", ("value", "float", burst));
        emission.Wire(started, first, "signal", "then");
        var context = emission.Add("EmitterContext", "Emitter context");
        var stop = emission.Add("Smoothstep", "Stops before Push", ("b", "float", SmokeClears - .2), ("c", "float", SmokeClears - .1));
        emission.Wire(context, stop, "a", "time");
        var perSecond = emission.Add("Lerp", "Rate until then", ("a", "float", rate), ("b", "float", 0d));
        emission.Wire(stop, perSecond, "c", "value");
        var flow = emission.Add("EmitterRate", "New at the rim");
        emission.Wire(perSecond, flow, "rate", "value");
        var sum = emission.Add("Add", "Sum");
        emission.Wire(flow, sum, "a", "value");
        emission.Wire(first, sum, "b", "value");
        var requests = emission.Add("GroupOutputFloat", "Spawn requests");
        emission.Wire(sum, requests, null);
        return emission.Graph;
    }

    private static GraphSnapshot SmokeSpawn(string name, double size, double low, double high)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        // The square root of a random number spreads the points evenly over a disc; with Min 1 they are all at its rim.
        var clock = spawn.Add("Time", "Seconds since the start");
        var later = spawn.Add("Smoothstep", "0 for the first layer, then 1", ("b", "float", .02), ("c", "float", .04));
        spawn.Wire(clock, later, "a");
        var chance = spawn.Add("RandomFloat", "Anywhere, then the rim", ("sampleIndex", "float", 12d), ("max", "float", 1d));
        spawn.Wire(later, chance, "min", "value");
        var even = spawn.Add("Sqrt", "Even over the disc");
        spawn.Wire(chance, even, "a", "value");
        var radius = spawn.Add("Multiply", "Radius", ("b", "float", SmokeRim));
        spawn.Wire(even, radius, "a", "value");
        var circle = spawn.Emit("On a circle", name + " circle", "Disk", [1, 1, 1]);
        var lanes = spawn.Add("ScalarToVector3", "Radius on each axis");
        spawn.Wire(radius, lanes, "a");
        var ground = spawn.Add("MultiplyVector3", "At the radius");
        spawn.Wire(circle, ground, "a", "position");
        spawn.Wire(lanes, ground, "b");
        var jitter = spawn.Add("RandomVector3", "Height and jitter", ("sampleIndex", "float", 3d),
            ("min", "vector3", new[] { -.5, low, -.5 }), ("max", "vector3", new[] { .5, high, .5 }));
        var position = spawn.Add("AddVector3", "Position");
        spawn.Wire(ground, position, "a");
        spawn.Wire(jitter, position, "b", "value");
        spawn.Wire(position, output, "position");
        var init = spawn.Module(CpuParticleModuleLibrary.InitializeParticleId, null, ("Life Min", 9d), ("Life Max", 9d),
            ("Size", new[] { size, size }), ("Size Random", .35), ("Color", new double[] { 1, 1, 1, 1 }));
        spawn.Wire(init.Node.Id, output, "life", init.Out("Life"));
        spawn.Wire(init.Node.Id, output, "size", init.Out("Size"));
        spawn.Wire(init.Node.Id, output, "color", init.Out("Color"));
        return spawn.Graph;
    }

    private static GraphSnapshot SmokeUpdate(double size, bool flat)
    {
        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Block("Move with the Flow", "The Field Flow pushes, Drag brakes, and the smoke stays on the ground.\nField の Flow が押し、Drag が弱め、煙は地面に沿って動きます。");
        // Velocity += Flow's Force × step, Drag, no vertical speed, move.
        var field = update.Add("CpuParticleWorldField", "Flow", ("field", "string", SmokeSwirlFlow));
        var step = update.Add("ScalarToVector3", "Step");
        update.Wire(input, step, "a", "stepDelta");
        var impulse = update.Add("MultiplyVector3", "Force × step");
        update.Wire(field, impulse, "a", "force");
        update.Wire(step, impulse, "b");
        var pushed = update.Add("AddVector3", "Velocity + force");
        update.Wire(input, pushed, "a", "velocity");
        update.Wire(impulse, pushed, "b");
        var drag = update.Module(CpuParticleModuleLibrary.DragId, null, ("Drag", 3d));
        update.Wire(pushed, drag.Node.Id, drag.In("Velocity"));
        update.Wire(input, drag.Node.Id, drag.In("Delta"), "stepDelta");
        var level = update.Add("MultiplyVector3", "Along the ground", ("b", "vector3", new double[] { 1, 0, 1 }));
        update.Wire(drag.Node.Id, level, "a", drag.Out("Velocity"));
        var motion = update.Add("CpuParticleIntegrateMotion", "Move", ("acceleration", "vector3", new double[] { 0, 0, 0 }));
        update.Wire(input, motion, "position", "position");
        update.Wire(level, motion, "velocity");
        update.Wire(input, motion, "delta", "stepDelta");
        update.Wire(motion, updated, "position", "position");
        update.Wire(motion, updated, "velocity", "velocity");
        // The hole: smaller and darker near it, gone inside.
        update.Block("The hole in the middle", "Near it the smoke gets smaller, inside it is gone.\n近づくと煙は小さくなり、中に入ると消えます。");
        Guid Ramp(string label, Guid source, string? port, double from, double to)
        {
            var ramp = update.Add("Smoothstep", label, ("b", "float", from), ("c", "float", to));
            update.Wire(source, ramp, "a", port);
            return ramp;
        }
        var kill = update.Module(CpuParticleModuleLibrary.KillInSphereId, "Swallowed", ("Radius", flat ? 1.7 : 1.5));
        update.Wire(motion, kill.Node.Id, kill.In("Position"), "position");
        update.Wire(input, kill.Node.Id, kill.In("Life"), "life");
        update.Wire(kill.Node.Id, updated, "life", kill.Out("Life"));
        var distance = update.Add("LengthVector3", "Distance from the hole");
        update.Wire(motion, distance, "a", "position");
        var small = Ramp("Smaller near the hole", distance, "value", .9, flat ? 2.8 : 3.8);
        var small2 = update.Add("ScalarToVector2", "Scale");
        update.Wire(small, small2, "a", "value");
        var sized = update.Module(CpuParticleModuleLibrary.SizeOverLifeId, null, ("Size", new[] { size, size }), ("Size Random", .35),
            ("Start Scale", 1d), ("End Scale", 1d));
        var finalSize = update.Add("MultiplyVector2", "Size");
        update.Wire(sized.Node.Id, finalSize, "a", sized.Out("Size"));
        update.Wire(small2, finalSize, "b");
        update.Wire(finalSize, updated, "size");
        update.Block("For the material, and the output", "Light: dark near the hole. Left: 1 is whole, 0 is eaten away; it grows at birth and goes at the end.\nLight は穴の近くで暗くなります。Left は 1 で全部残り、0 で消えます。生まれた時に広がり、最後に消えていきます。");
        // The two values the material reads: Light (dark near the hole) and Left (1 = whole, 0 = eaten away).
        var light = Ramp("Darker near the hole", distance, "value", 1.2, 3.6);
        var tone = update.Add("RandomFloat", "Own tone", ("sampleIndex", "float", 8d), ("min", "float", .84), ("max", "float", 1d));
        var lit = update.Add("Multiply", "Light");
        update.Wire(light, lit, "a", "value");
        update.Wire(tone, lit, "b", "value");
        var clock = update.Add("Time", "Seconds since the start");
        var turn = update.Add("RandomFloat", "Own delay", ("sampleIndex", "float", 7d), ("min", "float", 0d), ("max", "float", flat ? .1 : 1.1));
        var own = update.Add("Subtract", "Time − own delay");
        update.Wire(clock, own, "a");
        update.Wire(turn, own, "b", "value");
        var eaten = Ramp("Eaten away", own, null, flat ? SmokeClears : 3.1, flat ? SmokeClears + .2 : 4.4);
        var grown = Ramp("Grows in", input, "age", -.1, .45);
        var left = update.Add("Lerp", "Left", ("b", "float", 0d));
        update.Wire(grown, left, "a", "value");
        update.Wire(eaten, left, "c", "value");
        Guid Set(string parameter, Guid value, string? port, Guid after)
        {
            var set = update.Add("CpuParticleSetMaterial", "Set " + parameter, ("parameterName", "string", parameter));
            update.Wire(after, set, "signal", "then");
            update.Wire(value, set, "value", port);
            return set;
        }
        update.Wire(Set("Left", left, "value", Set("Light", lit, null, tick)), updated, "signal", "then");
        return update.Graph;
    }

    // Stretch by Speed, but the sprite lies on the ground: Up = the velocity's direction, Right = Up × Y.
    private static GraphSnapshot FlatAlongVelocity(GraphNodeKind sprite)
    {
        var graph = AlongVelocity(sprite, .8);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var particle = graph.Nodes.First(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var roll = graph.Connections.Single(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "right").SourceNodeId;
        var facing = graph.Connections.First(edge => edge.TargetNodeId == roll && edge.TargetPortId == "right").SourceNodeId;
        var axes = new Builder();
        var up = axes.Add("NormalizeVector3", "Along the flow");
        var right = axes.Add("CrossVector3", "Right on the ground", ("b", "vector3", new double[] { 0, 1, 0 }));
        axes.Wire(up, right, "a", "value");
        var added = axes.Graph;
        return graph with
        {
            Nodes = [.. graph.Nodes.Where(node => node.Id != roll && node.Id != facing), .. added.Nodes],
            Connections = [.. graph.Connections.Where(edge => edge.SourceNodeId != roll && edge.TargetNodeId != roll && edge.SourceNodeId != facing),
                .. added.Connections, new(particle.Id, up, "a", "velocity"), new(right, output.Id, "right", "value"), new(up, output.Id, "up", "value")]
        };
    }

    // Height = noise - distance from the middle. Drawn where height + the Left value reaches the Cutoff. The second tone: the
    // same height read again a little toward the light (up and left); where it is higher there, the pixel lies in its shade.
    private static readonly ProceduralPixelOperation PuffNoise = Clouds(0, 2, 2, 3, .5f, 3, 5, 320), StreakNoise = Clouds(0, 3, 1, 3, .6f, 0, 1, 9.6f);
    private static readonly ProceduralRecipe PuffMaterial = ToonSmoke("puff", PuffNoise, [-.09f, -.13f],
        [.50f, .58f, .77f, 1, .95f, .97f, 1, 1], .9f, .015f, 1.1f);
    private static readonly ProceduralRecipe StreakMaterial = ToonSmoke("streak", StreakNoise, [-.1f, 0],
        [.40f, .48f, .70f, 1, .56f, .64f, .83f, 1], .98f, -.9f, .9f);

    // Tones are written as seen on the screen; a material's colours are linear.
    private static float Linear(float value) => MathF.Pow(value, 2.2f);

    // Its id names the link of the renderer, so it is the same each time the sample is made.
    private static ProceduralPixelOperation Param(string material, string name) => Pixel(38, 0, 0, [0, 0, 1, 0]) with
    {
        Id = new(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes($"LiberaFx.sample:FieldSmokeSwirl:{material}:{name}")).AsSpan(0, 16)), ParameterName = name
    };

    private static ProceduralRecipe ToonSmoke(string material, ProceduralPixelOperation noise, float[] light, float[] tones, float cutoff, float threshold, float darken) =>
        ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Operations =
            [
                Pixel(36, 0, 0, []), Pixel(17, 0, 1, []), Scrolled(2, noise), Pixel(30, 3, 0, [0]), Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(19, 4, 5, []), // 6: height
                Pixel(3, 0, 0, [1, 1, light[0], light[1]]), Pixel(3, 3, 0, [1, 1, light[0], light[1]]), Pixel(30, 8, 0, [0]), Pixel(5, 7, 0, [.5f, .5f, 2]),
                Pixel(19, 9, 10, []), Pixel(19, 6, 11, []),                                                                          // 12: lit side
                Param(material, "Light"), Pixel(28, 13, 0, [0]), Pixel(1, 0, 0, [1, 1, 1, 1]), Pixel(19, 14, 15, []),                       // 16: -1 at the hole
                Pixel(1, 0, 0, [darken, darken, darken, darken]), Pixel(18, 16, 17, []), Pixel(17, 12, 18, []),                      // 19
                Pixel(27, 19, 0, [.. tones.Select(Linear), threshold, threshold + .005f]), Param(material, "Left"), Pixel(17, 6, 21, []), Pixel(29, 20, 22, [])
            ],
            OutputRegister = 23, Blend = "masked", Cutoff = cutoff, DoubleSided = true
        };
}
