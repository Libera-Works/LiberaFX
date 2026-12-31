using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Gpu;

/// <summary>The GPU's instructions as text (<see cref="IrText"/>).</summary>
internal sealed class GpuIrNames : IIrNames
{
    public string Operation(IrInstruction item) => GpuOperatorNames.IsFromPack((GpuOp)item.Operation.Number) ? GpuOperatorNames.FullName((GpuOp)item.Operation.Number) : item.Operation.Op.ToString();

    public string Type(IrInstruction item) => item.Is(IrFlags.NoValue) ? "" : item.Type.ToString();

    public string Part(IrInstruction value, int lane) => lane == IrOperand.Whole ? "" : IrText.Lane(lane);

    public string Settings(IrInstruction item) => item.Source switch
    {
        AttributeWrite write => write.Attribute,
        GpuNode { Op: GpuOp.ReadAttribute or GpuOp.ReadAttributeById, Attribute: { } attribute } => attribute,
        GpuNode { Op: GpuOp.ReadUniform, Uniform: { } uniform } => uniform,
        GpuNode { Op: GpuOp.Component } => IrText.Lane((int)item.Aux),
        _ when item.Is(IrFlags.Constant) => GpuOperationRegistry.Float(item.ValueType)
            ? IrText.Numbers(item.ImmediateBits[..(int)GpuEncodedKernel.Lanes(item.ValueType)].ToArray().Select(BitConverter.UInt32BitsToSingle))
            : item.ValueType == GpuType.Int ? ((int)item.Integer).ToString(System.Globalization.CultureInfo.InvariantCulture) : item.Integer.ToString(System.Globalization.CultureInfo.InvariantCulture),
        // The words as the interpreter gets them: a slot or a table, an integer, four floats.
        _ => string.Join(' ', new[]
        {
            item.Aux == 0 ? "" : $"#{item.Aux}",
            item.Integer == 0 ? "" : $"0x{item.Integer:x}",
            item.ImmediateBits.IndexOfAnyExcept(0u) < 0 ? "" : IrText.Numbers(item.ImmediateBits.ToArray().Select(BitConverter.UInt32BitsToSingle))
        }.Where(word => word.Length > 0))
    };
}
