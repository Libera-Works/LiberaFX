namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #562: the rotations of Core/Shared/Vm/Rotations.lsl as instructions that the GPU has. The steps are generated from that file
/// (Tools/Write-Rotations.py), as the CPU's code is.
/// </summary>
public static partial class RotationFormulas
{
    /// <param name="Inputs">The function's inputs from 0 on, then the steps.</param>
    /// <param name="Value">Of a Constant.</param>
    /// <param name="Lane">Of a Component.</param>
    public readonly record struct Step(GpuOp Op, GpuType Type, int[] Inputs, double[]? Value = null, int? Lane = null);

    public static IEnumerable<string> Names => ByName.Keys;

    /// <summary>Makes the function of its steps. <paramref name="make"/> gets a step and what it reads.</summary>
    public static T Make<T>(string name, IReadOnlyList<T> inputs, Func<Step, T[], T> make)
    {
        var (steps, result) = ByName[name];
        var values = new List<T>(inputs);
        foreach (var step in steps) values.Add(make(step, [.. step.Inputs.Select(input => values[input])]));
        return values[result];
    }
}
