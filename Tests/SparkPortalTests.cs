using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Samples;

/// <summary>#557 SparkPortal: every layer makes sparks over the whole loop without drops, and a small ring is a small hole before the same place.</summary>
internal static class SparkPortalTests
{
    private const int Size = 512;

    public static void Run()
    {
        var graph = ParticleSamples.Create(ParticleSamples.SparkPortalName);
        var report = EffectStatisticsMeasurement.Measure(graph, PreviewNativeLibrary.ResolveLibraryPath(), 16);
        var silent = report.Systems.Where(system => system.PeakParticles == 0).Select(system => system.Name).ToArray();
        Require(silent.Length == 0 && !report.HasDrops, $"every layer makes particles without drops in two loops (silent: {string.Join(", ", silent)}; {string.Join("; ", report.Lines())}).");
        SamePlace(graph);
        Console.WriteLine($"Spark portal: {report.Systems.Count} CPU systems, peak {report.PeakCpuParticles} particles, {report.AdvanceAverageMs:0.000} ms a frame; the place behind stays still while the ring closes.");
    }

    // The window's square is as large as the ring. Drawn for half a ring it must show the middle of what it shows for the whole ring, at the same size.
    private static void SamePlace(GraphSnapshot graph)
    {
        var noise = ProceduralTexturePreview.Render(graph.Nodes.Single(node => node.Name == "Clouds, stars and ridges"), 0, default, 512, asInput: true);
        var material = graph.Nodes.Single(node => node.Name == "The other place");
        var (whole, half) = (Window(1, Size), Window(.5f, Size / 2));
        var (differ, seen) = (0, 0);
        for (var y = 0; y < Size / 2; y++)
            for (var x = 0; x < Size / 2; x++)
            {
                // The square reaches 1.6 radii; from .8 of its radius on it has a torn edge.
                if (Math.Sqrt(Math.Pow(x + .5 - Size / 4, 2) + Math.Pow(y + .5 - Size / 4, 2)) > Size / 4 / 1.6 * .8) continue;
                seen++;
                var (a, b) = ((y * (Size / 2) + x) * 4, ((y + Size / 4) * Size + x + Size / 4) * 4);
                if (Enumerable.Range(0, 3).Any(color => Math.Abs(half.Pixels[a + color] - whole.Pixels[b + color]) > 3)) differ++;
            }
        Require(differ <= seen / 200, $"the place behind stays as it is while the ring gets smaller ({differ} of {seen} pixels differ).");

        ProceduralTexturePreviewFrame Window(float part, int size)
        {
            var recipe = ProceduralResourceSchema.ReadEffective(material);
            Set("View", 0, .5f * part); Set("View", 1, .6f * part); Set("View", 2, .045f); Set("View", 3, -.08f); // the moon is close to the edge of the half ring
            Set("Brightness, hole and size", 2, part);
            for (var color = 0; color < 3; color++) Set("Color of the fire", color, 0); // the light of the ring goes with the ring
            return ProceduralTexturePreview.Render(ProceduralGraph.WithRecipe(material, recipe), 0, default, size, [noise]);

            void Set(string name, int at, float value)
            {
                var values = recipe.Operations.Single(step => step.Name == name).Values;
                values[at] = value;
            }
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("SparkPortal: " + message);
    }
}
