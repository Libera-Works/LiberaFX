using System.Security.Cryptography;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Files;
using LiberaFx.Services.Preview;

namespace LiberaFx.Services.Samples;

// #351 CpuButterflies (docs/site/vertex-animation.md): Butterfly.glb, written by Tools/write-butterfly-glb.gd and shipped beside the
// project. The file holds what the body does: beats, the bob of the body, glides. Update holds the way through the air. Each
// butterfly has a clock of its own: its round and the seconds in it are custom attributes, and each round picks one of the three
// stored rounds and a glide of its own length. The curves of Update and the wings read the same place in the animation.
public static partial class ParticleSamples
{
    public const string ButterfliesName = "CpuButterflies", ButterflyAsset = "Butterfly.glb";
    public const int Butterflies = 10;
    private const double Beat = 1 / 10.5; // seconds
    /// <summary>Which random group: chosen so that the group stays wide in the first 40 seconds.</summary>
    internal const uint ButterflySeed = 5361;

    /// <summary>The three rounds of the file, in seconds (ROUNDS of the script): it rises, turns and flies on, glides, and ends.</summary>
    internal static readonly (double Up, double On, double Glide, double End)[] ButterflyRounds = StoredRounds((5, 3.1, 5.85), (3.95, 4.1, 3.9), (6, 2.25, 8.45));
    internal static double ButterflySeconds => ButterflyRounds[^1].End;

    private static (double, double, double, double)[] StoredRounds(params (double Up, double On, double Glide)[] beats)
    {
        var start = 0.0;
        return [.. beats.Select(part =>
        {
            var on = start + part.Up * Beat;
            var glide = on + part.On * Beat;
            var round = (start, on, glide, glide + part.Glide * Beat);
            start = round.Item4;
            return round;
        })];
    }

    private static GraphSnapshot ButterflySwarm()
    {
        var root = new Builder();
        var model = root.Add(VertexAnimationCard.NodeKind, ButterflyAsset);
        root.Replace(model, ButterflyCard(root.Node(model)));

        var spawn = new ButterflyStage(false);
        spawn.Born();
        var update = new ButterflyStage(true);
        update.Fly();

        var particle = new Builder();
        particle.AddChild("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 0, Butterflies).ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var modelPin = particle.Add("CpuParticleInputModel", "Model");
        var materialPin = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.Add("CpuParticleModelDraw", "CPU Model Renderer");
        particle.Replace(draw, WingsAndSize(particle.Node(draw)));
        particle.Wire(modelPin, draw, "model", "value");
        particle.Wire(materialPin, draw, "material", "value");
        var system = root.AddChild("CpuParticle", "Butterflies", particle.Graph, ("capacity", "int", Butterflies));
        root.Replace(system, ParticleAttributeSchema.Synchronize(root.Node(system), ButterflyStage.Attributes));
        // The first UV goes from the body to the tip of the wing: dark, then the colour of the particle, then a dark edge.
        var material = root.AddProcedural("ProceduralMaterial", "Wing colours", ProceduralResourceSchema.Default("ProceduralMaterial") with
        {
            Blend = "alpha", Emission = 1, DoubleSided = true,
            Operations = [Pixel(4, 0, 0, [1, 0, 0]), Pixel(27, 1, 0, [.03f, .03f, .03f, 1, 1, 1, 1, 1, 0, .4f]),
                Pixel(27, 1, 0, [1, 1, 1, 1, .08f, .08f, .08f, 1, .66f, .8f]), Pixel(18, 2, 3, [])], OutputRegister = 4
        });
        root.Wire(model, system, CpuParticleSchema.PortId(modelPin), "value");
        root.Wire(material, system, CpuParticleSchema.PortId(materialPin), "value");
        root.Comment("CpuButterflies · a model that moves by itself (Vertex Animation)\n" +
            "The card Butterfly.glb holds the wings and the body: beats that lift it, beats that carry it on, a glide. The game reads that from a texture. Update holds the way: up, a turn to a new goal, on, and down in the glide. Every butterfly has a clock of its own, so no two do the same thing at the same time. Speed, in the block Clock of Update, makes all of them slower or faster. To use an animated .glb of your own, select the card and press Choose File, then fit the curves of Update to its times.\n" +
            "カード Butterfly.glb は、羽と体の動きを持っています。体を持ち上げる羽ばたき、前へ進む羽ばたき、滑空です。ゲームではそれをテクスチャから読みます。Update は通り道です。上がり、新しい目標へ体をひねり、進み、滑空しながら少し下がります。時計は 1 匹ずつ別なので、同時に同じ動きはしません。Update の Clock ブロックにある Speed で、全体の速さが変わります。自分の .glb を使うときは、カードを選んで「ファイルを選ぶ」を押し、Update のカーブをその時間に合わせます。");
        return root.Graph with { AutoDestroyWhenIdle = false, Seed = SeedSetting.Saved(new(SeedSource.Fixed, ButterflySeed)) };
    }

    // The pin Animation of the renderer reads the attribute that Update writes, and the model is as large as the Size says.
    private static GraphNodeSnapshot WingsAndSize(GraphNodeSnapshot renderer)
    {
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var made = new Builder();
        var wings = made.Add(RenderGraphSchema.ParticleCustomKind, "Place in the animation", (RenderParticleCustomSchema.Attribute, "string", ButterflyStage.Wings));
        var particle = made.Add("RenderParticle", "Render Particle: Size");
        var split = made.Add("BreakVector2", "Width");
        var scale = made.Add("ScalarToVector3", "As large as the Size");
        return renderer with { ChildGraph = graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node.Id == output.Id ? node with { Parameters = VertexAnimationPins.With(node.Parameters, true) } : node),
                made.Node(wings) with { X = output.X - 320, Y = output.Y + 320 }, made.Node(particle) with { X = output.X - 960, Y = output.Y + 530 },
                made.Node(split) with { X = output.X - 640, Y = output.Y + 530 }, made.Node(scale) with { X = output.X - 320, Y = output.Y + 530 }],
            Connections = [.. graph.Connections, new(wings, output.Id, VertexAnimationPins.PinId, "value"),
                new(particle, split, "a", "size"), new(split, scale, "a", "x"), new(scale, output.Id, "scale", GraphNodeDefinition.Find(made.Node(scale).Kind)!.OutputPorts?.FirstOrDefault()?.Id)]
        } };
    }

    private readonly record struct Pin(Guid Node, string? Port);

    // The two stages of a butterfly. A value is a Pin; a number in a call stands on the node.
    private sealed class ButterflyStage
    {
        public const string Wings = "Wings";
        private const string Round = "Round", Second = "Second", Length = "Length", Corners = "Corners", Home = "Home";
        /// <summary>What a butterfly remembers from step to step.</summary>
        public static readonly ParticleAttribute[] Attributes =
            [new(Round, "Float"), new(Second, "Float"), new(Length, "Float"), new(Corners, "FloatX3"), new(Home, "FloatX3"), new(Wings, "Float")];

        private readonly FireStage _stage;
        public ButterflyStage(bool update)
        {
            _stage = new(update);
            // The output has its pins for the attributes before anything is wired to them.
            _stage.G.Replace(_stage.Out, _stage.G.Node(_stage.Out) with { Parameters = ParticleAttributeSchema.WithList(_stage.G.Node(_stage.Out).Parameters, Attributes) });
        }
        private Builder G => _stage.G;
        public GraphSnapshot Graph => _stage.G.Graph;

        private Pin Make(string kind, string name, params (string Input, object Value)[] inputs)
        {
            static (string, string, object) Typed(string id, object value) =>
                (id, value switch { double[] { Length: 3 } => "vector3", double[] => "vector4", int when id == EaseSchema.TypeParameter => EaseSchema.PortType, int => "int", _ => "float" }, value);
            var node = G.Add(kind, name, [.. inputs.Where(input => input.Value is not Pin).Select(input => Typed(input.Input, input.Value))]);
            foreach (var (input, value) in inputs) if (value is Pin from) G.Wire(from.Node, node, input, from.Port);
            return new(node, GraphNodeDefinition.Find(G.Node(node).Kind)!.OutputPorts?.Any(port => port.Id == "value") == true ? "value" : null);
        }
        private Pin Add(string name, object a, object b) => Make("Add", name, ("a", a), ("b", b));
        private Pin Less(string name, object a, object b) => Make("Subtract", name, ("a", a), ("b", b));
        private Pin Times(string name, object a, object b) => Make("Multiply", name, ("a", a), ("b", b));
        private Pin Mad(string name, object a, object b, object c) => Make("Mad", name, ("a", a), ("b", b), ("c", c));
        private Pin Random(string name, double min, double max, object sample, double own = 0) =>
            Make("RandomFloat", name, ("sampleIndex", sample), ("min", min), ("max", max), ("nodeSeed", own));
        private Pin Remembered(string attribute) => new(G.Add(ParticleAttributeSchema.ReadKind, attribute + " before", (ParticleAttributeSchema.Attribute, "string", attribute),
            (ParticleAttributeSchema.Type, "string", Attributes.Single(item => item.Name == attribute).Type)), "value");
        private void Remember(string attribute, Pin value) => _stage.Set(ParticleAttributeSchema.PinId(attribute), value.Node, value.Port);
        private void Set(string attribute, Pin value) => _stage.Set(attribute, value.Node, value.Port);
        private Pin Select(string name, Pin index, params object[] values) =>
            Make("Select", name, [("index", index), ("inputCount", values.Length), .. values.Select((value, at) => ("in" + at, value))]);
        private Pin Curve(string name, Pin at, params FCurveKey[] keys)
        {
            var curve = G.AddCurve(name, new([.. keys]));
            G.Wire(at.Node, curve, "time", at.Port);
            return new(curve, null);
        }
        private static FCurveKey Key(double time, double value, double before = 0, double? after = null, bool hold = false) =>
            new(Guid.NewGuid(), Math.Round(time, 5), Math.Round(value, 4), Math.Round(before, 4), Math.Round(after ?? before, 4), hold ? CurveInterpolation.Constant : CurveInterpolation.Cubic);
        // How fast a curve of such keys goes, as a curve of its own.
        private static FCurveKey[] SpeedOf(FCurveKey[] keys)
        {
            double Bend(int from, bool end) // the second derivative at an end of a piece
            {
                if (from < 0 || from >= keys.Length - 1 || keys[from].Interpolation == CurveInterpolation.Constant) return 0;
                var (a, b) = (keys[from], keys[from + 1]);
                var time = b.TimeSeconds - a.TimeSeconds;
                var way = 6 * (b.Value - a.Value) / time;
                return (end ? 2 * a.OutSlope + 4 * b.InSlope - way : way - 4 * a.OutSlope - 2 * b.InSlope) / time;
            }
            return [.. keys.Select((key, index) => Key(key.TimeSeconds, index == keys.Length - 1 ? key.InSlope : key.Interpolation == CurveInterpolation.Constant ? 0 : key.OutSlope,
                Bend(index - 1, true), Bend(index, false), key.Interpolation == CurveInterpolation.Constant))];
        }
        // The same keys for each of the stored rounds, 0.1 s apart: a curve is a table, so it cannot step at once from the end of a round
        // to the start of the next one. The step lies in the middle of the gap, where nobody reads.
        private const double Gap = .1;
        private static FCurveKey[] EachRound(Func<double, double, FCurveKey[]> keys) => [.. ButterflyRounds.SelectMany((round, index) =>
        {
            var start = round.Up + index * Gap;
            FCurveKey At(FCurveKey key, double time, bool hold) => key with { Id = Guid.NewGuid(), TimeSeconds = Math.Round(time, 5), Interpolation = hold ? CurveInterpolation.Constant : key.Interpolation };
            var own = keys(round.On - round.Up, round.Glide - round.Up);
            return own.Select((key, at) => At(key, start + key.TimeSeconds, at == own.Length - 1)).Prepend(At(own[0], start - Gap / 2, true));
        })];
        // One of the two corners (0 to 3) that are neither this one nor the last one: never straight back, and no fixed way round.
        private Pin NextCorner(Pin last, Pin here, Pin either)
        {
            var back = Make("Modulo", "Steps back to the last corner", ("a", Mad("Last − here + 4", last, 1.0, Mad("4 − here", here, -1.0, 4.0))), ("b", 4.0));
            var steps = Make("Modulo", "Not that many steps", ("a", Add("One of the two others", back, either)), ("b", 3.0));
            return Make("Modulo", "Next corner", ("a", Add("Steps on", Add("Here + 1", here, 1.0), steps)), ("b", 4.0));
        }

        public void Born()
        {
            G.Block("Values", "They never die. Each has its own size and colour.\n消えません。大きさと色は 1 匹ずつ違います。");
            Set("life", new(G.Add("Float", "Never dies", ("value", "float", 1e9)), null));
            Set("size", Make("ScalarToVector2", "Size", ("a", Random("Smaller or larger", .3, .45, 3.0))));
            var mixed = Make("LerpVector4", "Orange to blue", ("a", new[] { 1, .34, .033, 1 }), ("b", new[] { .17, .45, 1.0, 1 }), ("c", Random("Which colour", 0, 1, 5.0)));
            Set("color", Make("Vector4ToColor", "Colour of the wings", ("a", mixed)));

            G.Block("Home", "The place each one flies about. The numbers put every next home into the largest gap, so the group stays spread; farther away it is wider.\n1 匹ずつの、飛び回る場所の中心です。次の場所がいつも一番空いた所に入る数なので、群れは散らばったままです。遠いほど広くなります。");
            var number = Add("Number, from a good start", new Pin(G.Add("CpuParticleId", "Particle ID"), "value"), 110.0);
            Pin Even(string name, double step) => Make("Fraction", name, ("a", Times(name + ": steps", number, step)));
            var depth = Mad("Depth", Even("Even in depth", .5497005), 1.2, -.9);
            var across = Times("Across", Mad("Left or right", Even("Even across", .8191725), 1.28, -.64), Less("Wider far away", 2.1, depth));
            var home = Make("ComposeVector3", "Home of this one", ("x", across), ("y", Mad("Height", Even("Even in height", .6710436), .9, .6)), ("z", depth));
            Remember(Home, home);
            Set("position", home);

            G.Block("Start", "Somewhere in a round, on the way from one corner to another.\n動きの途中、どこかの角から別の角へ向かうところで始まります。");
            Remember(Second, Random("Seconds in the first round", 0, .97, 7.0));
            Pin from = Make("Floor", "First corner", ("a", Random("0 to 4", 0, 4, 8.0)));
            var to = Make("Modulo", "Second corner", ("a", Add("Other than the first", from, Make("Floor", "1 to 3", ("a", Random("1 to 4", 1, 4, 9.0))))), ("b", 4.0));
            var next = NextCorner(from, to, Make("Floor", "0 or 1", ("a", Random("0 to 2", 0, 2, 10.0))));
            Remember(Corners, Make("ComposeVector3", "Last, this and next corner", ("x", from), ("y", to), ("z", next)));
        }

        // One round goes from the middle of two goals to the middle of the next two, as a bend that leaves towards the second goal and
        // arrives towards the third: so rounds join without a corner, however the goals lie. Lengths are metres and seconds.
        public void Fly()
        {
            var rounds = ButterflyRounds;
            G.Block("Clock", "Each one counts its own seconds and rounds, a little slower or faster than the others. Speed is for all: 1 is a real butterfly, 0.5 is half as fast.\n1 匹ずつ、自分の秒と回数を数えます。速さも少しずつ違います。Speed は全体の速さです。1 が本物の速さ、0.5 で半分になります。");
            var speed = new Pin(G.Add("Float", "Speed", ("value", "float", 1d)), null);
            var pace = Times("Speed of this one", speed, Random("Slower or faster", .857, 1.143, 20.0));
            var now = Mad("Seconds in the round", new Pin(_stage.In, "stepDelta"), pace, Remembered(Second));
            var length = Remembered(Length);
            var over = Make("Step", "Is the round over?", ("a", now), ("b", length));
            var second = Less("Seconds in this round", now, Times("Take the old round away", length, over));
            var round = Add("Which round", Remembered(Round), over);
            Remember(Second, second);
            Remember(Round, round);

            G.Block("This round", "One of the three rounds of the file at random, with a glide of its own length: some glide long, others hardly.\nファイルにある 3 回分の飛び方から 1 つを選びます。滑空の長さは毎回違い、よく滑空するチョウと、ほとんどしないチョウがいます。");
            var which = Make("Floor", "One of the three", ("a", Random("0 to 3", 0, 3, round, 1)));
            Pin Of(string name, Func<(double Up, double On, double Glide, double End), double> value) => Select(name, which, [.. rounds.Select(item => (object)Math.Round(value(item), 5))]);
            var start = Of("Where it begins in the file", item => item.Up);
            var up = Of("Rises until", item => item.On - item.Up);
            var on = Of("Beats until", item => item.Glide - item.Up);
            var stored = Of("Length in the file", item => item.End - item.Up);
            var calm = Add("How calm", Random("Calm or lively", .2, .8, 21.0), Random("This time", 0, .4, round, 2));
            var glide = Make("Max", "Glide of this round", ("a", Times("Shorter or longer", Less("Glide in the file", stored, on), calm)), ("b", Math.Round(2.2 * Beat, 4)));
            var end = Add("Length of this round", on, glide);
            Remember(Length, end);

            G.Block("Place in the animation", "The beats play as they are in the file. A longer glide only holds the wings longer. The curves below hold the same three rounds, 0.1 s apart.\n羽ばたきはファイルのまま再生します。滑空が長いときは、羽を長く止めておくだけです。下のカーブにも同じ 3 回分が 0.1 秒おきに入っています。");
            var early = Make("Min", "Beats, and into the glide", ("a", second), ("b", Add("Beats and one more", on, Math.Round(Beat, 4))));
            var left = Make("Min", "Out of the glide", ("a", Less("Seconds left", end, second)), ("b", Math.Round(Beat, 4)));
            var half = Mad("Middle of the glide", glide, .5, on);
            var late = Make("LogicRuntimeSelectFloat", "Before or after the middle", ("number", second), ("limit", half), ("below", early), ("reached", Less("From the end of the file's round", stored, left)));
            var seconds = Add("Seconds in the file", start, late);
            Remember(Wings, Times("Place, 0 to 1", seconds, Math.Round(1 / ButterflySeconds, 7)));
            var at = Mad("Seconds in the curves", which, Gap, seconds);

            G.Block("Goals", "Each goal lies near one of four corners about the home, never at the corner it comes from.\n目標は、中心のまわりの 4 つの角のどれかの近くです。今来た角へは戻りません。");
            var before = Remembered(Corners);
            var parts = G.Add("BreakVector3", "Corners before");
            G.Wire(before.Node, parts, "a", before.Port);
            var newest = NextCorner(new(parts, "y"), new(parts, "z"), Make("Floor", "0 or 1", ("a", Random("0 to 2", 0, 2, round, 3))));
            var moved = Make("ComposeVector3", "One corner on", ("x", new Pin(parts, "y")), ("y", new Pin(parts, "z")), ("z", newest));
            var corners = Make("LogicRuntimeSelectVector3", "Last, this and next corner", ("number", over), ("limit", .5), ("below", before), ("reached", moved));
            Remember(Corners, corners);
            var three = G.Add("BreakVector3", "Corners now");
            G.Wire(corners.Node, three, "a", corners.Port);
            object[] places = [.. new (string Name, double X, double Z)[] { ("Left, back", -.6, -.45), ("Right, front", .6, .45), ("Right, back", .6, -.45), ("Left, front", -.6, .45) }
                .Select(corner => (object)new Pin(G.Add("FloatX3", corner.Name, ("value", "vector3", new[] { corner.X, 0, corner.Z })), null))];
            var wide = Make("ScalarToVector3", "Size of its flight", ("a", Random("Narrow or wide", .75, 1.1, 24.0)));
            Pin Goal(string name, string corner, Pin number)
            {
                var spot = Make("MultiplyVector3", name + ": corner", ("a", Select(name + ": which corner", new(three, corner), places)), ("b", wide));
                var near = Make("RandomVector3", name + ": near it", ("sampleIndex", number), ("min", new[] { -.2, -.2, -.2 }), ("max", new[] { .2, .2, .2 }), ("nodeSeed", 4.0));
                return Make("AddVector3", name, ("a", spot), ("b", near));
            }
            var last = Goal("Last goal", "x", round);
            var goal = Goal("Goal", "y", Add("One on", round, 1.0));
            var next = Goal("Next goal", "z", Add("Two on", round, 2.0));

            // A curve over a part of the round whose length changes: part from 0 to 1, and its length for speeds a second.
            (Pin Part, Pin Seconds) Rest(string name, Pin from) =>
                (Make("InverseLerp", name + ": part", ("a", second), ("b", from), ("c", end)), Less(name + ": seconds", end, from));
            FCurveKey[] arrives = [Key(0, 0), Key(1, 0, 1)];

            G.Block("Way", "Past the goal with the first beats, then on to the next one.\n最初の羽ばたきで目標を過ぎ、そのまま次の目標へ向かいます。");
            var passed = Curve("Towards the goal", at, EachRound((rises, _) => [Key(0, 0, 0, 1.2), Key(rises + 1.2 * Beat, 1)]));
            var away = Rest("Towards the next", Less("One beat before the turn", up, Math.Round(Beat, 4)));
            var gone = Make("Ease", "How far to the next", ("t", away.Part), (EaseSchema.TypeParameter, EaseSchema.Speeds), (EaseSchema.EndSpeed, Times("Speed at the end", away.Seconds, 1.2)));
            var near = Make("LerpVector3", "To the goal", ("a", last), ("b", goal), ("c", Mad("From the middle", passed, .5, .5)));
            var bend = Make("MultiplyVector3", "And away from it", ("a", Make("SubtractVector3", "Goal to next", ("a", next), ("b", goal))),
                ("b", Make("ScalarToVector3", "To the middle", ("a", Times("Half of it", gone, .5)))));
            var level = Make("AddVector3", "Bend between the goals", ("a", near), ("b", bend));

            G.Block("Height", "The beats lift it, the glide lets it sink: never higher than the glide can bring down softly.\n羽ばたきで上がり、滑空で下がります。滑空でそっと下りられる高さまでしか上がりません。");
            var high = Make("Min", "How high (metres)", ("a", Times("By its beats", up, Random("Stronger or weaker", .2835, .4725, round, 5))), ("b", Times("By its glide", glide, .35)));
            var fall = Rest("Down", Add("A moment into the glide", on, .08));
            var lifted = Times("Up and down", Times("Up with the beats", high, Curve("Rises", at, EachRound((rises, beats) => [Key(0, 0), Key(rises, .92, .35), Key(beats + .08, 1)]))),
                Curve("Sinks", fall.Part, [Key(0, 1), Key(1, 0)]));
            var sinking = Curve("Still sinks at first", at, EachRound((rises, _) => [Key(0, 0, 0, -.15), Key(rises, 0)]));
            var height = Mad("Height above home", Times("Sinks at the end", fall.Seconds, -.15), Curve("Down at the end", fall.Part, arrives), Add("And", lifted, sinking));

            G.Block("Look ahead", "The front of the model is +Z. At the goal it turns to the next one, the short way round, and leans into the turn.\nモデルの正面は +Z です。目標のところで、次の目標のほうへ近いほうから向きを変え、内側へ体を傾けます。");
            Pin Heading(string name, Pin from, Pin to)
            {
                var way = Make("SubtractVector3", name + ": way", ("a", to), ("b", from));
                var split = G.Add("BreakVector3", name + ": X and Z");
                G.Wire(way.Node, split, "a", way.Port);
                return Times(name + " (degrees)", Make("ATan2", name, ("a", new Pin(split, "x")), ("b", new Pin(split, "z"))), Math.Round(180 / Math.PI, 5));
            }
            var old = Heading("Direction before", last, goal);
            var change = Less("After − before", Heading("Direction after", goal, next), old);
            var turn = Mad("The short way", Make("Fraction", "Within one turn", ("a", Mad("In turns, half a turn on", change, Math.Round(1 / 360.0, 8), .5))), 360.0, -180.0);
            var turned = Curve("How far it has turned", at, EachRound((rises, _) => [Key(0, 0), Key(rises - .5 * Beat, 0), Key(rises + Beat, 1)]));
            var yaw = Mad("Direction", turn, turned, old);
            var lean = Curve("How much it leans", at, EachRound((rises, _) => [Key(0, 0), Key(rises - .5 * Beat, 0), Key(rises + .5 * Beat, 1), Key(rises + 2 * Beat, 0)]));
            var roll = Times("Lean", Times("Into the turn", Make("Clamp", "Not more than this", ("a", turn), ("b", -91.7), ("c", 91.7)), -.6), lean);

            G.Block("Sway", "From one turn to the next it swings to one side and back; the body follows the swing.\n曲がってから次に曲がるまでに、横へ一度ふくらみます。体の向きもそれに合わせます。");
            var middle = Add("The turn", up, Math.Round(.25 * Beat, 4));
            var swing = Rest("After the turn", middle);
            var leg = Add("Which swing", round, Make("Step", "After the turn?", ("a", second), ("b", middle)));
            var far = Times("How far, and to which side", Random("6 to 12 cm", .06, .12, leg, 6), Make("Sign", "Left or right", ("a", Random("Minus or plus", -1, 1, leg, 7))));
            var first = EachRound((rises, _) => { var to = rises + .25 * Beat; return [Key(0, 0, 0, -4), Key(to * .4, -1), Key(to, 0)]; });
            FCurveKey[] outAndBack = [Key(0, 0), Key(.55, 1), Key(1, 0)], back = [Key(.55, 0), Key(1, 0, 1)];
            var aside = Times("Aside (metres)", far, Mad("Swing", Times("Speed at the end of it", swing.Seconds, -4.0), Curve("Back to the way", swing.Part, back),
                Add("Before and after the turn", Curve("Before the turn", at, first), Curve("Out and back", swing.Part, outAndBack))));
            var follows = Times("Turn of the body", Times("Degrees for each metre a second", far, Math.Round(.7 * 180 / Math.PI, 3)), Mad("Speed of the swing", Curve("Back: speed", swing.Part, SpeedOf(back)), -4.0,
                Add("Speed before and after", Curve("Before the turn: speed", at, SpeedOf(first)), Make("Divide", "For a second", ("a", Curve("Out and back: speed", swing.Part, SpeedOf(outAndBack))), ("b", swing.Seconds)))));

            G.Block("Place it", "All of it turned about the home, each butterfly another way.\n全体を中心のまわりに回します。向きは 1 匹ずつ違います。");
            Pin About(string name, object angle, double[] axis) => Make("QuaternionAxisAngle", name, ("axis", axis), ("angle", angle));
            double[] height3 = [0, 1, 0], body = [0, 0, 1];
            var facing = Random("Turned (degrees)", 0, 180, 22.0);
            var sideways = Make("QuaternionRotateVector", "Aside from the way", ("q", About("Its direction", yaw, height3)), ("vector", Make("ComposeVector3", "Aside", ("x", aside), ("y", height))));
            var local = Make("AddVector3", "On its way", ("a", level), ("b", sideways));
            var placed = Make("AddVector3", "About its home", ("a", Make("QuaternionRotateVector", "Turned", ("q", About("About the height", facing, height3)), ("vector", local))), ("b", Remembered(Home)));
            var world = Make("TransformPoint", "Place at the emitter", ("point", placed), ("matrix", new Pin(G.Add("CpuParticleEmitterInput", "Emitter Input"), "matrix")));
            Set("position", world);
            Set("orientation", Make("QuaternionMultiply", "Lean, then turn",
                ("a", About("Turn about the height", Add("Whole direction", Add("Direction and swing", yaw, follows), facing), height3)),
                ("b", About("Lean about the body", Less("Whole lean", roll, follows), body))));
        }
    }

    /// <summary>The bundled model with an animation, as its file.</summary>
    internal static byte[] ButterflyFile()
    {
        using var stream = EditorAssets.Open("Samples", Path.GetFileNameWithoutExtension(ButterflyAsset), Path.GetExtension(ButterflyAsset));
        using var bytes = new MemoryStream();
        stream.CopyTo(bytes);
        return bytes.ToArray();
    }

    // 120 frames a second: a beat lasts 0.1 s.
    private static GraphNodeSnapshot ButterflyCard(GraphNodeSnapshot node)
    {
        var bytes = ButterflyFile();
        return VertexAnimationCard.With(VertexAnimationCard.With(VertexAnimationCard.WithFile(node, ButterflyAsset), (VertexAnimationCard.RateParameter, "float", 120.0)),
            GltfAnimatedModel.Read(GltfFile.Read(bytes)), Convert.ToHexString(SHA256.HashData(bytes)), PreviewNativeLibrary.ResolveLibraryPath());
    }
}
