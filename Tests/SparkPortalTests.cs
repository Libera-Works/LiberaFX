using LiberaFx.Converter.Cpu;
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
        var apart = OneShape(graph);
        Console.WriteLine($"Spark portal: {report.Systems.Count} CPU systems, peak {report.PeakCpuParticles} particles, {report.AdvanceAverageMs:0.000} ms a frame; the place behind stays still while the ring closes, and its edge lies on the points of the ring (at most {apart:0.000} radii apart).");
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
            Set("View", 0, .5f * part); Set("View", 2, .045f); Set("View", 3, -.08f); // the moon is close to the edge of the half ring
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

    // The bent shape is computed twice: for the points that the sparks follow, and in the material of the window, which makes it round again.
    // Played to three moments of the loop, the edge of the window's opacity must be bent as the points are.
    private static double OneShape(GraphSnapshot graph)
    {
        const double reach = 1.6; // half the side of the window, in radii
        var material = graph.Nodes.Single(node => node.Name == "The other place");
        var points = graph.Nodes.Single(node => node.Name == "Points of the ring" && node.ChildGraph is not null);
        var noise = ProceduralTexturePreview.Render(graph.Nodes.Single(node => node.Name == "Clouds, stars and ridges"), 0, default, 512, asInput: true);
        var square = ProceduralMeshPreview.Render(graph.Nodes.Single(node => node.Name == "Other place square"), 0, default);
        var round = Edge([0, 0, 0, 0], [0, 0, 0, 0]);
        using var host = new EditorNativeHostSession(SpawnableGroupPackage.Compile(graph), PreviewNativeLibrary.ResolveLibraryPath());
        var (worst, time) = (0d, 0d);
        foreach (var moment in new[] { 1.35, 3.2, 5 })
        {
            for (; time < moment - 1e-9; time += 1d / 60) host.Advance(time, time == 0 ? 0 : 1d / 60);
            var bent = Edge(Now("Bends, 1 and 2 lobes"), Now("Bends, 3 and 4 lobes"));
            var ring = host.CpuParticlePositions(Guid.Empty, 0, points.Id);
            Require(ring.Count == 64, $"64 points make the ring ({ring.Count}).");
            var radius = host.ReadRoot(graph.Nodes.Single(node => node.Name == "Other place: half side").Id).Lanes[0] / reach;
            var (least, most, off) = (double.MaxValue, 0d, 0d);
            foreach (var point in ring)
            {
                var (x, y) = (point[0], point[1] - 1.75);
                var (far, turn) = (Math.Sqrt(x * x + y * y) / radius, Math.Atan2(y, x));
                (least, most) = (Math.Min(least, far), Math.Max(most, far));
                off = Math.Max(off, Math.Abs(bent(turn) / round(turn) - far));
            }
            Require(most - least > .1, $"the ring is bent at {moment} s ({least:0.000} to {most:0.000} radii).");
            Require(off < .045, $"the edge of the window follows the points of the ring at {moment} s ({off:0.000} radii apart; the ring goes from {least:0.000} to {most:0.000}).");
            worst = Math.Max(worst, off);
        }
        return worst;

        // Four numbers of the Effect Graph now. The points and the picture get them from one card, which the host does not keep, so they are read from what goes into it.
        float[] Now(string name)
        {
            var card = graph.Nodes.Single(node => node.Name == name && graph.Connections.Any(wire => wire.TargetNodeId == node.Id && wire.TargetPortId == "r"));
            return [.. "rgba".Select(pin => (float)host.ReadRoot(graph.Connections.Single(wire => wire.TargetNodeId == card.Id && wire.TargetPortId == pin.ToString()).SourceNodeId).Lanes[0])];
        }

        // How far from the middle the window ends in a direction of the effect, in radii: half of its opacity.
        Func<double, double> Edge(float[] first, float[] second)
        {
            var recipe = ProceduralResourceSchema.ReadEffective(material);
            foreach (var (name, values) in new[] { ("Bends, 1 and 2 lobes", first), ("Bends, 3 and 4 lobes", second) })
                values.CopyTo(recipe.Operations.Single(step => step.Name == name).Values, 0);
            var picture = ProceduralTexturePreview.Render(ProceduralGraph.WithRecipe(material, recipe), 0, default, Size, [noise]);
            return turn =>
            {
                for (var far = 1.55; far > .4; far -= .002)
                    if (picture.Pixels[At(Math.Cos(turn) * far / reach, Math.Sin(turn) * far / reach) + 3] >= 128) return far;
                throw new InvalidOperationException("SparkPortal: the window has no edge.");
            };
        }

        // The pixel at a place of the square (-1 to 1), by its UVs.
        int At(double x, double y)
        {
            int Corner(double cx, double cy) => Enumerable.Range(0, square.Positions.Length / 3).First(each => Math.Abs(square.Positions[each * 3] - cx) + Math.Abs(square.Positions[each * 3 + 1] - cy) < .01);
            var (low, right, high) = (Corner(-1, -1), Corner(1, -1), Corner(-1, 1));
            double Uv(int lane) => square.Uvs[low * 2 + lane] + (square.Uvs[right * 2 + lane] - square.Uvs[low * 2 + lane]) * (x + 1) / 2 + (square.Uvs[high * 2 + lane] - square.Uvs[low * 2 + lane]) * (y + 1) / 2;
            return ((int)(Uv(1) * Size) * Size + (int)(Uv(0) * Size)) * 4;
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("SparkPortal: " + message);
    }
}
