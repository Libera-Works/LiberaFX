using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Samples;

// #138 CpuTextReveal (docs/site/one-by-one.md): the letters of a word turn up one after the other, drift away as dust from the
// last to the first, come home, and lie down again. Update reads one number, Progress, and never its last place, so a falling
// Progress is the movement backwards, also for the dust. The flow stands still, so Spawn works out the way of each point once, and
// Update only moves the point along it.
public static partial class ParticleSamples
{
    public const string TextRevealName = "CpuTextReveal";
    private const string RevealWord = "LIBERA FX";
    private const int RevealLetters = 8; // Letter does not count the space: F is 6, X is 7
    // The whole word stands after 1.2 seconds: 7 letters wait 0.1 s each, and each takes 0.5 s.
    private const double RevealDelay = .1, RevealDuration = .5, RevealSeconds = 1.2;
    // Seconds of the drift: from a letter to the next one, from the first point of a letter to the last, a random part, and the time
    // a point is on its way. It is dark at DriftDark of the way, which the last one has reached after DriftSeconds.
    private const double DriftDelay = .3, DriftWithin = 1.12, DriftRagged = .4, DriftTravel = 1.9, DriftSeconds = 5.2, DriftDark = .93;
    // Seconds of a turn: the word stands, drifts away, is gone, comes, is home, and lies down.
    private static readonly (double Time, double Progress)[] RevealKeys =
        [(0, 0), (RevealSeconds, 1), (2.2, 1), (7.4, 2), (7.5, 2), (10.5, 1), (11.3, 1), (12.5, 0)];

    // What a point keeps from its birth: the three places its way bends to, when it lets go (seconds of the drift), and its colour.
    private const string RevealWay = "Way ", RevealLetsGo = "Lets go", RevealColour = "Light";
    private static readonly ParticleAttribute[] RevealAttributes =
        [new(RevealWay + 1, "FloatX3"), new(RevealWay + 2, "FloatX3"), new(RevealWay + 3, "FloatX3"), new(RevealLetsGo, "Float"), new(RevealColour, "FloatX4")];

    private static GraphSnapshot TextReveal()
    {
        var root = new Builder();
        double[] dark = [0, 0, 0, 0];

        // Spawn works out what never changes: when the point lets go, its way, and its colour.
        var spawn = new FireStage(false);
        var g = spawn.G;
        g.Replace(spawn.Out, g.Node(spawn.Out) with { Parameters = ParticleAttributeSchema.WithList(g.Node(spawn.Out).Parameters, RevealAttributes) });
        g.Block("Once for each point", "One particle for each point of the Text. When it lets go, its way and its colour never change, so they are worked out here, once, and kept as attributes.\nThe flow does not change with time either: Update moves the point along its way and asks no noise.\nText の点ごとに粒が 1 つ。離れる時刻、道、色はずっと変わらないので、ここで一度だけ計算して、属性に入れておきます。\n流れも時間で変わりません。Update は粒を道の上で動かすだけで、ノイズは読みません。");
        spawn.AtEmitter(null, null);
        spawn.Set("life", g.Add("Float", "Never dies", ("value", "float", 1e9)), null);
        spawn.Set("size", g.Add("FloatX2", "Light", ("value", "vector2", new[] { .075, .075 })), null);
        spawn.Set("color", g.Add("Color", "Not seen yet", ("value", "color", dark)), null);
        var point = RevealPoint(g, g.Add("CpuParticleId", "Particle ID"), "value");
        var lets = RevealLetsGoGroup().AddTo(g, "When it lets go");
        lets.From("Letter", point.Read("Letter", "Float"), "value"); lets.From("Place in the letter", point.Read("LetterPlace", "Float2"), "value");
        spawn.Set(ParticleAttributeSchema.PinId(RevealLetsGo), lets.Node, lets.Out(RevealLetsGo));
        var way = RevealWayGroup().AddTo(g, "Its way with the flow");
        way.From("Place", point.Place, "Position");
        for (var number = 1; number <= 3; number++) spawn.Set(ParticleAttributeSchema.PinId(RevealWay + number), way.Node, way.Out(RevealWay + number));
        var across = g.Add("BreakVector2", "Place across the word");
        g.Wire(point.Place, across, "a", "UV0");
        var word = g.Add("LerpVector4", "Cyan → violet", ("a", "vector4", new[] { 1, 7, 10, 1d }), ("b", "vector4", new[] { 7, 2.2, 11, 1 }));
        g.Wire(across, word, "c", "x");
        spawn.Set(ParticleAttributeSchema.PinId(RevealColour), word, "value");

        // Update reads from left to right: the time, the turn of the letter, stands up, drifts away, light.
        var update = new FireStage(true);
        g = update.G;
        g.Block("Every frame: one number, Progress", "0: no letter is there. 1: the whole word stands. 2: every letter has drifted away. The curve moves it up, waits, and moves it down.\nIn a game, put a Particle Input Scalar here in place of Time, Time in this turn and Progress.\nFrom left to right: Progress, the turn of the letter, Stands up, Drifts away, Light and size. Select a card to change its numbers in the Inspector.\n0 は文字がまだない状態、1 は全部そろった状態、2 は全部の文字が流れて消えた状態です。カーブが上げて、待って、下げます。\nゲームでは、Time、Time in this turn、Progress の 3 枚のかわりに Particle Input Scalar を置きます。\n左から右へ、Progress、文字の順番、立ち上がる、流れる、光と大きさ、と読みます。カードを選ぶと、インスペクターでその数を変えられます。");
        var clock = g.Add("Modulo", "Time in this turn", ("b", "float", Math.Round(RevealKeys[^1].Time + .3, 3)));
        g.Wire(g.Add("Time", "Time"), clock, "a");
        var progress = g.AddCurve("Progress", new FCurveSnapshot([.. RevealKeys.Select(key =>
            new FCurveKey(Guid.NewGuid(), key.Time, key.Progress, 0, 0, CurveInterpolation.Linear))]));
        g.Wire(clock, progress, "time", "value");
        point = RevealPoint(g, update.In, "id");
        // Above 1 every letter stands. Ease gives the movement its character.
        var seconds = g.Add("Multiply", "Seconds of the movement", ("b", "float", RevealSeconds));
        g.Wire(progress, seconds, "a");
        var turn = g.Module(CpuParticleModuleLibrary.OneByOneId, null, ("Delay", RevealDelay), ("Duration", RevealDuration));
        g.Wire(seconds, turn.Node.Id, turn.In("Time")); g.Wire(point.Read("Letter", "Float"), turn.Node.Id, turn.In("Number"), "value");
        var amount = g.Add("Ease", "Amount, eased", ("type", "enum:74305ac1-91b2-4c33-8d44-00000000013a", 8));
        g.Wire(turn.Node.Id, amount, "t", turn.Out("Amount"));

        var stands = RevealStandsUp().AddTo(g, "Stands up");
        stands.From("Amount", amount, "value"); stands.From("Place", point.Place, "Position"); stands.From("Middle of its letter", point.Read("LetterCenter", "Float3"), "value");
        var drifts = RevealDriftsAway().AddTo(g, "Drifts away");
        drifts.From("Place", stands.Node, stands.Out("Place")); drifts.From("Progress", progress, null);
        var world = g.Add("TransformPoint", "In the world");
        g.Wire(g.Add("CpuParticleEmitterInput", "Emitter Input"), world, "matrix", "matrix");
        g.Wire(drifts.Node, world, "point", drifts.Out("Place"));
        update.Set("position", world, "value");
        var light = RevealLight().AddTo(g, "Light and size");
        light.From("Amount", amount, "value"); light.From("Left", drifts.Node, drifts.Out("Left"));
        update.Set("size", light.Node, light.Out("Size")); update.Set("color", light.Node, light.Out("Colour"));

        var letters = FireSystem(root, "Letters", 4096, OnePerPoint(TextPointSet), spawn, update, FireMaterial(root, "Glint material", GlintMaterial));
        root.Replace(letters, ParticleAttributeSchema.Synchronize(root.Node(letters), RevealAttributes));
        var sets = new Builder();
        var text = sets.Add(TextPointSource.TextKind, RevealWord, ("curves", "string", Convert.ToBase64String(LiberaFx.Services.PointSets.TextFonts.Read(RevealWord, "", "", 700, null, null).Encode())),
            ("text", "string", RevealWord), ("size", "float", 1.2), ("letterSpacing", "float", .08), ("spacing", "float", .03));
        sets.Wire(text, sets.Add(PointSetTable.OutputKind, TextPointSet, ("name", "string", TextPointSet)), "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", sets.Graph);
        root.Comment("CpuTextReveal · a word that comes letter by letter, and turns to dust\n" +
            "Update reads one number, Progress, and works out every place from it. From 0 to 1 the letters stand up; from 1 to 2 they drift away, the last letter first. When Progress falls, everything goes back the way it came, the dust too; when it stops, it stops. The flow of the dust does not change with time, so Spawn works out the way of each point once, and Update only moves the point along it: that is much cheaper than asking the noise in every frame. In a game, put a Particle Input Scalar in place of the block Progress, wire an Input Property to it, and let the game move it.\n" +
            "Update は 1 つの数 Progress だけを読み、そこから場所を計算します。0〜1 で文字が立ち上がり、1〜2 で最後の文字から順に粒になって流れます。Progress が下がると、流れた粒も文字も来た道を戻り、止まると止まります。粒が乗る流れは時間で変わらないので、道は生まれたときに Spawn で一度だけ計算し、Update はその道の上を動かすだけです。毎フレームノイズを読むより、ずっと軽くなります。ゲームでは、ブロック Progress のかわりに Particle Input Scalar を置き、Input Property をつないで、ゲームから動かします。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // The particle's own point of the word: its place, and what the Text says about it.
    private sealed record RevealOwnPoint(Builder Graph, Guid Sample, Guid Place)
    {
        public Guid Read(string name, string type)
        {
            var value = Graph.Add("PointSetReadAttribute", name, ("attribute", "string", name), ("type", "string", type));
            Graph.Wire(Sample, value, "location", "location");
            return value;
        }
    }
    private static RevealOwnPoint RevealPoint(Builder g, Guid number, string port)
    {
        var sample = g.Add("PointSetSample", "Own point", ("pointSet", "string", TextPointSet), ("domain", "string", "vertex"));
        g.Wire(number, sample, "index", port);
        var place = g.Add("PointSetRead", "Its place in the word");
        g.Wire(sample, place, "location", "location");
        return new(g, sample, place);
    }

    // A Graph Group in the making: named inputs, of which those without a wire are the numbers on its card, and named outputs.
    private sealed class RevealGroup
    {
        public readonly Builder G = new();
        private readonly Dictionary<string, string> _inputs = [], _outputs = [];
        private Builder? _parent;
        public Guid Node { get; private set; }
        public RevealGroup(string title, string text) => G.Block(title, text);
        public Guid In(string type, string name, object value)
        {
            var id = G.Add("GroupInput" + type, name, ("value", type.ToLowerInvariant(), value));
            _inputs[name] = GroupBoundarySchema.InputPortId(id);
            return id;
        }
        public void Gives(string type, string name, Guid source, string? port)
        {
            var id = G.Add("GroupOutput" + type, name);
            _outputs[name] = GroupBoundarySchema.OutputPortId(id);
            G.Wire(source, id, null, port);
        }
        public RevealGroup AddTo(Builder parent, string name) { (_parent, Node) = (parent, parent.AddChild("GraphGroup", name, G.Graph)); return this; }
        public void From(string input, Guid source, string? port) => _parent!.Wire(source, Node, _inputs[input], port);
        public string Out(string name) => _outputs[name];
    }

    private static RevealGroup RevealLetsGoGroup()
    {
        var group = new RevealGroup("When it lets go", "In seconds of the drift. The last letter goes first: 7 is X, the space is not counted. In a letter, the right upper edge goes first, the left lower one last, and a random number keeps the edge loose.\nWith a time between letters as long as the whole drift, only the last letter goes.\n流れ始めてからの秒数です。最後の文字から始まります。X は 7 番です（空白は数えません）。文字の中では右上の端から順に離れ、左下が最後です。乱数で端をばらけさせます。\n文字と文字の間を、流れる時間全体と同じ長さにすると、最後の文字だけが流れます。");
        var g = group.G;
        var letter = group.In("Float", "Letter", 0d);
        var last = g.Add("Subtract", "The last letter first", ("a", "float", RevealLetters - 1d));
        g.Wire(letter, last, "b");
        var turn = g.Add("Multiply", "When its letter goes");
        g.Wire(last, turn, "a"); g.Wire(group.In("Float", "Seconds between letters", DriftDelay), turn, "b");
        var edge = g.Add("DotVector2", "Near the edge that goes first", ("b", "vector2", new[] { .65, .35 }));
        g.Wire(group.In("Vector2", "Place in the letter", new double[] { 0, 0 }), edge, "a");
        var far = g.Add("Subtract", "Far from that edge", ("a", "float", 1d));
        g.Wire(edge, far, "b", "value");
        var loose = g.Add("RandomFloat", "Not in a row", ("sampleIndex", "float", 41d), ("min", "float", 0d), ("max", "float", DriftRagged));
        var inLetter = g.Add("Mad", "Seconds after its letter");
        g.Wire(far, inLetter, "a"); g.Wire(group.In("Float", "Seconds within a letter", DriftWithin), inLetter, "b"); g.Wire(loose, inLetter, "c", "value");
        var begins = g.Add("Add", "Both together");
        g.Wire(turn, begins, "a"); g.Wire(inLetter, begins, "b", "value");
        group.Gives("Float", RevealLetsGo, begins, null);
        return group;
    }

    private static RevealGroup RevealWayGroup()
    {
        var group = new RevealGroup("Its way with the flow", "Every point walks along the same flow, so neighbours go together at first. Each enters it a little beside its place, so they part later. Each step asks the curl noise at the place where the last one ended.\nどの粒も同じ流れに乗るので、はじめは隣どうしがいっしょに動きます。入る場所を少しずらしてあるので、だんだん離れます。1 歩ごとに、前の歩が終わった場所でカール ノイズを読みます。");
        var g = group.G;
        var scatter = g.Add("RandomVector3", "A little beside it", ("sampleIndex", "float", 42d), ("min", "vector3", new[] { -.04, -.04, -.04 }), ("max", "vector3", new[] { .04, .04, .04 }));
        var at = g.Add("AddVector3", "Where it meets the flow");
        g.Wire(group.In("Vector3", "Place", new double[] { 0, 0, 0 }), at, "a"); g.Wire(scatter, at, "b", "value");
        var swirls = g.Add("ScalarToVector3", "Size ×3");
        g.Wire(group.In("Float", "Size of the swirls", 1.25), swirls, "a");
        var part = g.Add("Divide", "Three steps", ("b", "float", 3d));
        g.Wire(group.In("Float", "Distance", 3.4), part, "a");
        var step = g.Add("ScalarToVector3", "Step ×3");
        g.Wire(part, step, "a");
        for (var number = 1; number <= 3; number++)
        {
            var scaled = g.Add("DivideVector3", $"{number}: in swirls");
            g.Wire(at, scaled, "a"); g.Wire(swirls, scaled, "b");
            var flow = g.Add("CurlNoise", $"{number}: the flow here", ("seed", "float", 3d), ("octaves", "float", 2d), ("gain", "float", .5));
            g.Wire(scaled, flow, "position");
            var move = g.Add("MultiplyVector3", $"{number}: a step");
            g.Wire(flow, move, "a", "value"); g.Wire(step, move, "b");
            var next = g.Add("AddVector3", $"{number}: its new place");
            g.Wire(at, next, "a"); g.Wire(move, next, "b");
            group.Gives("Vector3", RevealWay + number, at = next, null);
        }
        return group;
    }

    private static RevealGroup RevealStandsUp()
    {
        var group = new RevealGroup("Stands up", "Each letter lies flat around its own middle, and stands when Amount is 1.\n文字はそれぞれの中心を軸に倒れていて、Amount が 1 になると立ちます。");
        var g = group.G;
        var amount = group.In("Float", "Amount", 0d); var place = group.In("Vector3", "Place", new double[] { 0, 0, 0 }); var centre = group.In("Vector3", "Middle of its letter", new double[] { 0, 0, 0 });
        var own = g.Add("SubtractVector3", "Out of the middle of its letter");
        g.Wire(place, own, "a"); g.Wire(centre, own, "b");
        var angle = g.Add("Lerp", "Lies → stands (degrees)", ("b", "float", 0d));
        g.Wire(group.In("Float", "Degrees at first", -90d), angle, "a"); g.Wire(amount, angle, "c");
        var axis = g.Add("ComposeVector3", "Around the line of the word");
        g.Wire(angle, axis, "x", "value");
        var pose = g.Add("Transform", "Pose of the letter");
        g.Wire(centre, pose, "position"); g.Wire(axis, pose, "rotation", "value");
        var now = g.Add("TransformPoint", "Its place now");
        g.Wire(own, now, "point"); g.Wire(pose, now, "matrix", "value");
        group.Gives("Vector3", "Place", now, "value");
        return group;
    }

    private static RevealGroup RevealDriftsAway()
    {
        var group = new RevealGroup("Drifts away", "Above 1, Progress is the time of the drift. Each point lets go at its own second and moves along the way that Spawn worked out, so the same number is always the same place. Left is what is left of the point: 1 whole, 0 gone; it goes dark and small only near the end.\nProgress が 1 を超えた分が、流れる時間です。粒はそれぞれの秒に離れ、Spawn で計算しておいた道を進みます。同じ数なら、いつも同じ場所です。Left は残りの量で、1 はそのまま、0 は消えた状態です。終わり近くで暗く小さくなります。");
        var g = group.G;
        Guid Kept(string name) => g.Add(ParticleAttributeSchema.ReadKind, name, (ParticleAttributeSchema.Attribute, "string", name),
            (ParticleAttributeSchema.Type, "string", RevealAttributes.Single(item => item.Name == name).Type));
        var after = g.Add("Subtract", "Above 1", ("b", "float", 1d));
        g.Wire(group.In("Float", "Progress", 0d), after, "a");
        var seconds = g.Add("Multiply", "Seconds of the drift");
        g.Wire(after, seconds, "a"); g.Wire(group.In("Float", "Seconds of the whole drift", DriftSeconds), seconds, "b");
        var begins = Kept(RevealLetsGo);
        var ends = g.Add("Add", "When it is gone");
        g.Wire(begins, ends, "a", "value"); g.Wire(group.In("Float", "Seconds on the way", DriftTravel), ends, "b");
        var way = g.Add("Smoothstep", "How far on its way");
        g.Wire(seconds, way, "a"); g.Wire(begins, way, "b", "value"); g.Wire(ends, way, "c");
        var curve = RevealCurve().AddTo(g, "Smooth curve");
        curve.From("From", group.In("Vector3", "Place", new double[] { 0, 0, 0 }), null);
        for (var number = 1; number <= 3; number++) curve.From(number == 3 ? "To" : "Bend " + number, Kept(RevealWay + number), "value");
        curve.From("Part", way, "value");
        group.Gives("Vector3", "Place", curve.Node, curve.Out("Place"));
        var fading = g.Add("Smoothstep", "Goes dark late", ("b", "float", .6), ("c", "float", DriftDark));
        g.Wire(way, fading, "a", "value");
        var left = g.Add("Subtract", "1 − that", ("a", "float", 1d));
        g.Wire(fading, left, "b", "value");
        group.Gives("Float", "Left", left, null);
        return group;
    }

    private static RevealGroup RevealCurve()
    {
        var group = new RevealGroup("Smooth curve", "One curve without corners from From to To. It bends towards the two Bend places without touching them. Part 0 is the start, 1 the end.\nFrom から To まで、角のない 1 本の曲線です。2 つの Bend の方へ曲がりますが、そこは通りません。Part が 0 で始まり、1 で終わりです。");
        var g = group.G;
        Guid Place(string name) => group.In("Vector3", name, new double[] { 0, 0, 0 });
        (Guid Node, string? Port)[] places = [(Place("From"), null), (Place("Bend 1"), null), (Place("Bend 2"), null), (Place("To"), null)];
        var part = group.In("Float", "Part", 0d);
        while (places.Length > 1)
            places = [.. places.Zip(places.Skip(1), (from, to) =>
            {
                var between = g.Add("LerpVector3", places.Length == 2 ? "Place on the curve" : "Between two");
                g.Wire(from.Node, between, "a", from.Port); g.Wire(to.Node, between, "b", to.Port); g.Wire(part, between, "c");
                return (between, (string?)"value");
            })];
        group.Gives("Vector3", "Place", places[0].Node, places[0].Port);
        return group;
    }

    private static RevealGroup RevealLight()
    {
        var group = new RevealGroup("Light and size", "The colour that Spawn chose, out of the dark with Amount and back into it with Left. The point gets smaller as it goes.\nSpawn で選んだ色です。Amount とともに明るくなり、Left とともに暗く、小さくなります。");
        var g = group.G;
        var amount = group.In("Float", "Amount", 1d); var left = group.In("Float", "Left", 1d);
        var bright = g.Add("Multiply", "There, and not gone");
        g.Wire(amount, bright, "a"); g.Wire(left, bright, "b");
        var lit = g.Add("LerpVector4", "From the dark", ("a", "vector4", new double[] { 0, 0, 0, 0 }));
        g.Wire(g.Add(ParticleAttributeSchema.ReadKind, RevealColour, (ParticleAttributeSchema.Attribute, "string", RevealColour), (ParticleAttributeSchema.Type, "string", "FloatX4")), lit, "b", "value");
        g.Wire(bright, lit, "c");
        var colour = g.Add("Vector4ToColor", "Light colour");
        g.Wire(lit, colour, "a", "value");
        var size = g.Add("LerpVector2", "Smaller as it goes");
        g.Wire(group.In("Vector2", "Size when gone", new[] { .026, .026 }), size, "a"); g.Wire(group.In("Vector2", "Size in the word", new[] { .075, .075 }), size, "b"); g.Wire(left, size, "c");
        group.Gives("Color", "Colour", colour, null);
        group.Gives("Vector2", "Size", size, "value");
        return group;
    }
}
