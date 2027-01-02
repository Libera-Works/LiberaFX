using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

public static partial class ConstraintTests
{
    // #98: a Custom Topology that joins each particle of the rope with the next one until a value of its point is above a limit. The rope is
    // born at once and lives 100 s. The ages reach the rule on three ways: for a Constraint, for Topology Points and for a ribbon.
    private static void VerifyLinksByAge()
    {
        using var native = new Native();
        foreach (var (port, limit, early, late) in new[]
                 {
                     ("age", .25, true, false), ("age", 50d, true, true), ("normalizedAge", .0025, true, false), ("life", 99d, false, false), ("life", 101d, true, true)
                 })
        {
            var name = FormattableString.Invariant($"{port} up to {limit}");
            var rope = Aged(port, limit);
            var lines = WithLines(rope);
            var points = native.Points(lines, (uint)PointSetTable.Extract(lines).IndexOf("Snaps"), 30);
            var drawn = Drawn(rope);
            foreach (var (frame, joined) in new[] { (5, early), (30, late) })
            {
                var wanted = joined ? RopeParticles - 1 : 0;
                Require(points[frame].Length / 12 == wanted * 2, $"Topology Points, {name}, frame {frame}: {points[frame].Length / 24} links, not {wanted}.");
                Require(drawn[frame] == wanted * 4, $"Ribbon, {name}, frame {frame}: {drawn[frame]} vertices, not {wanted * 4}.");
            }
            var end = native.Run(rope, 60)[^1];
            var gap = Distance(end[1], end[2]); // the first particle does not move; without links the others fall
            Require(late ? gap < RopeSpacing * 1.5 : gap > RopeSpacing * 2, $"Constraint links, {name}: the rope is {gap:F2} m from its first particle.");
        }
    }

    /// <summary>The rope with the rule: Link To = Index + 1, far out of range when the value of the point is above the limit.</summary>
    internal static GraphSnapshot Aged(string port, double limit)
    {
        var point = Node(CustomTopologyCompilation.PointKind);
        var above = Node("Subtract", ("b", "float", limit));
        var floor = Node("Max", ("b", "float", 0d));
        var far = Node("Multiply", ("b", "float", 1e6));
        var next = Node("Add", ("b", "float", 1d));
        var link = Node("Add");
        var output = Node(RenderGraphSchema.OutputKind, (RenderGraphSchema.RendererTypeParameter, "string", GraphNodeDefinition.Find(TopologyLayer.CustomKind)!.TypeId.ToString("D")));
        var rule = new GraphSnapshot([point, above, floor, far, next, link, output],
        [
            new(point.Id, above.Id, "a", port), new(above.Id, floor.Id, "a"), new(floor.Id, far.Id, "a", "value"),
            new(point.Id, next.Id, "a", "index"), new(next.Id, link.Id, "a", "value"), new(far.Id, link.Id, "b", "value"),
            new(link.Id, output.Id, "linkTo", "value")
        ]);
        var rope = Rope(rule: TopologyLayer.CustomKind);
        var ribbon = Node(GraphNodeDefinition.All.Single(item => item.TypeId == Guid.Parse(RibbonRendererCompiler.CpuTypeId)).TypeName, (TopologyLayer.DrawParameter, "string", RopeTopology));
        rope = WithRule(rope);
        return rope with { Nodes = [.. rope.Nodes, ribbon with { ChildGraph = RibbonRendererCompiler.DefaultRenderGraph(ribbon) }] };

        GraphSnapshot WithRule(GraphSnapshot graph) => graph with { Nodes = [.. graph.Nodes.Select(node =>
            node.Kind == TopologyLayer.CustomKind ? node with { ChildGraph = rule } : node.ChildGraph is { } child ? node with { ChildGraph = WithRule(child) } : node)] };
    }

    // The vertices of the ribbon after each of 31 frames.
    private static uint[] Drawn(GraphSnapshot rope)
    {
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(rope));
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var library = NativeLibrary.Load(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            void Done(int status, string step) => Require(status == 0, $"Ribbon of a Custom Topology, {step}: {status}");
            Done(Export<PointSetSortTests.Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host), "create");
            var render = SpawnableGroupPackageBinary.DrawBlock(package.RootRenderConfiguration);
            Done(Export<PointSetSortTests.Describe>("libera_render_describe")(render, (ulong)render.Length, 0, 0, out var description, new byte[256], 256), "describe");
            var adapter = IntPtr.Zero;
            for (var draw = 0u; draw < 16 && adapter == IntPtr.Zero; draw++)
                if (Export<PointSetSortTests.AdapterCreate>("libera_ribbon_adapter_create")(description, draw, out var found) == 0) adapter = found;
            Export<PointSetSortTests.DescriptionDestroy>("libera_render_description_destroy")(description);
            Require(adapter != IntPtr.Zero, "The rope has a ribbon.");
            var camera = new PointSetSortTests.Camera { StructSize = (uint)Marshal.SizeOf<PointSetSortTests.Camera>(), Position = [0, 0, 20], Back = [0, 0, 1], Projection = [0, Math.PI / 2, 1, .1] };
            var drawn = new uint[31];
            for (var frame = 0; frame < drawn.Length; frame++)
            {
                Done(Export<PointSetSortTests.Advance>("libera_spawnable_host_advance")(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0), "advance");
                Done(Export<PointSetSortTests.AdapterUpdate>("libera_ribbon_adapter_update")(adapter, host, IntPtr.Zero, frame / 60.0, ref camera), "update");
                Done(Export<PointSetSortTests.AdapterGeometry>("libera_ribbon_adapter_geometry")(adapter, out _, out _, out var counts), "geometry");
                drawn[frame] = counts.Vertices;
            }
            Export<PointSetSortTests.AdapterDestroy>("libera_ribbon_adapter_destroy")(adapter);
            Done(Export<PointSetSortTests.Release>("libera_spawnable_host_release")(host), "release");
            return drawn;
        }
        finally { NativeLibrary.Free(library); }
    }
}
