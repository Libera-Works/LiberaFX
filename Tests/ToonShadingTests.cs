using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Tests;

/// <summary>#346: the group Toon Shading. The same node gives a sprite and a fluid flat tones of light and a clean cut.</summary>
internal static class ToonShadingTests
{
    private static readonly ILookup<Guid, GraphConnectionSnapshot> NoWires = Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId);
    private static readonly (string, object)[] BlackToWhite = [("Shadow color", new[] { 0d, 0, 0, 1 }), ("Light color", new[] { 1d, 1, 1, 1 }), ("Edge softness", 0d)];

    public static void Run()
    {
        Ball();
        Tones();
        OwnLight();
        Fluid();
        Console.WriteLine("Toon Shading passed: the lit side, the number of tones, the cut, a light of its own, and a fluid in a masked material.");
    }

    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException("Toon Shading: " + message); }

    private static NodeParameterSnapshot Value(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));
    private static GraphNodeSnapshot Node(string kind, GraphSnapshot? child = null, params NodeParameterSnapshot[] values)
    {
        var definition = GraphNodeDefinition.Find(new(kind))!;
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child, Parameters: values);
    }
    private static GraphConnectionSnapshot Wire(GraphNodeSnapshot from, string? output, GraphNodeSnapshot to, string? input) => new(from.Id, to.Id, input, output);

    /// <summary>A Procedural Material with Toon Shading; <paramref name="density"/> are the nodes before it, the last one gives the density.</summary>
    private static GraphNodeSnapshot Material(GraphNodeSnapshot[] density, string shown, string blend, params (string Setting, object Value)[] settings)
    {
        var toon = StandardModules.Place(StandardModules.ToonShadingId, null, settings);
        var result = Node(ProceduralPixelGraph.ResultKind);
        var wires = new List<GraphConnectionSnapshot> { Wire(toon.Node, toon.Out(shown), result, "color") };
        for (var index = 1; index < density.Length; ++index) wires.Add(Wire(density[index - 1], "value", density[index], "a"));
        if (density.Length > 0) wires.Add(Wire(density[^1], "value", toon.Node, toon.In("Density")));
        return Node("ProceduralMaterial", new([.. density, toon.Node, result], [.. wires]), Value("blend", "string", blend));
    }

    private static Func<float, float, float[]> Draw(GraphNodeSnapshot material, out int steps)
    {
        var recipe = ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(material));
        var program = PixelProgramCompiler.Compile("ProceduralMaterial", recipe, material, NoWires);
        steps = program.Steps.Length;
        var bytes = program.Encode("ProceduralMaterial", recipe);
        return (u, v) =>
        {
            using var evaluator = new ProceduralPixelEvaluator(bytes, new float[ProceduralPixelEvaluator.ParticleValues]);
            var rgba = new float[4];
            evaluator.Sample(u, v, 0, rgba);
            return rgba;
        };
    }

    // 1 in the middle, 0 at the edge of the picture.
    private static GraphNodeSnapshot[] RoundSmoke() => [Node("ImageRadial", null, Value("centerU", "float", .5), Value("centerV", "float", .5), Value("scale", "float", 2)), Node("ImageInvert")];

    private static void Ball()
    {
        foreach (var (angle, u, v) in new[] { (0d, .75f, .5f), (90, .5f, .25f), (180, .25f, .5f), (-90, .5f, .75f) })
        {
            var picture = Draw(Material(RoundSmoke(), "Color", "alpha", [("Light angle", angle), ("Relief", 6d), ("Cut out below", .1), .. BlackToWhite]), out var steps);
            if (angle == 0) Console.WriteLine($"  A round smoke with Toon Shading: {steps} steps a pixel");
            var (lit, shadow) = (picture(u, v), picture(1 - u, 1 - v));
            Require(lit[0] > .99f && shadow[0] < .01f, $"light from {angle} degrees falls on the side that faces it: {lit[0]} there and {shadow[0]} on the other side.");
            Require(lit[3] > .99f && shadow[3] > .99f && picture(.01f, .01f)[3] < .01f, "the smoke is solid, and nothing is drawn where it is thin.");
        }
    }

    // All tones between the shadow and the light, evenly, and nothing between them.
    private static void Tones()
    {
        foreach (var count in new[] { 2, 3, 5 })
        {
            var found = new SortedSet<float>();
            for (var light = 0; light <= 40; ++light)
                found.Add(MathF.Round(Draw(Material([], "Light steps", "alpha", [("Light", light / 40d), ("Steps", count), .. BlackToWhite]), out _)(.5f, .5f)[0], 2));
            Require(found.SequenceEqual(Enumerable.Range(0, count).Select(tone => MathF.Round(tone / (count - 1f), 2))), $"{count} steps are {count} tones: {string.Join(" ", found)}.");
        }
        var soft = new SortedSet<float>();
        for (var light = 0; light <= 200; ++light) soft.Add(Draw(Material([], "Light steps", "alpha", ("Light", light / 200d), ("Edge softness", .5)), out _)(.5f, .5f)[0]);
        Require(soft.Count > 20, "a soft edge has values between the tones.");
    }

    private static void OwnLight()
    {
        var (dark, bright) = (Draw(Material([], "Color", "alpha", [("Light", 0d), .. BlackToWhite]), out _)(.3f, .6f), Draw(Material([], "Color", "alpha", [("Light", 1d), .. BlackToWhite]), out _)(.3f, .6f));
        Require(dark is [0, 0, 0, 1] && bright is [1, 1, 1, 1], "without a Density the picture is full, and Light alone gives the tone.");
    }

    /// <summary>toon.lfxp: a masked sprite of one metre at (1, 2, 3) shows smoke in three tones under a light from the left. Tests/Engines/toon_fluid.py looks at it.</summary>
    internal static void WriteFixture(string directory)
    {
        var material = Material([Node("ImageTextureSample"), Node("ImageChannel", null, Value("channel", "int", 2))], "Color", "masked",
            ("Light angle", 180d), ("Light distance", .06), ("Relief", 1d), ("Edge softness", .01), ("Cut out below", .3),
            ("Shadow color", new[] { .2, .2, .2, 1 }), ("Light color", new[] { 1d, 1, 1, 1 }));
        var graph = FluidMaterialTests.Effect(material, new() { Width = 48, Height = 48, SourceRadius = .15f, SourceDensity = 6 }, ["FieldOutput"], out _, out _);
        File.WriteAllBytes(Path.Combine(directory, "toon.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
    }

    // Texture (FieldOutput), its blue, Toon Shading, Result: four cards for a fluid in toon style.
    private static void Fluid()
    {
        var material = Material([Node("ImageTextureSample"), Node("ImageChannel", null, Value("channel", "int", 2))], "Color", "masked",
            [("Light angle", 0d), ("Light distance", .1), ("Relief", 2d), .. BlackToWhite]);
        var graph = FluidMaterialTests.Effect(material, FluidMaterialTests.Settings, ["FieldOutput"], out var id, out _);
        // Thicker to the left, so the light from the right falls on its slope; nothing below the middle. The speed beside it must not matter.
        float[] Smoke(int slot, float across, float up) => [50, -50, up < .5f ? 0 : 2 * (1 - across), 9];
        var lit = FluidMaterialTests.Sample(graph, id, .5f, .25f, Smoke);
        Require(lit[0] > .99f && lit[3] > .99f, $"the slope towards the light is lit: {string.Join(" ", lit)}.");
        var shadow = FluidMaterialTests.Sample(graph, id, .5f, .25f, (slot, across, up) => Smoke(slot, 1 - across, up));
        Require(shadow[0] < .01f && shadow[3] > .99f, $"the slope away from the light is in shadow: {string.Join(" ", shadow)}.");
        Require(FluidMaterialTests.Sample(graph, id, .5f, .9f, Smoke)[3] < .01f, "the fluid is cut out where it is thin.");
    }
}
