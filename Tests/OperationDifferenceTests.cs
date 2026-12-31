using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

/// <summary>
/// #291 stage 3 (docs/design/shared-contracts.md section 5): every node that is one operation of the GPU gives the same number on the CPU.
/// CPU: an effect that plays, so with the rules for a wrong value (LbValueRules.cpp). GPU: the shader's own text, compiled into liberafx_native.
/// A real graphics card may divide and round subnormal numbers in its own way; the engines' GPU questions look at that.
/// </summary>
internal static class OperationDifferenceTests
{
    // 0, whole and half numbers, the ends of what a float holds, and angles.
    private static readonly float[] Special =
    [
        0f, -0f, 1f, -1f, 0.5f, -0.5f, 2f, -2f, 3f, 0.25f, 1.5f, 2.5f, -1.5f, -2.5f, 0.99999994f, 1.0000001f, MathF.PI, -MathF.PI, MathF.PI / 2, 10f, -10f, 100.25f, 0.001f, -0.001f,
        1e5f, 1000000.5f, 8388609f, -8388609f, 1e10f, -1e10f, 1e20f, 1e30f, float.MaxValue, float.MinValue, 1e-20f, 1.17549435e-38f, 1e-40f, -1e-40f, 1e-45f
    ];

    [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
    private static extern int libera_gpu_pure_operation(uint[] instruction, uint[] operands, uint[]? constants, uint constantWords, [Out] uint[] result);

    internal sealed record Difference(string Node, float[][] Inputs, int Lane, float Cpu, float Gpu)
    {
        public double Units => float.IsFinite(Cpu) && float.IsFinite(Gpu) ? Math.Abs((double)Order(Cpu) - Order(Gpu)) : double.PositiveInfinity;
        private static long Order(float value) { var bits = BitConverter.SingleToInt32Bits(value); return bits < 0 ? int.MinValue - (long)bits : bits; }
        public override string ToString() => $"{Node}({string.Join("; ", Inputs.Select(input => string.Join(", ", input.Select(lane => lane.ToString("R")))))})" +
            (Inputs[0].Length > 1 ? $"[{Lane}]" : "") + $": CPU {Cpu:R}, GPU {Gpu:R}";
    }

    /// <summary>With a path, every difference is written there.</summary>
    public static void Run(string? list)
    {
        var all = new List<Difference>();
        var (nodes, same, vectors) = (0, 0, 0);
        foreach (var (kind, op, ports) in GpuOperationRegistry.RenderNodes())
        {
            var definition = GraphNodeDefinition.All.Single(item => item.QualifiedName == "LiberaFx." + kind);
            var found = Compared(definition, op, ports, out var count);
            (nodes, vectors, same) = (nodes + 1, vectors + count, found.Count == 0 ? same + 1 : same);
            all.AddRange(found);
            if (found.Count != 0) Console.WriteLine($"{kind}: {found.Count} of {count} vectors differ; the largest: {found.MaxBy(item => item.Units)}");
        }
        if (list is not null) File.WriteAllLines(list, all.Select(item => $"{item.Units:0}|{item}"));
        var unknown = all.Where(item => !Known(item)).ToArray();
        if (unknown.Length != 0) throw new InvalidOperationException($"{unknown.Length} differences that docs/design/shared-contracts.md section 5 does not name: " + string.Join(" | ", unknown.Take(5).Cast<object>()));
        if (nodes < 60 || same < 48) throw new InvalidOperationException($"{same} of {nodes} nodes are the same, less than before.");
        Console.WriteLine($"PASS operation differences: {nodes} nodes that are one operation of the GPU, {vectors} vectors; {same} nodes have the same bits, the others only the named differences.");
    }

    // The table of section 5. A new row there needs a decision first.
    private static bool Known(Difference item)
    {
        var (cpu, gpu, x) = (item.Cpu, item.Gpu, item.Inputs[0][item.Inputs[0].Length > 1 ? item.Lane : 0]);
        var kind = item.Node.Split("Vector")[0];
        double apart = Math.Abs((double)cpu - gpu), size = Math.Abs((double)cpu);
        return kind switch
        {
            // Too large for a float: the CPU gives 0 and tells it, the GPU infinity.
            "Add" or "Subtract" or "Multiply" => cpu == 0 && float.IsInfinity(gpu),
            // The GPU takes the whole number beside the quotient when that times b is a (#562).
            "Divide" => cpu == 0 && float.IsInfinity(gpu) || item.Units == 1 && gpu == MathF.Round(gpu),
            // The exact formulas: in double on the CPU, in float on the GPU. Its angles beyond 65,536 are wrapped in float.
            "Sin" or "Cos" => Math.Abs(x) > 65536 ? Math.Abs(cpu) <= 1 && Math.Abs(gpu) <= 1.000001 : apart <= 4e-7,
            "Exp" or "Log" => item.Units <= 1,
            "Pow" => apart <= size * 1.2e-5 || Math.Abs(cpu) == float.MaxValue && gpu == 0 || Math.Max(size, Math.Abs(gpu)) < 1.17549435e-38f && apart < 1e-42,
            "ATan2" => apart <= 1e-6, // the GPU has only the fast one
            _ => false
        };
    }

    private static List<Difference> Compared(GraphNodeDefinition definition, GpuOp op, string[] ports, out int count)
    {
        static int Width(string? type) => type switch { "Float" => 1, "FloatX2" => 2, "FloatX3" => 3, "FloatX4" or "Color" => 4, _ => 0 };
        var widths = ports.Select(port => Width(definition.InputPorts!.Single(item => item.Id == port).PortType ?? definition.PortType)).ToArray();
        var output = definition.OutputPorts?[0].Id;
        var width = Width(definition.GetOutputPortType(output) ?? definition.PortType);
        count = 0;
        if (width == 0 || widths.Contains(0)) throw new InvalidOperationException($"{definition.TypeName} has a type that this test does not know.");
        // Without a word of its own such a node follows the project, and then it is one of the MathRuntimeFast nodes on both sides.
        NodeParameterSnapshot[] exact = definition.Parameters.Any(item => item.Id == MathPrecision.ParameterId) ? [new(MathPrecision.ParameterId, "string", JsonSerializer.SerializeToElement("exact"))] : [];
        var vectors = Vectors(widths);
        count = vectors.Count;
        var found = new List<Difference>();
        foreach (var part in vectors.Chunk(300))
        {
            var nodes = part.Select(inputs => new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters:
                [.. ports.Select((port, index) => Parameter(port, inputs[index])), .. exact])).ToArray();
            using var effect = new NativeSpawnableSession(new SpawnableGroupPackage(VfxProgram.Compile(new(nodes, [])).ToPackageBinary(), []) { AutoDestroyWhenIdle = false }, TestEnvironment.NativeLibrary());
            effect.Advance(0);
            for (var index = 0; index < part.Length; index++)
            {
                var cpu = effect.ReadRoot(nodes[index].Id).Lanes;
                var gpu = Gpu(op, width, part[index]);
                for (var lane = 0; lane < width; lane++)
                    if (BitConverter.SingleToInt32Bits((float)cpu[lane]) != BitConverter.SingleToInt32Bits(gpu[lane])) found.Add(new(definition.TypeName, part[index], lane, (float)cpu[lane], gpu[lane]));
            }
        }
        return found;
    }

    private static NodeParameterSnapshot Parameter(string id, float[] value) =>
        new(id, value.Length == 1 ? "float" : "vector" + value.Length, value.Length == 1 ? JsonSerializer.SerializeToElement((double)value[0]) : JsonSerializer.SerializeToElement(value.Select(lane => (double)lane).ToArray()));

    // One number: all special ones and 500 drawn. Two: each special one with each. Else 1,500 drawn of both kinds.
    private static List<float[][]> Vectors(int[] widths)
    {
        var random = new Random(291);
        float Any() => random.Next(3) == 0 ? Special[random.Next(Special.Length)] : (float)((random.Next(2) * 2 - 1) * Math.Pow(10, random.NextDouble() * 8 - 4));
        var all = new List<float[][]>();
        if (widths is [1]) all.AddRange(Special.Select(value => new[] { new[] { value } }));
        if (widths is [1, 1]) all.AddRange(Special.SelectMany(a => Special.Select(b => new[] { new[] { a }, new[] { b } })));
        var drawn = widths is [1] ? 500 : 1500;
        for (var index = 0; index < drawn; index++) all.Add([.. widths.Select(width => Enumerable.Range(0, width).Select(_ => Any()).ToArray())]);
        return all;
    }

    private static float[] Gpu(GpuOp op, int width, float[][] inputs)
    {
        static uint Type(int lanes) => lanes == 1 ? 0u : (uint)lanes + 2;
        var instruction = new uint[8];
        instruction[0] = (uint)op | Type(width) << 16;
        var words = new uint[16];
        for (var index = 0; index < 4; index++)
        {
            instruction[2 + index] = index < inputs.Length ? Type(inputs[index].Length) << 24 | (uint)(index * 4) : 0xffffffffu;
            for (var lane = 0; index < inputs.Length && lane < inputs[index].Length; lane++) words[index * 4 + lane] = BitConverter.SingleToUInt32Bits(inputs[index][lane]);
        }
        var result = new uint[4];
        var status = libera_gpu_pure_operation(instruction, words, null, 0, result);
        return status == 0 ? [.. result.Select(BitConverter.UInt32BitsToSingle)] : throw new InvalidOperationException($"{op}: {status}");
    }
}
