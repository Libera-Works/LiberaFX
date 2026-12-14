using System.Numerics;
using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;

// #182 Decompose Transform: the native CPU Render Graph gives the reference results (GpuDecompose, which the GPU
// canonical math cases check in every engine) for rotation with non-uniform scale, a reflection, gimbal lock, a tiny
// scale and a shear, including the quaternion output; the GPU Render Graph lowers the same nodes to opcode 66.
internal static class MatrixDecomposeParityTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphCreate(byte[] bytes, ulong size, out IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphDestroy(IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphEvaluate(IntPtr graph, byte[] particles, ulong count, IntPtr custom, ulong customStride, double[] output);

    // Rows 0..2 (row 3 is 0, 0, 0, 1); the same matrices as the GPU canonical math references (MathNoiseTests).
    private static (Vector4 Row0, Vector4 Row1, Vector4 Row2)[] Matrices()
    {
        (Vector4, Vector4, Vector4) Trs(Vector3 degrees, Vector3 scale, float x)
        {
            var r = LiberaGpu.Core.GpuDecompose.Rotation(degrees);
            return (new(r[0] * scale.X, r[1] * scale.Y, r[2] * scale.Z, x), new(r[3] * scale.X, r[4] * scale.Y, r[5] * scale.Z, 2),
                new(r[6] * scale.X, r[7] * scale.Y, r[8] * scale.Z, -3));
        }
        return
        [
            Trs(new(10, -20, 30), new(2, 0.5f, 1.5f), 1),
            Trs(new(0, 0, 90), new(-1, 2, 3), -4),
            Trs(new(15, 90, 40), new(1, 1, 1), 0.5f),
            Trs(new(-120, 35, -150), new(0.001f, 0.001f, 0.001f), 7),
            (new(1, 0.5f, 0, 0), new(0, 1, 0, 2), new(0, 0, 1, -3))
        ];
    }

    public static void Run()
    {
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<GraphCreate>("libera_render_graph_create");
            var destroy = Export<GraphDestroy>("libera_render_graph_destroy");
            var evaluate = Export<GraphEvaluate>("libera_render_graph_evaluate");
            var compared = 0;
            foreach (var (row0, row1, row2) in Matrices())
            {
                var reference = LiberaGpu.Core.GpuDecompose.Decompose(row0, row1, row2, new(0, 0, 0, 1));
                foreach (var output in new[] { "position", "rotation", "scale", "valid" })
                {
                    var renderer = Renderer("CpuParticleModelDraw", row0, row1, row2, output);
                    var compiled = RenderGraphCompilation.Compile(renderer);
                    var scale = compiled.Outputs.Single(item => item.Id == "scale").Offset;
                    var color = compiled.Outputs.Single(item => item.Id == "color").Offset;
                    Require(create(compiled.Binary, (ulong)compiled.Binary.Length, out var graph) == 0, "The Decompose Render Graph must load.");
                    try
                    {
                        var values = new double[compiled.Stride];
                        var particle = new byte[160];
                        BitConverter.TryWriteBytes(particle.AsSpan(104), 1.0); // life
                        Require(evaluate(graph, particle, 1, IntPtr.Zero, 0, values) == 0, "evaluate");
                        var selector = LiberaGpu.Core.GpuOperationRegistry.DecomposeOutputs.ToList().IndexOf(output);
                        var expected = reference.Output(selector);
                        var lanes = output == "valid" ? 1 : 3;
                        for (var lane = 0; lane < lanes; lane++)
                            Close(values[scale + lane], expected[lane], $"CPU {output}[{lane}] of {row0} {row1} {row2}");
                        for (var lane = 0; lane < 4; lane++)
                            Close(values[color + lane], reference.Quaternion[lane], $"CPU quaternion[{lane}] of {row0} {row1} {row2}");
                        compared++;
                    }
                    finally { destroy(graph); }
                    // The GPU Render Graph takes the same nodes and runs them as opcode 66: one per output used, plus Position,
                    // which keeps the node's id.
                    var gpu = GpuRenderGraph.Compile(Renderer("GpuParticleModelRenderer", row0, row1, row2, output), new GpuEditorState());
                    var bytes = Convert.FromBase64String(gpu.Base64);
                    var decomposes = Enumerable.Range(0, (bytes.Length - 64) / 64).Count(index => BitConverter.ToUInt32(bytes, 64 + index * 64) == 66u);
                    Require(decomposes == (output == "position" ? 2 : 3), $"The GPU Render Graph runs Decompose Transform as opcode 66 ({decomposes}).");
                }
            }
            Require(compared == 20, "Every reference matrix and output was compared.");
        }
        finally { NativeLibrary.Free(library); }
    }

    // A model renderer whose Render Graph writes one Decompose Transform output to Scale (Valid as (v, v, v)) and the
    // quaternion to Color.
    private static GraphNodeSnapshot Renderer(string rendererType, Vector4 row0, Vector4 row1, Vector4 row2, string output)
    {
        var definition = GraphNodeDefinition.All.Single(d => d.Namespace == "LiberaFx" && d.TypeName == rendererType);
        var graph = RenderGraphSchema.CreateDefault(definition.Kind);
        var result = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        static double[] Row(Vector4 row) => [row.X, row.Y, row.Z, row.W];
        var matrix = Node("MatrixCompose", "matrix", ("row0", "vector4", Row(row0)), ("row1", "vector4", Row(row1)),
            ("row2", "vector4", Row(row2)), ("row3", "vector4", new double[] { 0, 0, 0, 1 }));
        var decompose = Node("DecomposeTransform", "decompose");
        var toColor = Node("Vector4ToColor", "quaternion as color");
        var widen = Node("ScalarToVector3", "valid as vector");
        List<GraphConnectionSnapshot> edges =
        [
            .. graph.Connections.Where(edge => edge.TargetNodeId != result.Id || edge.TargetPortId is not ("scale" or "color")),
            new(matrix.Id, decompose.Id, "matrix", "value"),
            new(decompose.Id, toColor.Id, "a", "quaternion"),
            new(toColor.Id, result.Id, "color", null)
        ];
        if (output == "valid")
            edges.AddRange([new(decompose.Id, widen.Id, "a", "valid"), new(widen.Id, result.Id, "scale", null)]);
        else
            edges.Add(new(decompose.Id, result.Id, "scale", output));
        graph = graph with { Nodes = [.. graph.Nodes, matrix, decompose, toColor, .. output == "valid" ? new[] { widen } : []], Connections = edges };
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Decompose", 0, 0, definition.PortType, definition.PortCategory, ChildGraph: graph);
    }

    private static GraphNodeSnapshot Node(string kind, string name, params (string Id, string Type, object Value)[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
        return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Select(parameter => new NodeParameterSnapshot(
                parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray());
    }

    // #144: VM values are binary32; sines and arctangents may differ by a few ulps between implementations.
    private static void Close(double actual, double expected, string message) =>
        Require(Math.Abs(actual - expected) <= 2e-4 + 1e-4 * Math.Abs(expected), $"{message}: {actual} vs {expected}");

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
