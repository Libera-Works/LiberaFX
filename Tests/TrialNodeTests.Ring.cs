using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace LiberaFx.Tests;

/// <summary>4: one node for particles and for Render Graphs, on the CPU and on the GPU. A picture comes later, when it takes a content.</summary>
internal static partial class TrialNodeTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphCreate(byte[] bytes, ulong size, out IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphDestroy(IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphView(IntPtr graph, double[] cameraToWorld, double[] projection);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphEvaluate(IntPtr graph, byte[] particles, ulong count, IntPtr custom, ulong customStride, double[] output);

    private static readonly (string File, string Graph)[] RenderGraphs = [.. NodeContentTests.Places.Where(place => place.File.Contains("RenderGraph", StringComparison.Ordinal))];

    private static void EachGraphOfRing(Action<string, GraphSnapshot> look)
    {
        _ = Node("Ring");
        foreach (var place in NodeContentTests.Places) look($"Ring in {place}", NodeContentTests.Host(place, ["src = vector3(NUMBER, 5, 1)", "final = TrialNodes.Ring(place: src, middle: (1, 2, 3), radius: 2)"]));
    }

    private static void Ring(IntPtr library)
    {
        Right(Node("Ring"));
        var graph = Particle(["src = vector3(NUMBER, 5, 1)", "final = TrialNodes.Ring(place: src, middle: (1, 2, 3), radius: 2)"]);
        foreach (var at in Play(library, graph).SelectMany(steps => steps))
            Require(Near(at.Y, 2) && at.Z < 3 && Near(Math.Sqrt((at.X - 1.0) * (at.X - 1) + (at.Z - 3.0) * (at.Z - 3)), 2), $"{at} is not on the ring.");
        SameOnTheGpu(library, "Ring", graph);

        double[][] places = [[4, 5, 3], [1, 5, 0], [-2, 0, 7], [1, 9, 3]];
        foreach (var place in places)
        {
            var (x, z) = (place[0] - 1, place[2] - 3);
            var size = Math.Max(Math.Sqrt(x * x + z * z), 1e-6);
            double[] wanted = [1 + x * 2 / size, 2, 3 + z * 2 / size];
            InARenderGraph(library, $"Ring of ({string.Join(", ", place)})", [$"final = TrialNodes.Ring(place: ({string.Join(", ", place)}), middle: (1, 2, 3), radius: 2)"], wanted);
            OnTheGpu(Node("Ring"), null, wanted, ("place", "vector3", place), ("middle", "vector3", new[] { 1.0, 2, 3 }), ("radius", "float", 2.0));
        }
        EachGraphOfRing((name, each) => Require(NodeContentTests.Package(each).Length > 0, $"{name}: no package."));
    }

    /// <summary>The Render Graph of a sprite on the CPU gives <c>final</c> as its Position.</summary>
    private static void InARenderGraph(IntPtr library, string what, IReadOnlyList<string> lines, double[] wanted)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var graph = NodeContent.Expand(NodeContentTests.Host(RenderGraphs.Single(place => place.File.Contains("Cpu", StringComparison.Ordinal)), lines));
        var compiled = RenderGraphCompilation.Compile(NodeContentTests.Everything(graph).SelectMany(item => item.Nodes).Single(node => GraphNodeDefinition.Find(node.Kind) is { IsParticleRenderer: true }));
        Require(Export<GraphCreate>("libera_render_graph_create")(compiled.Binary, (ulong)compiled.Binary.Length, out var made) == 0, what + ": the Render Graph loads.");
        try
        {
            Require(Export<GraphView>("libera_render_graph_set_view")(made, [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -10, 0, 0, 0, 1], [0, Math.PI / 2, 1, 0.1]) == 0, what + ": the camera.");
            var (output, particle) = (new double[compiled.Stride], new byte[160]);
            BitConverter.TryWriteBytes(particle.AsSpan(104), 1.0); // life
            Require(Export<GraphEvaluate>("libera_render_graph_evaluate")(made, particle, 1, IntPtr.Zero, 0, output) == 0, what + ": the Render Graph runs.");
            var at = compiled.Outputs.Single(item => item.Id == "position").Offset;
            for (var lane = 0; lane < 3; lane++) Require(Near(output[at + lane], wanted[lane]), $"{what}, lane {lane}: the CPU's Render Graph gives {output[at + lane]}, not {wanted[lane]}.");
        }
        finally { Export<GraphDestroy>("libera_render_graph_destroy")(made); }
    }

    /// <summary>One output of the node, with these numbers on its card, in a Graph Group of a kernel, by the GPU interpreter's own operations.</summary>
    private static void OnTheGpu(GraphNodeDefinition node, string? port, double[] wanted, params (string Id, string Type, object Value)[] values)
    {
        for (var lane = 0; lane < 3; lane++)
        {
            var card = new GraphNodeSnapshot(Guid.NewGuid(), node.Kind, node.Name, 0, 0, node.PortType, node.PortCategory,
                Parameters: [.. values.Select(item => new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value)))]);
            var (split, output) = (ValueLogicTests.Node("BreakVector3"), ValueLogicTests.Node("GroupOutputFloat"));
            var group = ValueLogicTests.Node("GraphGroup") with { ChildGraph = new([card, split, output], [new(card.Id, split.Id, "a", port), new(split.Id, output.Id, null, "xyz"[lane].ToString())]) };
            var particle = NodeContent.Expand(new GraphSnapshot([GpuKernelGroupTests.Particle((group, output, output), false)], [])).Nodes.Single();
            var got = GpuKernelGroupTests.Evaluate(GpuCompiler.Lower(GpuKernelGroupTests.Expanded(particle).Program).Kernels.Single(kernel => kernel.Id == "update"), [], []);
            Require(Near(got, wanted[lane]), $"{node.Name} {port}, lane {lane}: the GPU gives {got}, not {wanted[lane]}.");
        }
    }
}
