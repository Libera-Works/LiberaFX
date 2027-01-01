using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

/// <summary>#163 The weather by itself: it is there from the first frame, starts without a stop of the game, and a pixel of a cloud costs little.</summary>
internal static class WeatherSampleTests
{
    // Positions in a snapshot: the id takes numbers 0 and 1, then the place.
    private const int Y = 3;

    public static void Run()
    {
        // A material runs for each pixel of a card. The first clouds had 43 and 299 steps, most of the 299 computed again. The mist had 12 while steps were joined (#395).
        Steps(ParticleSamples.WeatherRainName, 14);
        // The near flakes are lit crystals (#542), on a few small sprites.
        Steps(ParticleSamples.WeatherSnowName, 12, "Near flake material", 150);
        Steps(ParticleSamples.WeatherCloudsName, 8);
        Steps(ParticleSamples.WeatherCloudsOpenName, 32);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            Falls(library, ParticleSamples.WeatherRainName, "Rain");
            Falls(library, ParticleSamples.WeatherSnowName, "Snow");
            var lying = WaterMagicTests.Play(library, ParticleSamples.Create(ParticleSamples.WeatherSnowName), "Lying flakes", .1, 7).Balls;
            Require(lying.Length > 1000 && lying.All(flake => flake[Y] is > 0 and < .05f), $"The ground is white at once: {lying.Length} flakes lie on it, from {lying.Min(flake => flake[Y])} to {lying.Max(flake => flake[Y])} m.");
            foreach (var name in new[] { ParticleSamples.WeatherCloudsName, ParticleSamples.WeatherCloudsOpenName })
                Require(WaterMagicTests.Play(library, ParticleSamples.Create(name), "Cloud", 12, 7).Balls.Length == 1, $"{name}: a cloud is one particle and stays.");
        }
        finally { NativeLibrary.Free(library); }
    }

    private static void Steps(string name, int most, string? apart = null, int mostApart = 0)
    {
        var graph = ProceduralLowering.Lower(ParticleSamples.Create(name));
        var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        var materials = graph.Nodes.Where(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial").ToArray();
        Require(materials.Length > 0, $"{name} has materials.");
        foreach (var node in materials)
        {
            var program = PixelProgramCompiler.Compile("ProceduralMaterial", ProceduralResourceSchema.ReadEffective(node), node, incoming);
            var (limit, again) = node.Name == apart ? (mostApart, .05) : (most, 0);
            Require(program.Steps.Length <= limit && program.Cost.PartAgain <= again, $"{name}, {node.Name}: {program.Steps.Length} steps, at most {limit}, and {program.Cost.PartAgain:P0} again, at most {again:P0}.");
        }
    }

    // All of the warmup runs in one frame (#419): 1,200 steps of the snow took 1.4 seconds.
    private static void Falls(nint library, string name, string system)
    {
        var graph = ParticleSamples.Create(name);
        var steps = WarmupSettings.Steps(graph.WarmupTime, graph.WarmupFps, 0);
        Require(steps is > 0 and <= 150, $"{name}: {steps} steps run before the first frame.");
        var drops = WaterMagicTests.Play(library, graph, system, .1, 7).Balls;
        Require(drops.Length > 20 && drops.Min(drop => drop[Y]) < 1 && drops.Max(drop => drop[Y]) > 5, $"{name}: {drops.Length} fall at every height from the start.");
    }

    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
