using System.Text.RegularExpressions;

namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #395: the operations of Core/Shared/Vm/Formulas.lsl that the GPU has no instruction for, made of the instructions it has. The steps are
/// generated from that file (Tools/Write-VmFormulas.py). They need no operator's descriptor: an effect without GPU operators uses them too (#318).
/// </summary>
public static partial class VmFormulas
{
    /// <param name="Number">Of a Constant.</param>
    /// <param name="Inputs">The formula's inputs from 0 on, then the steps.</param>
    private readonly record struct Step(GpuOp Op, double Number, int[] Inputs);

    private static readonly Dictionary<string, (string Name, string[] Inputs, string Text, Step[] Steps)> ByName = Formulas.ToDictionary(item => item.Name, StringComparer.Ordinal);

    public static IEnumerable<string> Names => ByName.Keys;
    public static int InputCount(string name) => ByName[name].Inputs.Length;

    /// <summary>The formula in the text of a kernel, with these expressions as its inputs.</summary>
    internal static string Text(string name, params string[] inputs) =>
        Regex.Replace(ByName[name].Text, @"\b[A-Za-z]\w*\b(?!\()", match => inputs[Array.IndexOf(ByName[name].Inputs, match.Value)]);

    /// <summary>Makes the operation of its steps. <paramref name="make"/> gets an instruction, the number of a Constant, and what it reads.</summary>
    public static T Make<T>(string name, IReadOnlyList<T> inputs, Func<GpuOp, double, T[], T> make)
    {
        var values = new List<T>(inputs);
        foreach (var step in ByName[name].Steps) values.Add(make(step.Op, step.Number, [.. step.Inputs.Select(input => values[input])]));
        return values[^1];
    }
}
