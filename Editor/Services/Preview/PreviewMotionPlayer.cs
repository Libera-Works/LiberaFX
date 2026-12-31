using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Native;

namespace LiberaFx.Services.Preview;

/// <summary>
/// #187: runs a Motion graph on the Render Graph evaluator of Core, once for each copy. The graph has no memory, so any time can be
/// asked in any order. Compiled graphs are kept by reference: a document's graph is a new object after each edit.
/// </summary>
internal static class PreviewMotionPlayer
{
    private const int MaxPrograms = 8;
    private const int ParticleDoubles = 24; // LiberaRenderParticle; the graph reads none of it
    private const double SeedEnd = 1 << 24; // whole numbers that a 32-bit float still holds

    private sealed record Program(IntPtr Handle, int Stride, int[] Columns)
    {
        public double[]?[] Last { get; } = new double[]?[PreviewMotion.MaxInstances];
    }

    private static readonly object Gate = new();
    private static readonly Dictionary<GraphSnapshot, Program> Programs = new(ReferenceEqualityComparer.Instance);

    /// <summary>Compiles a graph; the exception says what is wrong with it (NodeAvailability.TryGetNode finds the node).</summary>
    public static void Require(GraphSnapshot graph) { lock (Gate) Get(graph); }

    /// <summary>The owner matrices of all copies (row-major). A copy whose numbers are not finite stays where it was.</summary>
    public static double[][] Run(GraphSnapshot graph, int copies, double seconds, long loop)
    {
        lock (Gate)
        {
            var program = Get(graph);
            var slots = PreviewMotionCompilation.Slots.Count;
            var custom = new double[copies * slots];
            for (var copy = 0; copy < copies; copy++)
            {
                custom[copy * slots] = copy;
                custom[copy * slots + 1] = copies;
                custom[copy * slots + 2] = loop;
                custom[copy * slots + 3] = (Math.Max(0, loop) * (double)PreviewMotion.MaxInstances + copy) % SeedEnd;
            }
            var values = new double[copies * program.Stride];
            Check(CoreLibrary.Function<SetClock>("libera_render_graph_set_clock")(program.Handle, [double.IsFinite(seconds) ? seconds : 0, 0, 0, 0, 0, 0]));
            Check(CoreLibrary.Function<Evaluate>("libera_render_graph_evaluate")(program.Handle, new double[copies * ParticleDoubles], (ulong)copies,
                custom, (ulong)slots, values));
            var result = new double[copies][];
            for (var copy = 0; copy < copies; copy++)
            {
                var matrix = new double[16];
                matrix[15] = 1;
                var finite = true;
                for (var column = 0; column < 4; column++)
                    for (var row = 0; row < 3; row++)
                    {
                        var value = values[copy * program.Stride + program.Columns[column] + row];
                        finite &= double.IsFinite(value);
                        matrix[row * 4 + column] = Math.Clamp(value, -PreviewMotion.PositionLimit, PreviewMotion.PositionLimit);
                    }
                if (finite) program.Last[copy] = matrix;
                result[copy] = (double[])(program.Last[copy] ?? [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]).Clone();
            }
            return result;
        }
    }

    private static Program Get(GraphSnapshot graph)
    {
        if (Programs.TryGetValue(graph, out var existing)) return existing;
        var compiled = PreviewMotionCompilation.Compile(graph);
        Check(CoreLibrary.Function<Create>("libera_render_graph_create")(compiled.Binary, (ulong)compiled.Binary.Length, out var handle));
        if (Programs.Count >= MaxPrograms)
        {
            foreach (var old in Programs.Values) CoreLibrary.Function<Destroy>("libera_render_graph_destroy")(old.Handle);
            Programs.Clear();
        }
        var columns = RenderGraphCompilation.MatrixColumns.Select(name => compiled.Outputs.Single(output => output.Id == "matrix_" + name).Offset).ToArray();
        return Programs[graph] = new(handle, compiled.Stride, columns);
    }

    private static void Check(int result)
    {
        if (result != 0) throw new InvalidOperationException($"The Motion graph cannot run (Core result {result}).");
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] bytes, ulong size, out IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Destroy(IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetClock(IntPtr graph, double[] clock);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Evaluate(IntPtr graph, double[] particles, ulong count, double[] custom, ulong customStride, [Out] double[] values);
}
