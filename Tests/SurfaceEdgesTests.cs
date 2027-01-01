using LiberaFx.Services.Assets;
using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using static TestGraphs;

namespace LiberaFx.Tests;

// #479 the topology rule Surface Edges, from the card to the native runtime: the points of a Point Set and CPU particles are
// joined along the edges of a ball of evenly spread points; Topology Points read the lines, and what has no surface is refused.
internal static class SurfaceEdgesTests
{
    private const string Ball = "Ball", Dust = "Dust", Net = "Net", DustNet = "Dust Net", NetPoints = "Net Points", Along = "Along";
    // 4 pieces an edge of the twenty triangles: 10 × 4² + 2 points, and three edges a point less six.
    private const int Points = 162, Edges = Points * 3 - 6;

    public static void Run()
    {
        var graph = Graph();
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        using (var render = JsonDocument.Parse(package.RootRenderConfiguration))
        {
            var rules = render.RootElement.GetProperty("cpuParticles").EnumerateArray().Where(draw => draw.TryGetProperty("ribbon", out _))
                .Select(draw => draw.GetProperty("ribbon").GetProperty("topology")).ToArray();
            var ball = PointSetTable.Extract(graph).IndexOf(Ball);
            Require(rules.Count(rule => rule.GetProperty("rule").GetString() == "surfaceEdges" && rule.GetProperty("surface").GetInt32() == ball) == 2 &&
                rules.Count(rule => !rule.TryGetProperty("surface", out _)) == 1, "Only Surface Edges names a surface, by its place in the table.");
        }
        // Four vertices a line. The line set of the particles' net has two points for each of its lines, which Chain joins into one.
        var drawn = Draw(package);
        Require(drawn.Order().SequenceEqual(new[] { Edges * 4, Edges * 4, Edges * 2 * 2 }.Order()),
            $"Each edge of the ball is one line, and Topology Points have them all: {string.Join(", ", drawn)}.");

        // Merge Distance: the 24 points of a box are 8 corners. Twelve edges and a diagonal of each side, in the Point Set's own net and
        // in that of 8 particles; without it each corner has three points, and only one of them has lines.
        const int lines = 12 + 6;
        drawn = Draw(SpawnableGroupPackage.Compile(Graph(box: true)));
        Require(drawn.Order().SequenceEqual(new[] { lines * 4, lines * 4, lines * 2 * 2 }.Order()), $"8 particles are the corners of a merged box: {string.Join(", ", drawn)}.");
        var apart = Draw(SpawnableGroupPackage.Compile(Graph(box: true, merge: 0)));
        Require(!apart.Order().SequenceEqual(drawn.Order()), "Without Merge Distance 8 particles do not reach every corner.");
        Merge();

        Expect(() => Compile(Graph(surface: "")), "needs a Surface");
        Expect(() => Compile(Graph(surface: "Nothing")), "'Nothing' is not in the Attribute Graph");
        Expect(() => Compile(Graph(surface: "Loose")), "has no surface");
        Require(TopologyLayer.PointSetSources(graph, [Ball, "Loose"]).SequenceEqual([Ball]), "The overview counts the surface among what the World Topology reads.");
        Console.WriteLine("Surface Edges: a Point Set and CPU particles are joined along the edges of a ball.");
    }

    // The setting on the card: 0 writes nothing, and what cannot merge says what to do instead.
    private static void Merge()
    {
        var plain = Graph(box: true, merge: 0);
        var without = plain with { Nodes = [.. plain.Nodes.Select(node => node.Kind.Value != GraphLayers.AttributeLayerKind ? node : node with
        {
            ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph!.Nodes.Select(item => item with { Parameters = [.. (item.Parameters ?? []).Where(value => value.Id != MergeId)] })] }
        })] };
        Require(Bytes(plain).AsSpan().SequenceEqual(Bytes(without)), "A Merge Distance of 0 writes the bytes of a graph without it.");
        var merged = Merged(plain, item => item.Parameters!.Any(value => value.Id == MergeId));
        Require(Bytes(merged).Length == Bytes(plain).Length + 4, "Merge Distance is one more number in the package.");
        Expect(() => PointSetTable.Extract(Graph(box: true, merge: -1)), "0 or more");
        Expect(() => PointSetTable.Extract(Merged(BundledSamples.Open("CpuCurveSweep"))), "a spline has only its knots. Set it to 0");
        Expect(() => Compile(Merged(GpuPointSetSources())), "Merge Distance runs on the CPU and is not available here. Set it to 0");
    }

    private const string MergeId = "mergeDistance";
    private static byte[] Bytes(GraphSnapshot graph) => SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));

    private static GraphSnapshot Merged(GraphSnapshot graph, Func<GraphNodeSnapshot, bool>? which = null) => graph with { Nodes = [.. graph.Nodes.Select(node => node.Kind.Value != GraphLayers.AttributeLayerKind ? node : node with
    {
        ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph!.Nodes.Select(item => item.Kind.Value != PointSetTable.OutputKind || which?.Invoke(item) == false ? item : item with
        {
            Parameters = [.. (item.Parameters ?? []).Where(value => value.Id != MergeId), new(MergeId, "float", JsonSerializer.SerializeToElement(.01))]
        })] }
    })] };

    internal static GraphSnapshot Graph(string surface = Ball, bool box = false, double merge = .01)
    {
        var root = new GraphBuilder();
        var system = root.System(false, box ? 8 : Points, 0, 100, [1, 1, 1, 1], name: Dust).Node;
        root.SetParameter(system, TopologyLayer.ProducerParameter, "string", Dust);
        var attributes = new GraphBuilder();
        var model = attributes.AddProcedural("ProceduralModel", "Even ball", new ProceduralRecipe
        {
            Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "EvenSphere"), Size = [2, 2, 2], SegmentsU = 4, SegmentsV = 1
        });
        if (box) model = attributes.AddProcedural("ProceduralModel", "Box", new ProceduralRecipe { Shape = Array.IndexOf(ProceduralResourceSchema.ShapeNames, "Box"), Size = [2, 2, 2], SegmentsU = 1, SegmentsV = 1 });
        attributes.Wire(model, attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", Ball), (MergeId, "float", box ? merge : 0d)), "model", "value");
        var lines = attributes.Add(PointSetTable.TopologyKind, "Net as points", ("topology", "string", DustNet));
        attributes.Wire(lines, attributes.Add(PointSetTable.OutputKind, "Point Set (lines)", ("name", "string", NetPoints)), "model", "points");
        var loose = attributes.Add(PointSetTable.ParticlesKind, "Dust as points", ("system", "string", Dust));
        attributes.Wire(loose, attributes.Add(PointSetTable.OutputKind, "Point Set (loose)", ("name", "string", "Loose")), "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        var topology = new GraphBuilder();
        foreach (var (name, source, rule, on) in new[] { (Net, Ball, TopologyLayer.SurfaceEdgesKind, ""), (DustNet, Dust, TopologyLayer.SurfaceEdgesKind, surface),
                     (Along, NetPoints, TopologyLayer.ChainKind, "") })
        {
            root.DirectRibbon(name, (TopologyLayer.DrawParameter, "string", name), ("width", "float", .02d));
            var from = topology.Add("TopologySource", source, (TopologyLayer.SourceParameter, "string", source));
            var join = on.Length == 0 ? topology.Add(rule.Value, name + " rule") : topology.Add(rule.Value, name + " rule", (TopologyLayer.SurfaceParameter, "string", on));
            topology.Wire(from, join, TopologyLayer.DrawPort);
            topology.Wire(join, topology.Add("TopologyOutput", name, (TopologyLayer.OutputParameter, "string", name)), TopologyLayer.DrawPort);
        }
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() };
    }

    private static void Compile(GraphSnapshot graph) => SpawnableGroupPackage.Compile(graph);

    // The vertices of each ribbon after three steps.
    private static int[] Draw(SpawnableGroupPackage package)
    {
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        Check(Export<PointSetSortTests.Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 8, 64 * 1024 * 1024, 1024, 10000, out var host), "create");
        var render = SpawnableGroupPackageBinary.DrawBlock(package.RootRenderConfiguration);
        var message = new byte[256];
        Check(Export<PointSetSortTests.Describe>("libera_render_describe")(render, (ulong)render.Length, 0, 0, out var description, message, (uint)message.Length),
            "describe: " + System.Text.Encoding.UTF8.GetString(message).TrimEnd('\0'));
        var adapters = new List<IntPtr>();
        for (var draw = 0u; draw < 16; draw++)
            if (Export<PointSetSortTests.AdapterCreate>("libera_ribbon_adapter_create")(description, draw, out var adapter) == 0) adapters.Add(adapter);
        Export<PointSetSortTests.DescriptionDestroy>("libera_render_description_destroy")(description);
        var camera = new PointSetSortTests.Camera { StructSize = (uint)Marshal.SizeOf<PointSetSortTests.Camera>(), Position = [0, 10, 0], Back = [0, 1, 0], Projection = [0, Math.PI / 2, 1, .1] };
        var advance = Export<PointSetSortTests.Advance>("libera_spawnable_host_advance");
        Check(advance(host, 0, 0), "start");
        var vertices = new int[adapters.Count];
        for (var frame = 1; frame <= 3; frame++)
        {
            Check(advance(host, frame / 60.0, 1 / 60.0), "advance");
            for (var index = 0; index < adapters.Count; index++)
            {
                Check(Export<PointSetSortTests.AdapterUpdate>("libera_ribbon_adapter_update")(adapters[index], host, IntPtr.Zero, frame / 60.0, ref camera), "update");
                Check(Export<PointSetSortTests.AdapterGeometry>("libera_ribbon_adapter_geometry")(adapters[index], out _, out _, out var counts), "geometry");
                vertices[index] = (int)counts.Vertices;
            }
        }
        foreach (var adapter in adapters) Export<PointSetSortTests.AdapterDestroy>("libera_ribbon_adapter_destroy")(adapter);
        Check(Export<PointSetSortTests.Release>("libera_spawnable_host_release")(host), "release");
        return vertices;
    }

    private static void Expect(Action action, string text)
    {
        try { action(); }
        catch (InvalidDataException error) when (error.Message.Contains(text, StringComparison.Ordinal)) { return; }
        catch (InvalidDataException error) { throw new InvalidOperationException($"Expected '{text}', got: {error.Message}"); }
        throw new InvalidOperationException($"Expected an error with '{text}'.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void Check(int result, string what)
    {
        if (result != 0) throw new InvalidOperationException($"{what} returned {result}.");
    }
}
