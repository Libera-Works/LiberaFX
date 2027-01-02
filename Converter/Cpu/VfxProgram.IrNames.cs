using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

public sealed partial class VfxProgram
{
    private static readonly Lazy<Dictionary<Guid, string>> KindsByType = new(() =>
        GraphNodeDefinition.All.GroupBy(item => item.TypeId).ToDictionary(group => group.Key, group => group.First().Kind.Value));

    /// <summary>The CPU's instructions as text (<see cref="IrText"/>).</summary>
    private sealed class CpuIrNames(ProgramIr ir) : IIrNames
    {
        private static VmOp? Op(IrInstruction item) => item.Operation.HasNumber ? (VmOp)item.Operation.Number : null;

        public string Operation(IrInstruction item) => item.Operation.Op.ToString();

        public string Type(IrInstruction item)
        {
            if (item.Is(IrFlags.NoValue)) return "";
            if (item.Source is not NodeRow row) return item.Type.ToString();
            if (Op(item) is { } op && (int)op < VmOperations.FirstSystemOp) return string.Join('+', VmOperations.Results[(int)op]);
            return string.Join('+', row.Outputs.Where(output => output.Place.Value == item).Select(output => TypeOf(output.Type)));
        }

        // A part starts at a word. An instruction with several outputs names the one that it is in.
        public string Part(IrInstruction value, int lane)
        {
            if (lane <= 0) return "";
            if (Op(value) is not { } op || (int)op >= VmOperations.FirstSystemOp || VmOperations.Table[(int)op] is not { Outputs.Length: > 1 } info) return IrText.Lane(lane);
            var output = Array.FindLastIndex(info.OutputOffsets, offset => offset <= lane);
            var rest = lane - info.OutputOffsets[output];
            return (output == 0 ? "" : "." + info.OutputNames[output]) + (rest == 0 ? "" : IrText.Lane(rest));
        }

        public string Settings(IrInstruction item)
        {
            if (item.Source is Constant number)
                return number.Type == VmType.Int32 ? ((int)number.Values[0]).ToString(System.Globalization.CultureInfo.InvariantCulture) : IrText.Numbers(number.Values.Select(value => (float)value));
            if (item.Is(IrFlags.Constant)) return item.Type == IrType.Int ? ((int)item.Words![1]).ToString(System.Globalization.CultureInfo.InvariantCulture) : IrText.Numbers(item.Words!.Skip(1).Select(BitConverter.UInt32BitsToSingle));
            if (item.Operation == IrCatalogue.Cpu.Component) return IrText.Lane((int)item.Words![0]);
            if (item.Source is not NodeRow row) return "";
            var guard = item.Words is [var words, ..] && words != uint.MaxValue ? $" in branch {words}" : "";
            return ((row.TypeRecord < 0 ? "" : KindOf(new Guid(ir.TypeRecords[row.TypeRecord].AsSpan(0, 16), bigEndian: true))) + guard).Trim();
        }

        private static string KindOf(Guid type) => KindsByType.Value.TryGetValue(type, out var kind) ? kind : type.ToString("D");
    }
}
