using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Native;

namespace LiberaFx.Services.Preview;

/// <summary>The value of a formula at the times of the timeline: <paramref name="Width"/> numbers for each one.</summary>
public sealed record FormulaSamples(int Width, double Start, double End, double[][] Values)
{
    /// <summary>The lowest and the highest value of one number, never cut at 1; null when there is none.</summary>
    public (double Low, double High)? Range(int part)
    {
        var values = Values.Select(value => value[part]).Where(double.IsFinite).ToArray();
        return values.Length == 0 ? null : (values.Min(), values.Max());
    }
}

/// <summary>
/// #621: what a formula gives, for the field that shows it. Core calculates it from the nodes of the formula and all that they read, as the preview's Motion graph is
/// calculated (<see cref="PreviewMotionPlayer"/>), so it is the number of the effect and no second way to calculate. A formula that reads what only a running effect has (a particle,
/// a Signal, the game) has no value here.
/// </summary>
internal sealed class FormulaSampler : IDisposable
{
    private const int ParticleDoubles = 24, MaximumNodes = 512;
    private readonly IntPtr _program;
    private readonly int[] _columns;
    private readonly double[] _values;
    private readonly object _gate = new();
    private bool _disposed;

    public int Width { get; }

    private FormulaSampler(IntPtr program, int stride, int[] columns, int width) => (_program, _columns, _values, Width) = (program, columns, new double[stride], width);

    /// <summary>The value at an output of a node of this level; null when only a running effect has it.</summary>
    public static FormulaSampler? Create(GraphSnapshot level, Guid node, string? output)
    {
        try
        {
            if (Closed(level, node) is not { } graph) return null;
            var type = GraphPolymorphism.Resolve(graph).GetValueOrDefault(node)?.GetOutputPortType(output);
            // Row 0 of a matrix takes four numbers as they are.
            string[]? steps = type switch
            {
                "Float" => ["ScalarToVector4"], "Int32" => ["Int32ToFloat", "ScalarToVector4"], "Bool" => ["BoolToFloat", "ScalarToVector4"],
                "FloatX2" => ["Vector2ToVector4"], "FloatX3" => ["Vector3ToVector4"], "FloatX4" => [], "Color" => ["ColorToVector4"], _ => null
            };
            if (steps is null) return null;
            var nodes = graph.Nodes.ToList();
            var wires = graph.Connections.ToList();
            Guid Add(string kind, params NodeParameterSnapshot[] parameters)
            {
                var definition = GraphNodeDefinition.Find(new(kind))!;
                nodes.Add(new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: parameters));
                return nodes[^1].Id;
            }
            foreach (var step in steps)
            {
                var next = Add(step);
                wires.Add(new(node, next, "a", output));
                (node, output) = (next, GraphNodeDefinition.Find(new(step))!.OutputPorts is { Count: > 0 } ports ? ports[0].Id : null);
            }
            var matrix = Add("MatrixCompose");
            wires.Add(new(node, matrix, "row0", output));
            var last = Add(RenderGraphSchema.OutputKind, new NodeParameterSnapshot(RenderGraphSchema.RendererTypeParameter, "string",
                System.Text.Json.JsonSerializer.SerializeToElement(PreviewMotionGraph.ContainerTypeId.ToString("D"))));
            wires.Add(new(matrix, last, "matrix", "value"));
            var compiled = PreviewMotionCompilation.Compile(new(nodes, wires));
            // The clock is known; a copy of the preview, a particle and a camera are not.
            if (compiled.Inputs.Any(input => input.Live && input.Source != RenderGraphInputSource.Clock)) return null;
            if (CoreLibrary.Function<Create_>("libera_render_graph_create")(compiled.Binary, (ulong)compiled.Binary.Length, out var program) != 0) return null;
            return new(program, compiled.Stride, [.. RenderGraphCompilation.MatrixColumns.Select(name => compiled.Outputs.Single(item => item.Id == "matrix_" + name).Offset)],
                type switch { "FloatX2" => 2, "FloatX3" => 3, "FloatX4" or "Color" => 4, _ => 1 });
        }
        // What cannot stand in such a graph has no value here; the effect itself says what is wrong with it.
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or KeyNotFoundException or ArgumentException or DllNotFoundException or EntryPointNotFoundException)
        {
            return null;
        }
    }

    // The node and everything that it reads. A pin that takes its value from further out cannot be followed.
    private static GraphSnapshot? Closed(GraphSnapshot level, Guid node)
    {
        var byId = level.Nodes.ToDictionary(item => item.Id);
        var into = level.Connections.ToLookup(wire => wire.TargetNodeId);
        // A card that reads a name is not wired to the one that has it.
        var declared = level.Nodes.Where(item => item.Kind.Value == "NamedRerouteDeclaration").ToLookup(Name);
        var read = new HashSet<Guid>();
        var open = new Stack<Guid>([node]);
        while (open.TryPop(out var id))
        {
            if (!byId.TryGetValue(id, out var item) || !read.Add(id)) continue;
            if (read.Count > MaximumNodes) return null;
            foreach (var wire in into[id]) open.Push(wire.SourceNodeId);
            if (item.Kind.Value == "NamedRerouteUsage" && declared[Name(item)].FirstOrDefault() is { } source) open.Push(source.Id);
        }
        return new([.. level.Nodes.Where(item => read.Contains(item.Id)).Select(item => item with { ExpressionOwner = null })],
            [.. level.Connections.Where(wire => read.Contains(wire.SourceNodeId) && read.Contains(wire.TargetNodeId))]);

        static string Name(GraphNodeSnapshot item) => item.Parameters?.FirstOrDefault(value => value.Id == "name")?.Value.GetString() ?? "";
    }

    public double[]? At(double seconds)
    {
        lock (_gate)
        {
            if (_disposed) return null;
            // The ages of the effect and of its scope are the time of the timeline; one step is that of 60 frames in a second.
            var time = double.IsFinite(seconds) ? seconds : 0;
            if (CoreLibrary.Function<SetClock>("libera_render_graph_set_clock")(_program, [time, time, time, time, 1 / 60d, 0]) != 0 ||
                CoreLibrary.Function<Evaluate>("libera_render_graph_evaluate")(_program, new double[ParticleDoubles], 1, new double[4], 4, _values) != 0) return null;
            return [.. _columns.Take(Width).Select(column => _values[column])];
        }
    }

    public FormulaSamples? Over(double start, double end, int count)
    {
        var values = new double[count][];
        for (var index = 0; index < count; index++)
        {
            if (At(start + (end - start) * index / (count - 1)) is not { } value) return null;
            values[index] = value;
        }
        return new(Width, start, end, values);
    }

    public void Dispose()
    {
        lock (_gate)
        {
            if (_disposed) return;
            _disposed = true;
            CoreLibrary.Function<Destroy>("libera_render_graph_destroy")(_program);
        }
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create_(byte[] bytes, ulong size, out IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Destroy(IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetClock(IntPtr graph, double[] clock);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Evaluate(IntPtr graph, double[] particles, ulong count, double[] custom, ulong customStride, [Out] double[] values);
}
