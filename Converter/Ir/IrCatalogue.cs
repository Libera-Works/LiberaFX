namespace LiberaFx.Converter.Ir;

/// <summary>
/// What the operations of Pyxis read and give (Editor/Assets/Vm/Operations.json). The tables are generated; each target has its own operations beside them:
/// <c>GpuBuiltInPack.Instructions</c>, <c>VmOperations.Ir</c>, <c>PixelOperations.Of</c>.
/// </summary>
public static partial class IrCatalogue
{
    /// <param name="Least">The inputs that must be there.</param>
    /// <param name="Many">The last input may stand any number of times.</param>
    private sealed record Form(int Least, bool Many, IrType[][] Inputs, IrType[] Result);

    /// <summary>What is wrong with an instruction by the catalogue, or null: the number of its inputs, their types, the type of its result.</summary>
    /// <param name="inputTypes">False on the CPU, whose operands name words of a value.</param>
    /// <param name="resultType">False too in a picture, where every value has four lanes: there only the number of inputs counts.</param>
    public static string? Fault(IrInstruction item, bool inputTypes, bool resultType = true)
    {
        if (item.Operation.Op == IrOp.None) return null; // an operator of a project says itself what it takes
        var form = Forms[(int)item.Operation.Op];
        if (item.Inputs.Count < form.Least || !form.Many && item.Inputs.Count > form.Inputs.Length) return $"{item.Operation.Op} has {item.Inputs.Count} inputs";
        if (item.Is(IrFlags.NoValue) ? form.Result.Length > 0 : resultType && item.Type != IrType.None && Array.IndexOf(form.Result, item.Type) < 0) return $"{item.Operation.Op} gives no {item.Type}";
        for (var input = 0; inputTypes && input < item.Inputs.Count; ++input)
        {
            var allowed = form.Inputs[Math.Min(input, form.Inputs.Length - 1)];
            var type = item.Inputs[input].Lane == IrOperand.Whole ? item.Inputs[input].Value.Type : IrType.Float;
            // A Float counts for each lane of a wider value.
            if (Array.IndexOf(allowed, type) < 0) return $"input {input} of {item.Operation.Op} is a {type}";
        }
        return null;
    }
}
