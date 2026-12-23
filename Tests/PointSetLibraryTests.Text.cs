using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Samples;
using LiberaFx.Tests;
using System.Text.Json;

// #116: a Text card in a Point Set library. As curves it is a source like a Procedural Spline: the particles stand where the
// effect's own text puts them, hard and soft. As points it carries the columns Letter, Line and so on, whose numbers belong to
// one effect, while a library is stored once for all: it is refused when it is saved, and not only at the build of an effect.
internal static partial class PointSetLibraryTests
{
    private static void TextCard()
    {
        var graph = AtKnots(PointSetGpuTests.Several(LiberaFx.Tests.MeshSurfaceFixture.Create()));
        var hard = Library(graph, null, soft: false, out var asset, "Letters");
        var set = PointSetTable.Extract(hard).Sets.Single();
        Require(set.Library is { Name: "Letters" } && set.Curve is { KnotCount: 16, Strips.Count: 3 }, "The library gives the three curves of the text.");
        var knots = set.Curve!.Knots.Chunk(ProceduralCurve.KnotFloats).ToArray();
        var particles = Native(graph, hard, asset, swap: false).Chunk(3).ToArray();
        Require(knots.All(knot => particles.Any(at => Enumerable.Range(0, 3).All(lane => Math.Abs(at[lane] - knot[lane]) < 1e-4))) &&
            particles.All(at => knots.Any(knot => Enumerable.Range(0, 3).All(lane => Math.Abs(at[lane] - knot[lane]) < 1e-4))), "The particles stand on the knots of the letters.");

        foreach (var points in new[] { "outline", "fill", "both" })
            Throws(() => Library(WithText(graph, points), null, soft: false, out _), "Letter, Line");
        // One that is there already, or is changed later, still ends in the same words at the build.
        var changed = asset with { Graph = WithText(asset.Graph, "outline") };
        Throws(() => SpawnableGroupPackage.Compile(PointSetLibrary.Resolve(hard, _ => changed)), "Letter, Line");
    }

    private static GraphSnapshot WithText(GraphSnapshot graph, string points) => Change(graph, TextPointSource.TextKind, "points", points);

    // One particle at each knot: the sample's own Surface has nothing to pick on a curve.
    private static GraphSnapshot AtKnots(GraphSnapshot graph) => Change(graph, "PointSetSample", "domain", "vertex");

    private static GraphSnapshot Change(GraphSnapshot graph, string kind, string parameter, string value) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => (node.ChildGraph is { } child ? node with { ChildGraph = Change(child, kind, parameter, value) } : node) is var item && item.Kind.Value == kind
            ? item with { Parameters = [.. (item.Parameters ?? []).Where(old => old.Id != parameter), new NodeParameterSnapshot(parameter, "string", JsonSerializer.SerializeToElement(value))] }
            : item)]
    };
}
