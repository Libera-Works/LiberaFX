using System.Collections.Concurrent;
using System.Globalization;
using System.Text.Json;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;

namespace LiberaFx.Services.Figures;

/// <summary>#362: the course of a formula of x in a figure. Core calculates it, as the value of a formula in a field (<see cref="FormulaSampler"/>): x is the time there.</summary>
internal static class FigurePlot
{
    public const int Count = 129;
    private const int MaximumKept = 256;
    private static readonly ConcurrentDictionary<(string, double, double), Lazy<Task<IReadOnlyList<(double X, double Y)>?>>> Kept = new();

    /// <summary>The places of the plot, made beside the editor and only once; null when they cannot be made here.</summary>
    public static Task<IReadOnlyList<(double X, double Y)>?> SampleAsync(string formula, double from, double to)
    {
        if (Kept.Count >= MaximumKept) Kept.Clear();
        return Kept.GetOrAdd((formula, from, to), key => new(() => Task.Run(() => Sample(key.Item1, key.Item2, key.Item3)))).Value;
    }

    private static IReadOnlyList<(double X, double Y)>? Sample(string formula, double from, double to)
    {
        try
        {
            var (graph, result) = Graph(formula, from);
            using var sampler = FormulaSampler.Create(graph, result, graph.Nodes.Single(node => node.Id == result).Kind == NamedValues.Declaration ? NamedValues.Out : null);
            if (sampler?.Over(0, to - from, Count) is not { } samples) return null;
            return [.. samples.Values.Select((value, index) => (from + (to - from) * index / (Count - 1), value[0]))];
        }
        catch (InvalidDataException) { return null; }
    }

    /// <summary>Throws <see cref="InvalidDataException"/> with a sentence when this is no formula of x that gives a number.</summary>
    public static void Check(string formula) => Graph(formula, 0);

    private static (GraphSnapshot Graph, Guid Result) Graph(string formula, double from)
    {
        var definition = GraphNodeDefinition.Find(ParameterReads.Constant("float")!.Kind)!;
        GraphNodeSnapshot Number(string name) => new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(ParameterReads.Value, "float", JsonSerializer.SerializeToElement(0))]);
        var (x, result) = (Number("x"), Number("y"));
        try
        {
            var graph = ConstantFormula.WithFormula(new([x, result], []), x.Id, $"time() + ({from.ToString("R", CultureInfo.InvariantCulture)})", null, null);
            return (ConstantFormula.WithFormula(graph, result.Id, formula, null, null), result.Id);
        }
        catch (LineSyntaxException error) { throw new InvalidDataException($"The plot \"{formula}\": {error.Message}"); }
    }
}
