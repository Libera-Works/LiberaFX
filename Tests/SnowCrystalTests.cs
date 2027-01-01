using System.Diagnostics;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Tests;

/// <summary>#542: the groups Snow Crystal and Snow Crystal Look, and Graph Groups in the graph of a picture.</summary>
internal static partial class SnowCrystalTests
{
    /// <summary>What the Result needs for the module Snow Crystal.</summary>
    private const int ResultSteps = 100000;

    private static NodeParameterSnapshot Value(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));
    private static GraphNodeSnapshot Node(string kind, GraphSnapshot? child = null, params NodeParameterSnapshot[] values)
    {
        var definition = GraphNodeDefinition.Find(new(kind))!;
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child, Parameters: values);
    }

    /// <summary>A Procedural Texture with Snow Crystal in it, as an author makes it.</summary>
    internal static GraphNodeSnapshot Texture(int crystals, int cells, int resolution, params (string Setting, object Value)[] settings)
    {
        var group = StandardModules.Place(StandardModules.SnowCrystalId, null, [("Crystals", crystals), ("Cells", (double)cells), .. settings]);
        var result = Node(ProceduralPixelGraph.ResultKind, null, Value("repeat", "bool", true), Value("repeatSteps", "int", ResultSteps), Value("repeatCells", "int", cells),
            Value("repeatMirror", "string", "sixFold"), Value("repeatPictures", "int", crystals));
        return Node("ProceduralTexture", new([group.Node, result], [new(group.Node.Id, result.Id, "color", group.Out("Color")), new(group.Node.Id, result.Id, "start", group.Out("Start")),
            new(group.Node.Id, result.Id, "next", group.Out("Next"))]), Value("resolution", "int", resolution));
    }

    /// <summary>--snow-crystals folder seed kind cells crystals: crystals as the texture has them, as numbers of 32 bits.</summary>
    public static void Draw(string folder, int seed, int kind, int cells, int crystals = 4)
    {
        Directory.CreateDirectory(folder);
        var texture = Texture(crystals, cells, 512, ("Seed", seed), ("Kind", kind));
        var watch = Stopwatch.StartNew();
        var recipe = ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(texture));
        var program = PixelProgramCompiler.Compile("ProceduralTexture", recipe, texture, Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId));
        var bytes = program.Encode("ProceduralTexture", recipe);
        Console.WriteLine($"{recipe.Operations.Length} nodes, {program.Steps.Length} steps a pixel, {bytes.Length / 1024} KB, {watch.Elapsed.TotalMilliseconds:0} ms");
        PictureRepeats.Forget();
        watch.Restart();
        PixelProgramCompiler.Compile("ProceduralTexture", recipe, texture, Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId)).Encode("ProceduralTexture", recipe);
        Console.WriteLine($"again, from the files: {watch.Elapsed.TotalMilliseconds:0} ms");
        var all = new float[512 * 512 * 4];
        Parallel.For(0, 512, new ParallelOptions { MaxDegreeOfParallelism = 8 }, () => (Evaluator: new ProceduralPixelEvaluator(bytes, new float[ProceduralPixelEvaluator.ParticleValues]), Pixel: new float[4]), (y, _, own) =>
        {
            for (var x = 0; x < 512; x++)
            {
                own.Evaluator.Sample((x + .5f) / 512, (y + .5f) / 512, 0, own.Pixel);
                own.Pixel.CopyTo(all, (y * 512 + x) * 4);
            }
            return own;
        }, _ => { });
        File.WriteAllBytes(Path.Combine(folder, $"crystals-{seed}-{kind}-{cells}-{crystals}.raw"), [.. System.Runtime.InteropServices.MemoryMarshal.AsBytes(all.AsSpan())]);
    }
}
