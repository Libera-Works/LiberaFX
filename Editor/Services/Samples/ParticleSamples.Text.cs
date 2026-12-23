using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #116 CpuTextBurst (docs/site/point-sets.md, Text): the points of a Text card, one particle each. The attributes Letter and
// LetterCenter let the letters gather, stand and burst one after the other. The particles never die; the time runs in turns.
public static partial class ParticleSamples
{
    public const string TextBurstName = "CpuTextBurst";
    private const string TextPointSet = "Word";
    private const double TextTurnSeconds = 8, TextBurstSecond = 3.4;

    private static GraphSnapshot TextBurst()
    {
        var root = new Builder();
        double[] cyan = [.4, 2.8, 4.2, 1], violet = [3, .6, 4.4, 1], ember = [6, 1.5, .25, 1];

        var spawn = new FireStage(false);
        spawn.AtEmitter(null, null);
        spawn.Set("life", spawn.G.Add("Float", "Never dies", ("value", "float", 1e9)), null);
        spawn.Set("size", spawn.G.Add("FloatX2", "Light", ("value", "vector2", new[] { .13, .13 })), null);
        spawn.Set("color", spawn.G.Add("Color", "Not seen yet", ("value", "color", new double[] { 0, 0, 0, 0 })), null);

        var update = new FireStage(true);
        var g = update.G;
        g.Block("Its point of the word", "One particle for each point of the Text. Letter is its number in the word, LetterCenter the middle of that letter.\nText の点ごとに粒が 1 つ。Letter は何文字目か、LetterCenter はその文字の中心です。");
        var number = g.Add("CpuParticleId", "Particle ID");
        var sample = g.Add("PointSetSample", "Own point", ("pointSet", "string", TextPointSet), ("domain", "string", "vertex"));
        g.Wire(number, sample, "index", "value");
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

        g.Block("Time of the letter", "Each letter starts a little after the one before it.\n文字ごとに、前の文字より少し遅れて始まります。");
        var clock = g.Add("Modulo", "Time in this turn", ("b", "float", TextTurnSeconds));
        g.Wire(update.In, clock, "a", "age");
        var wait = g.Add("Multiply", "Later for each letter", ("b", "float", .22));
        g.Wire(letter, wait, "a", "value");
        var comes = g.Add("Subtract", "Seconds since it comes");
        g.Wire(clock, comes, "a", "value"); g.Wire(wait, comes, "b");
        var loose = g.Add("Subtract", "Not all at once");
        g.Wire(comes, loose, "a"); g.Wire(update.Random("Own delay", 31, 0, .5), loose, "b", "value");
        var standing = g.Add("Mad", "Second of its burst", ("b", "float", .28), ("c", "float", TextBurstSecond));
        g.Wire(letter, standing, "a", "value");
        var after = g.Add("Subtract", "Seconds after the burst, or before it");
        g.Wire(clock, after, "a", "value"); g.Wire(standing, after, "b", "value");
        var since = g.Add("Max", "Seconds since the burst", ("b", "float", 0d));
        g.Wire(after, since, "a");

        g.Block("Gather", "From a loose cloud to its own point.\n散らばった所から、自分の点へ集まります。");
        var cloud = g.Add("RandomVector3", "Place in the cloud", ("sampleIndex", "float", 33d), ("min", "vector3", new[] { -1.6, -1.3, -1.6 }), ("max", "vector3", new[] { 1.6, 1.3, 1.6 }));
        var start = update.Sum(read, "Position", cloud, "value");
        var gather = g.Add("Smoothstep", "On its way (0 to 1)", ("b", "float", 0d), ("c", "float", 1.3));
        g.Wire(loose, gather, "a");
        var place = g.Add("LerpVector3", "Cloud → word");
        g.Wire(start, place, "a"); g.Wire(read, place, "b", "Position"); g.Wire(gather, place, "c", "value");

        g.Block("Burst", "Away from the middle of its letter: fast, then slower, and it falls.\n文字の中心から外へ。速く飛び出し、遅くなり、落ちます。");
        var away = g.Add("SubtractVector3", "Out of the letter");
        g.Wire(read, away, "a", "Position"); g.Wire(centre, away, "b", "value");
        var loosely = g.Add("RandomVector3", "Each its own way", ("sampleIndex", "float", 35d), ("min", "vector3", new[] { -.5, -.2, -.8 }), ("max", "vector3", new[] { .5, .9, .8 }));
        var way = update.Sum(away, null, loosely, "value");
        var slower = g.Add("Add", "Seconds + 0.4", ("b", "float", .4));
        g.Wire(since, slower, "a", "value");
        var part = g.Add("Divide", "Fast, then slower");
        g.Wire(since, part, "a", "value"); g.Wire(slower, part, "b");
        var far = g.Add("Multiply", "How far", ("b", "float", 2.2));
        g.Wire(part, far, "a");
        var far3 = g.Add("ScalarToVector3", "How far ×3");
        g.Wire(far, far3, "a");
        var thrown = g.Add("MultiplyVector3", "Thrown out");
        g.Wire(way, thrown, "a"); g.Wire(far3, thrown, "b");
        var square = g.Add("Multiply", "Seconds²");
        g.Wire(since, square, "a", "value"); g.Wire(since, square, "b", "value");
        var down = g.Add("Multiply", "Falls", ("b", "float", -.55));
        g.Wire(square, down, "a");
        var fall = g.Add("ComposeVector3", "Down");
        g.Wire(down, fall, "y");
        var flight = update.Sum(thrown, null, fall, "value");
        var emitter = g.Add("CpuParticleEmitterInput", "Emitter Input");
        var world = g.Add("TransformPoint", "In the world");
        g.Wire(update.Sum(place, "value", flight, null), world, "point"); g.Wire(emitter, world, "matrix", "matrix");
        update.Set("position", world, "value");

        g.Block("Light", "Cyan to violet across the word (UV0), an ember after the burst, then out.\n文字列の左から右へ水色から紫（UV0）。はじけると火の色になり、消えます。");
        var across = g.Add("BreakVector2", "Place across the word");
        g.Wire(read, across, "a", "UV0");
        var word = g.Add("LerpVector4", "Cyan → violet", ("a", "vector4", cyan), ("b", "vector4", violet));
        g.Wire(across, word, "c", "x");
        var hot = g.Add("Smoothstep", "Just burst", ("b", "float", 0d), ("c", "float", .12));
        g.Wire(since, hot, "a", "value");
        var burning = g.Add("LerpVector4", "Word → ember", ("b", "vector4", ember));
        g.Wire(word, burning, "a", "value"); g.Wire(hot, burning, "c", "value");
        var seen = g.Add("Smoothstep", "Comes into sight", ("b", "float", 0d), ("c", "float", .9));
        g.Wire(loose, seen, "a");
        var gone = g.Add("Smoothstep", "Goes out", ("b", "float", .3), ("c", "float", 2.1));
        g.Wire(since, gone, "a", "value");
        var lit = g.Add("LerpVector4", "From the dark", ("a", "vector4", new double[] { 0, 0, 0, 0 }));
        g.Wire(burning, lit, "b", "value"); g.Wire(seen, lit, "c", "value");
        var dark = g.Add("LerpVector4", "To the dark", ("b", "vector4", new double[] { 0, 0, 0, 0 }));
        g.Wire(lit, dark, "a", "value"); g.Wire(gone, dark, "c", "value");
        var colour = g.Add("Vector4ToColor", "Light colour");
        g.Wire(dark, colour, "a", "value");
        update.Set("color", colour, null);

        FireSystem(root, "Letters", 4096, OnePerPoint(TextPointSet), spawn, update, FireMaterial(root, "Glint material", GlintMaterial));
        var sets = new Builder();
        var text = sets.Add(TextPointSource.TextKind, "LIBERA", ("size", "float", 1.5), ("letterSpacing", "float", .05), ("spacing", "float", .045));
        sets.Wire(text, sets.Add(PointSetTable.OutputKind, TextPointSet, ("name", "string", TextPointSet)), "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", sets.Graph);
        root.Comment("CpuTextBurst · a word of particles (#116)\n" +
            "The Attribute Graph has a Text card; its points are the Point Set \"Word\". The Emission takes Point Set Count, so each point gets one particle. In Update the particle reads its point: Letter delays it, so the letters come and burst one after the other, and LetterCenter is where it is thrown away from.\n" +
            "For another word: Edit text... on the Text card. Nothing else changes; with many letters, a larger Spacing or Capacity.\n" +
            "Attribute Graph に Text カードがあり、その点が Point Set「Word」です。Emission は Point Set Count を使うので、点ごとに粒が 1 つ出ます。Update では粒が自分の点を読みます。Letter の分だけ遅れるので、文字が 1 つずつ集まり、1 つずつはじけます。LetterCenter から外へ飛びます。\n" +
            "ほかの言葉にするには、Text カードの「文字を編集...」を押します。ほかは変えません。文字が多いときは、間隔か Capacity を大きくします。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // One burst with a particle for each point of a Point Set.
    private static GraphSnapshot OnePerPoint(string set)
    {
        var graph = ParticleEmission.Create(Guid.NewGuid(), 0, 0).ChildGraph!;
        var initial = graph.Nodes.Single(node => node.Name == "Initial Burst");
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(PointSetCountBinding.Kind))!;
        var count = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "One for each point", initial.X - 480, initial.Y + 200,
            definition.PortType, definition.PortCategory, Parameters:
            [new("pointSet", "string", JsonSerializer.SerializeToElement(set)), new("domain", "string", JsonSerializer.SerializeToElement("vertex"))]);
        return graph with { Nodes = [.. graph.Nodes, count], Connections = [.. graph.Connections, new GraphConnectionSnapshot(count.Id, initial.Id, "value", "value")] };
    }
}
