using System.Text;

namespace LiberaFx.Converter.Ir;

/// <summary>How a target names what stands in its instructions (<see cref="IrText"/>).</summary>
public interface IIrNames
{
    string Operation(IrInstruction item);
    /// <summary>The type of the result, or "" when there is none.</summary>
    string Type(IrInstruction item);
    /// <summary>What decides the value beside the inputs: a number, an attribute, a table. "" when nothing does.</summary>
    string Settings(IrInstruction item);
    /// <summary>The part of a value that an operand names, with its dot or bracket.</summary>
    string Part(IrInstruction value, int lane);
}

/// <summary>
/// Pyxis as text (docs/design/foundation-2.md, P1): its head, then one line for each instruction in its order, with the node that it comes from. For reading and for the golden texts of the
/// tests; nothing reads it back.
/// <code>v3 = Multiply Float3 v1, v2.x  ; flow/update/drift</code>
/// </summary>
public static class IrText
{
    private const int NodeColumn = 72;

    /// <param name="node">The name of a node for its reader.</param>
    public static string Write(IrProgram program, IIrNames names, Func<IrNode, string> node)
    {
        var values = new Dictionary<IrInstruction, int>();
        var text = new StringBuilder();
        foreach (var uses in program.Head.Uses.GroupBy(use => use.Kind).OrderBy(group => group.Key))
            text.Append("  # ").Append(uses.Key).Append(uses.Key == IrUseKind.ReadsOthers ? "" : ": ")
                .AppendJoin(", ", uses.Select(use => use.Name).Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal)).Append('\n');
        foreach (var item in program.Instructions)
        {
            var line = new StringBuilder("  ");
            if (!item.Is(IrFlags.NoValue))
            {
                values.Add(item, values.Count);
                line.Append('v').Append(values[item]).Append(" = ");
            }
            line.Append(names.Operation(item));
            if (names.Type(item) is { Length: > 0 } type) line.Append(' ').Append(type);
            if (names.Settings(item) is { Length: > 0 } settings) line.Append(' ').Append(settings);
            line.Append(item.Inputs.Count > 0 ? " " : "").AppendJoin(", ", item.Inputs.Select(input => $"v{values[input.Value]}{names.Part(input.Value, input.Lane)}"));
            line.Append(' ', Math.Max(1, NodeColumn - line.Length)).Append("; ").Append(node(item.Node));
            if (item.SharedBy.Count > 0) line.Append(", also ").AppendJoin(", ", item.SharedBy.Select(node));
            text.Append(line).Append('\n');
        }
        return text.ToString();
    }

    /// <summary>A lane by its letter.</summary>
    public static string Lane(int lane) => lane is >= 0 and < 4 ? "." + "xyzw"[lane] : $"[{lane}]";
    /// <summary>A number so that it reads back to the same bits.</summary>
    public static string Number(float value) => value.ToString("R", System.Globalization.CultureInfo.InvariantCulture);
    public static string Numbers(IEnumerable<float> values) => values.Select(Number).ToArray() is [var one] ? one : $"({string.Join(", ", values.Select(Number))})";
}
