using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Samples;

// #542 Snow crystals from the groups Snow Crystal and Snow Crystal Look: this sample shows them close and growing, WeatherSnow uses them as snow.
public static partial class ParticleSamples
{
    public const string SnowCrystalsName = "SnowCrystals";

    private static GraphSnapshot SnowCrystals()
    {
        var root = new Builder();
        root.Block("Crystals", "The group Snow Crystal grows nine crystals at export and puts them side by side into one texture. Nothing is calculated again while the effect runs. Another Seed gives nine others. " +
            "On the Result of the texture are Repeat, 128 Cells, Mirror Six-fold and 9 Pictures.\n" +
            "グループ「Snow Crystal」が、書き出しのときに 9 個の結晶を育てて、1 枚のテクスチャに並べます。再生中に計算し直すことはありません。Seed を変えると、別の 9 個になります。" +
            "テクスチャの結果ノードでは、「繰り返す」をオン、「マスの数」を 128、「ミラー」を「六方向」、「絵の枚数」を 9 にしています。");
        var crystals = CrystalTexture(root, "Nine crystals", 9, 128, 1024, 3);
        root.Block("Look", "Snow Crystal Look gives light and colour with one read of the texture. Growth is the age of the particle through a Curve: the crystal grows for two thirds of its life. Turn is its age, too, so the light stays while the crystal turns.\n" +
            "「Snow Crystal Look」が、テクスチャを 1 回読むだけで、光と色をつけます。Growth には、パーティクルの年齢をカーブに通してつなぎます。寿命の 3 分の 2 をかけて育ちます。Turn にも年齢をつないであるので、結晶が回っても光の向きは変わりません。");
        var look = CrystalMaterial(root, "Growing crystal", crystals, 9, (graph, group) =>
        {
            var age = graph.Add("ImageParticleNormalizedAge", "Particle Normalized Age");
            var growth = graph.Add("ImageCurve", "Grows for two thirds of its life", ("curve", CurveParameter.Type, new[]
            {
                new { time = 0d, value = .03, interpolation = "linear" }, new { time = .66, value = 1d, interpolation = "linear" }, new { time = 1d, value = 1d, interpolation = "linear" }
            }));
            graph.Wire(age, growth, "a", "value"); graph.Wire(growth, group.Node.Id, group.In("Growth"), "value");
            var turn = graph.Add("ImageMultiply", "An eighth of a turn");
            graph.Wire(age, turn, "a", "value"); graph.Wire(graph.Add("ImageConstant", "Part of a turn", [.. Four(.12)]), turn, "b", "value");
            graph.Wire(turn, group.Node.Id, group.In("Turn"), "value");
            graph.Wire(graph.Add("ImageParticleColor", "Particle Color"), group.Node.Id, group.In("Colour"), "value");
        });

        root.Block("Floating crystals", "About one new crystal a second. It sinks slowly and fades at the end.\n1 秒におよそ 1 個ずつ生まれます。ゆっくり沈み、最後に消えていきます。");
        root.Add("OwnerMatrix", "Owner Matrix"); // where the game puts the effect
        var spawn = new FireStage(update: false);
        spawn.Set("position", spawn.G.Emit("Crystal area", "Crystal area", "Box", [2.5, 1.1, .8], [0, 1.75, 0], follow: true), "position");
        spawn.Set("velocity", spawn.G.Add("RandomVector3", "Slow fall", ("sampleIndex", "float", 3d), ("min", "vector3", new[] { -.04, -.09, 0 }), ("max", "vector3", new[] { .04, -.03, 0 })), "value");
        spawn.Init((9, 12), [.8, .8], .4, [.93, .975, 1, 1]);
        var update = new FireStage(update: true);
        update.Move(0, 0);
        update.Colour([.93, .975, 1, 1], [.93, .975, 1, 1], [(0, 1), (.85, 1), (1, 0)]);
        FireSystem(root, "Floating crystals", 32, ParticleEmission.Create(Guid.NewGuid(), 1, 0).ChildGraph!, spawn, update, look);
        return root.Graph with { AutoDestroyWhenIdle = false, WarmupTime = 8, WarmupFps = 10 };
    }

    private static IEnumerable<(string, string, object)> Four(double all) => new[] { "red", "green", "blue", "alpha" }.Select(channel => (channel, "float", (object)all));

    /// <summary>A Procedural Texture with the group Snow Crystal, and the settings of the Result that go with it.</summary>
    private static Guid CrystalTexture(Builder root, string name, int crystals, int cells, int resolution, int seed)
    {
        var graph = new Builder();
        var group = graph.Place(SnowCrystalGraphLibrary.Place(SnowCrystalGraphLibrary.CrystalId, null, ("Seed", seed), ("Crystals", crystals), ("Cells", (double)cells)));
        var result = graph.Add(ProceduralPixelGraph.ResultKind, "Image Result", ("repeat", "bool", true), ("repeatSteps", "int", SnowCrystalGraphLibrary.Steps), ("repeatCells", "int", cells),
            ("repeatMirror", "string", "sixFold"), ("repeatPictures", "int", crystals));
        foreach (var port in new[] { "Color", "Start", "Next" }) graph.Wire(group.Node.Id, result, port.ToLowerInvariant(), group.Out(port));
        return root.AddChild("ProceduralTexture", name, graph.Graph, ("resolution", "int", resolution), (CardGraph.DisplayParameter, "string", CardGraph.NodesDisplay));
    }

    /// <summary>A Procedural Material with the group Snow Crystal Look; <paramref name="wire"/> gives its pins something to read.</summary>
    private static Guid CrystalMaterial(Builder root, string name, Guid texture, int crystals, Action<Builder, StandardModuleInstance> wire)
    {
        var graph = new Builder();
        var look = graph.Place(SnowCrystalGraphLibrary.Place(SnowCrystalGraphLibrary.LookId, null, ("Crystals", crystals)));
        wire(graph, look);
        graph.Wire(look.Node.Id, graph.Add(ProceduralPixelGraph.ResultKind, "Image Result"), "color", look.Out("Color"));
        var material = root.AddChild("ProceduralMaterial", name, graph.Graph, ("blend", "string", "alpha"), ("emission", "float", 1d), ("doubleSided", "bool", true),
            (CardGraph.DisplayParameter, "string", CardGraph.NodesDisplay));
        root.Wire(texture, material, "texture0", "value");
        return material;
    }
}
