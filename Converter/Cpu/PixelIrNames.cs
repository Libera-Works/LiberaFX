using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Cpu;

/// <summary>The steps of a picture as text (<see cref="IrText"/>). Every value has four lanes.</summary>
internal sealed class PixelIrNames(PixelTables tables) : IIrNames
{
    public string Operation(IrInstruction item) => item.Operation.Op.ToString();
    public string Type(IrInstruction item) => item.Is(IrFlags.NoValue) ? "" : item.Type.ToString();
    public string Part(IrInstruction value, int lane) => "";

    public string Settings(IrInstruction item)
    {
        if (item.Row is { } row) return Row(row);
        if (!item.IsStep) return item.Words is [var block] ? Block((int)block) : "";
        var missing = string.Concat(Enumerable.Range(0, 4).Where(input => item.Input(input) is null && Enumerable.Range(input + 1, 3 - input).Any(later => item.Input(later) is not null)).Select(input => $" no-{"abcd"[input]}"));
        return ((item.Variant == 0 ? "" : $"variant {item.Variant}") + missing + (item.Table < 0 ? "" : " table " + Block(item.Table))).Trim();
    }

    private static string Row(PixelRow row) => IrText.Numbers([row.X, row.Y, row.Z, row.W]);

    // A long table (the levels of a curve) shows only its beginning.
    private string Block(int block)
    {
        var (rows, wires, links) = tables[block];
        return "[" + string.Join(' ', rows.Take(4).Select(Row)) + (rows.Length > 4 ? $" and {rows.Length - 4} rows" : "") + (wires.Length > 0 ? $" wired {wires.Length}" : "") +
            (links.Length > 0 ? $" links {links.Length}" : "") + "]";
    }
}
