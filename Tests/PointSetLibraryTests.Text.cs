using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Samples;
using LiberaFx.Tests;
using System.Text.Json;

// #116: a Text card in a Point Set library. As curves it is a source like a Procedural Spline: the particles stand where the
// effect's own text puts them, hard and soft. As points it carries the columns Letter, Line and so on (#447): the library names
// them, and each effect gives them its own places.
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

        // An effect that reads none of the attributes: all are in the library, and its slot asks for none.
        foreach (var points in new[] { "outline", "fill", "both" })
        {
            var plain = WithText(graph, points);
            var from = Library(plain, null, soft: false, out var saved, "Letters");
            Native(plain, from, saved, swap: false, everything: true);
            var stored = SpawnableGroupPackage.Compile(from).PointSetLibraries.Single();
            Require(TextPointSource.Columns.All(column => stored.Columns.Any(item => item == column)) && !stored.Reads.Any(column => column.Name == "Letter"),
                "The library lists the attributes of the text, and an effect asks only for what it reads.");
        }
        // Two effects that read Letter and the others, where each has a place of its own for them.
        var file = Array.Empty<byte>();
        foreach (var name in new[] { "CpuTextBurst", "CpuTextReveal" })
        {
            var effect = ParticleSamples.Create(name);
            var from = Library(effect, null, soft: false, out var saved, "Letters");
            Require(Native(effect, from, saved, swap: false, everything: true).Length > 0, name + " plays from the library.");
            var slot = SpawnableGroupPackage.Compile(from).PointSetLibraries.Single();
            Require(slot.Reads.Any(column => column is { Name: "Letter", Width: 1 }) && slot.Reads.Any(column => column.Name is "LetterPlace" or "LetterCenter"),
                "The slot asks for the attributes that the effect reads.");
            file = PointSetLibrary.WriteContainer(saved.Id, saved.Name, slot.Output, saved.Revision, slot.Payload);
            Require(PointSetLibrary.ReadContainer(file).Columns.Any(column => column is { Name: "LetterCenter", Width: 3 }), "The library file names the attributes.");
        }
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
