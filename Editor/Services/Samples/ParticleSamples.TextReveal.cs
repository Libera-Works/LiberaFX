using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Samples;

// #138 CpuTextReveal (docs/site/one-by-one.md): the letters of a word turn up one after the other and go back. Update reads one
// number, Progress, and never its last place, so a falling Progress is the movement backwards.
public static partial class ParticleSamples
{
    public const string TextRevealName = "CpuTextReveal";
    // The whole word stands after one second: 5 letters wait 0.1 s each, and each takes 0.5 s.
    private const double RevealTurnSeconds = 5, RevealDelay = .1, RevealDuration = .5;
    private const string RevealWord = "LIBERA";

    private static GraphSnapshot TextReveal()
    {
        var root = new Builder();
        double[] cyan = [1, 7, 10, 1], violet = [7, 2.2, 11, 1], dark = [0, 0, 0, 0];

        var spawn = new FireStage(false);
        spawn.AtEmitter(null, null);
        spawn.Set("life", spawn.G.Add("Float", "Never dies", ("value", "float", 1e9)), null);
        spawn.Set("size", spawn.G.Add("FloatX2", "Light", ("value", "vector2", new[] { .1, .1 })), null);
        spawn.Set("color", spawn.G.Add("Color", "Not seen yet", ("value", "color", dark)), null);

        var update = new FireStage(true);
        var g = update.G;
        g.Block("Progress", "0: no letter is there. 1: the whole word stands. The curve moves it up in one second, waits, and moves it down.\nIn a game, put a Particle Input Float here in place of these three cards.\n0 は文字がまだない状態、1 は全部そろった状態です。カーブが 1 秒で上げて、待って、下げます。\nゲームでは、この 3 枚のかわりに Particle Input Float を置きます。");
        var clock = g.Add("Modulo", "Time in this turn", ("b", "float", RevealTurnSeconds));
        g.Wire(g.Add("Time", "Time"), clock, "a");
        var progress = g.AddCurve("Progress", new FCurveSnapshot([.. new[] { (0d, 0d), (1, 1), (3.2, 1), (4.2, 0) }.Select(key =>
            new FCurveKey(Guid.NewGuid(), key.Item1, key.Item2, 0, 0, CurveInterpolation.Linear))]));
        g.Wire(clock, progress, "time", "value");

        g.Block("Its point of the word", "One particle for each point of the Text. Letter is its number in the word, LetterCenter the middle of that letter.\nText の点ごとに粒が 1 つ。Letter は何文字目か、LetterCenter はその文字の中心です。");
        var sample = g.Add("PointSetSample", "Own point", ("pointSet", "string", TextPointSet), ("domain", "string", "vertex"));
        g.Wire(g.Add("CpuParticleId", "Particle ID"), sample, "index", "value");
        var read = g.Add("PointSetRead", "Its place");
        g.Wire(sample, read, "location", "location");
        Guid Attribute(string name, string type)
        {
            var value = g.Add("PointSetReadAttribute", name, ("attribute", "string", name), ("type", "string", type));
            g.Wire(sample, value, "location", "location");
            return value;
        }
        var letter = Attribute("Letter", "Float");
        var centre = Attribute("LetterCenter", "Float3");

        g.Block("One by one", "Progress × the length of the whole movement is the time. Ease gives the movement its character.\nProgress × 全体の長さが時間です。Ease が動きの感じを決めます。");
        var seconds = g.Add("Multiply", "Seconds of the movement", ("b", "float", (RevealWord.Length - 1) * RevealDelay + RevealDuration));
        g.Wire(progress, seconds, "a");
        var turn = g.Module(CpuParticleModuleLibrary.OneByOneId, null, ("Delay", RevealDelay), ("Duration", RevealDuration));
        g.Wire(seconds, turn.Node.Id, turn.In("Time")); g.Wire(letter, turn.Node.Id, turn.In("Number"), "value");
        var amount = g.Add("Ease", "Amount, eased", ("type", "enum:74305ac1-91b2-4c33-8d44-00000000013a", 8));
        g.Wire(turn.Node.Id, amount, "t", turn.Out("Amount"));

        g.Block("Turns up", "Each letter lies flat around its own middle, and stands when Amount is 1.\n文字はそれぞれの中心を軸に倒れていて、Amount が 1 になると立ちます。");
        var own = g.Add("SubtractVector3", "Out of the middle of its letter");
        g.Wire(read, own, "a", "Position"); g.Wire(centre, own, "b", "value");
        var angle = g.Add("Lerp", "Lies → stands (degrees)", ("a", "float", -90d), ("b", "float", 0d));
        g.Wire(amount, angle, "c", "value");
        var axis = g.Add("ComposeVector3", "Around the line of the word");
        g.Wire(angle, axis, "x", "value");
        var pose = g.Add("Transform", "Pose of the letter");
        g.Wire(centre, pose, "position", "value"); g.Wire(axis, pose, "rotation", "value");
        var place = g.Add("TransformPoint", "Its place now");
        g.Wire(own, place, "point"); g.Wire(pose, place, "matrix", "value");
        var world = g.Add("TransformPoint", "In the world");
        g.Wire(place, world, "point", "value"); g.Wire(g.Add("CpuParticleEmitterInput", "Emitter Input"), world, "matrix", "matrix");
        update.Set("position", world, "value");

        g.Block("Light", "Cyan to violet across the word (UV0), out of the dark with Amount.\n文字列の左から右へ水色から紫（UV0）。Amount とともに明るくなります。");
        var across = g.Add("BreakVector2", "Place across the word");
        g.Wire(read, across, "a", "UV0");
        var word = g.Add("LerpVector4", "Cyan → violet", ("a", "vector4", cyan), ("b", "vector4", violet));
        g.Wire(across, word, "c", "x");
        var lit = g.Add("LerpVector4", "From the dark", ("a", "vector4", dark));
        g.Wire(word, lit, "b", "value"); g.Wire(amount, lit, "c", "value");
        var colour = g.Add("Vector4ToColor", "Light colour");
        g.Wire(lit, colour, "a", "value");
        update.Set("color", colour, null);

        FireSystem(root, "Letters", 4096, OnePerPoint(TextPointSet), spawn, update, FireMaterial(root, "Glint material", GlintMaterial));
        var sets = new Builder();
        var text = sets.Add(TextPointSource.TextKind, RevealWord, ("size", "float", 1.5), ("letterSpacing", "float", .08), ("spacing", "float", .04));
        sets.Wire(text, sets.Add(PointSetTable.OutputKind, TextPointSet, ("name", "string", TextPointSet)), "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", sets.Graph);
        root.Comment("CpuTextReveal · a word that comes letter by letter, and goes back\n" +
            "Update reads one number, Progress, and works out every place from it. When Progress falls, the letters go back the way they came; when it stops, they stop. In a game, put a Particle Input Float in place of the block Progress, wire an Input Property to it, and let the game move it.\n" +
            "Update は 1 つの数 Progress だけを読み、そこから場所を計算します。Progress が下がると文字は来た道を戻り、止まると文字も止まります。ゲームでは、ブロック Progress のかわりに Particle Input Float を置き、Input Property をつないで、ゲームから動かします。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }
}
