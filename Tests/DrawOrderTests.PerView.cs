using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Views.Gpu;

namespace LiberaFx.Tests;

// #285 engine fixtures for per-camera evaluation (docs/design/camera-views.md "Per-view evaluation"), written by
// --draw-order-fixtures next to the draw order fixtures.
public static partial class DrawOrderTests
{
    /// <summary>
    /// #285 per-view.lfxp: one 1 m Direct Draw sprite (a CPU sprite) at the owner whose Render Graph colours it by the
    /// camera: red when the Render View's position X (effect space) is at least 0, green below. Engine tests look from two
    /// Game cameras on either side of effect X at once: each must see its own colour (one red, one green). Before #285
    /// both saw the colour of the one camera the graph ran for.
    /// </summary>
    public const string PerViewFixture = "per-view.lfxp";

    /// <summary>#285 per-view-gpu.lfxp: the same camera colour on the default GPU Particle's sprites.</summary>
    public const string PerViewGpuFixture = "per-view-gpu.lfxp";

    /// <summary>#285 per-view-gpu-ribbon.lfxp: the same camera colour on the GpuGlowTrails sample's GPU ribbons.</summary>
    public const string PerViewGpuRibbonFixture = "per-view-gpu-ribbon.lfxp";

    // A renderer whose colour is (step(view X, 0), 1 − that, 0, 1) and size 1 m.
    private static GraphNodeSnapshot CameraColorRenderer(GraphNodeSnapshot renderer)
    {
        var graph = renderer.ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var view = MakeFadeNode(RenderGraphSchema.ViewKind);
        var rows = MakeFadeNode("MatrixBreak");
        var lanes = MakeFadeNode("BreakVector4");
        var side = MakeFadeNode("Step", FadeValue("b", "float", 0.0));
        var other = MakeFadeNode("Subtract", FadeValue("a", "float", 1.0));
        var compose = MakeFadeNode("ComposeVector4", FadeValue("a", "float", 1.0));
        var color = MakeFadeNode("Vector4ToColor");
        var size = MakeFadeNode("FloatX2", FadeValue("value", "vector2", new[] { 1.0, 1.0 }));
        return renderer with
        {
            ChildGraph = graph with
            {
                Nodes = [.. graph.Nodes, view, rows, lanes, side, other, compose, color, size],
                Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id ||
                    (edge.TargetPortId != "color" && edge.TargetPortId != "size")),
                    new(view.Id, rows.Id, "matrix", "matrix"), new(rows.Id, lanes.Id, "a", "row0"),
                    new(lanes.Id, side.Id, "a", "w"), new(side.Id, compose.Id, "r", "value"), new(side.Id, other.Id, "b", "value"),
                    new(other.Id, compose.Id, "g"), new(compose.Id, color.Id, "a", "value"),
                    new(color.Id, output.Id, "color"), new(size.Id, output.Id, "size")]
            }
        };
    }

    private static void WritePerViewFixture(string directory, string file, GraphSnapshot graph, string path)
    {
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph with { AutoDestroyWhenIdle = false }));
        // The draw says it reads the camera (#285 viewDependent).
        var text = System.Text.Encoding.UTF8.GetString(path == "cpu" ? package.RootRenderConfiguration : package.RootGpuPrograms);
        Require(text.Contains("\"viewDependent\"", StringComparison.Ordinal), $"{file} marks its draw view-dependent.");
        File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(package));
    }

    private static void WritePerViewFixtures(string directory)
    {
        var owner = MakeFadeNode("OwnerMatrix");
        var draw = Node(DirectDrawSchema.Kind, CpuParticleSchema.CreateChild(DirectDrawSchema.Kind)) with { Name = "Camera colour" };
        draw = draw with
        {
            ChildGraph = draw.ChildGraph! with
            {
                Nodes = draw.ChildGraph.Nodes.Select(node => DrawOrder.IsRenderer(node.Kind) ? CameraColorRenderer(node) : node).ToArray()
            }
        };
        WritePerViewFixture(directory, PerViewFixture, new GraphSnapshot([owner, draw], [new(owner.Id, draw.Id, "drawMatrix", "value")]), "cpu");

        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 80, 80,
            definition.PortType, definition.PortCategory));
        var child = GpuRenderGraph.Synchronize(gpu.ChildGraph, GpuParticleEditorService.ReadState(gpu), gpu.Id);
        gpu = gpu with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => GpuRenderGraph.IsRenderer(node.Kind) ? CameraColorRenderer(node) : node).ToArray()
            }
        };
        WritePerViewFixture(directory, PerViewGpuFixture, new GraphSnapshot([gpu], []), "gpu");

        var replaced = 0;
        var ribbons = CameraColorRibbons(LiberaFx.Services.Samples.ParticleSamples.Create("GpuGlowTrails"), ref replaced);
        Require(replaced > 0, $"{PerViewGpuRibbonFixture} has a Ribbon renderer.");
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(ribbons with { AutoDestroyWhenIdle = false }));
        // The GPU ribbon says its Render Graph reads the view rows and it faces the camera (#285: 1 | 16).
        Require(System.Text.Encoding.UTF8.GetString(package.RootGpuPrograms).Contains("\"viewDependent\":17", StringComparison.Ordinal),
            $"{PerViewGpuRibbonFixture} marks its GPU ribbon view-dependent (view rows, camera facing).");
        File.WriteAllBytes(Path.Combine(directory, PerViewGpuRibbonFixture), SpawnableGroupPackageBinary.Serialize(package));
    }

    private static GraphSnapshot CameraColorRibbons(GraphSnapshot graph, ref int replaced)
    {
        var nodes = new List<GraphNodeSnapshot>();
        foreach (var node in graph.Nodes)
        {
            var current = node;
            if (RibbonRendererSchema.Is(node.Kind))
            {
                current = CameraColorRenderer(node.ChildGraph is null ? node with { ChildGraph = RibbonRendererCompiler.DefaultRenderGraph(node) } : node);
                replaced++;
            }
            else if (node.ChildGraph is { } child) current = node with { ChildGraph = CameraColorRibbons(child, ref replaced) };
            nodes.Add(current);
        }
        return graph with { Nodes = nodes };
    }
}
