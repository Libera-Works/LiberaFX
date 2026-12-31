using System.Globalization;
using System.Text;
using System.Text.RegularExpressions;
using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Gpu;

/// <summary>One instruction as one statement of Vela.</summary>
public sealed record GpuVelaStatement(IrInstruction Instruction, string Text);

/// <summary>
/// The program of a Spawn or an Update as text of Vela (docs/design/foundation-2.md, section 3.6). It calls the function that the catalogue names for an operation
/// (<see cref="GpuVelaCalls"/>), which is the one that the interpreter calls. Each instruction is one statement, in the order of the program, and it belongs to the node
/// of its instruction: nothing here puts two together, takes one away or knows what comes before or after it.
/// </summary>
public sealed partial class GpuVela
{
    private const string Begin = "    // BEGIN Program", End = "    // END Program";
    private readonly Dictionary<IrInstruction, string> _names = [];

    public KernelStage Stage { get; }
    /// <summary>The kinds of World Field that the shader knows; the text of the statements is the same for all.</summary>
    public GpuFieldKinds FieldKinds { get; init; }
    public IReadOnlyList<GpuVelaStatement> Statements { get; }
    /// <summary>What it cannot write yet, by name: then the interpreter runs the program.</summary>
    public IReadOnlyList<string> Missing { get; }

    /// <summary>For the listing: sees every kernel that this flow of control compiles.</summary>
    internal static Action<CompiledRegisterKernel>? Listener { get => Listening.Value; set => Listening.Value = value; }
    private static readonly AsyncLocal<Action<CompiledRegisterKernel>?> Listening = new();

    public GpuVela(CompiledRegisterKernel kernel)
    {
        (Stage, FieldKinds) = (kernel.Stage, kernel.WorldFieldKinds);
        // The packet stays bound, so a table of a curve is read where the packet has it.
        var tables = kernel.Encoded.Sources.Select((item, index) => (item, Aux: kernel.Encoded.Instructions[index][6])).ToDictionary(item => item.item, item => item.Aux);
        var (statements, missing) = (new List<GpuVelaStatement>(), new List<string>());
        if (Stage == KernelStage.Render) missing.Add("Render Graph");
        foreach (var item in kernel.Encoded.Program.Instructions)
        {
            if (!item.Is(IrFlags.NoValue)) _names.Add(item, "v" + _names.Count.ToString(CultureInfo.InvariantCulture));
            if (Statement(item, tables.GetValueOrDefault(item, item.Aux)) is { } text) statements.Add(new(item, text));
            else missing.Add(new GpuIrNames().Operation(item));
        }
        (Statements, Missing) = (statements, [.. missing.Distinct()]);
    }

    /// <summary>The statements, each with the name of its node beside it.</summary>
    /// <param name="node">Null: without names, so that two effects with the same program have the same text.</param>
    public string Text(Func<IrNode, string>? node = null)
    {
        if (Missing.Count > 0) throw new NotSupportedException($"Vela is not written yet for: {string.Join(", ", Missing)}.");
        var text = new StringBuilder();
        foreach (var (item, statement) in Statements)
            text.Append("    ").Append(statement).Append(node is null ? "" : " // " + Comment(string.Join(", also ", item.SharedBy.Prepend(item.Node).Select(node)))).Append('\n');
        return text.ToString();
    }

    /// <summary>The source of the interpreter (GpuParticle.lsl) with this program in the place of its loop. What a particle does before and after its program stays; of the World Fields' function only the kinds that the program may meet.</summary>
    public string Compose(string interpreter, Func<IrNode, string>? node = null)
    {
        int begin = interpreter.IndexOf(Begin, StringComparison.Ordinal), end = interpreter.IndexOf(End, StringComparison.Ordinal);
        if (begin < 0 || end < begin) throw new InvalidDataException("GpuParticle.lsl has no place for a program.");
        return GpuFieldShader.With(interpreter[..begin] + Text(node) + interpreter[(interpreter.IndexOf('\n', end) + 1)..], FieldKinds);
    }

    // A backslash at its end would take the next line into the comment.
    private static string Comment(string name) => string.Concat(name.Select(letter => char.IsControl(letter) || letter is '\\' or '\u2028' or '\u2029' ? ' ' : letter));

    private string? Statement(IrInstruction item, uint aux)
    {
        var type = item.ValueType;
        if (type > GpuType.Float4) return null;
        string? value;
        if (item.Is(IrFlags.Constant)) value = Constant(item);
        else if (item.Is(IrFlags.Lane)) value = Convert(Name(type), new(item, (int)item.Aux), false, 0);
        else value = Call(item, type, aux);
        return value is null ? null : item.Is(IrFlags.NoValue) ? value + ";" : $"{Name(type)} {_names[item]} = {value};";
    }

    private string? Call(IrInstruction item, GpuType type, uint aux)
    {
        // An operator of a project's pack has no operation of the catalogue.
        if (item.Operation.Op == IrOp.None || GpuVelaCalls.Of(item.Operation.Op) is not { Length: > 0 } lines) return null;
        var calls = lines.Select(line => (Gives: line[..line.IndexOf(':')], Text: line[(line.IndexOf(':') + 2)..])).ToArray();
        var own = Name(type);
        var call = calls.FirstOrDefault(call => call.Gives == own && Part().Matches(call.Text).All(part => !Loses(item, part)));
        if (call.Text is null) call = calls.FirstOrDefault(call => call.Gives is "none" or "same" or "bits" || call.Gives == own || Lanes(call.Gives) > 1 && Lanes(call.Gives) >= Lanes(own) && !Whole(type));
        var each = call.Text is null;
        if (each) call = calls.FirstOrDefault(call => call.Gives == "float" && Lanes(own) > 1);
        if (call.Text is null) return null;
        // A Float counts for each lane of a wider value where the interpreter widens it: in operations on lanes with more than one of them.
        var wide = Lanes(own) > 1 && (item.Is(IrFlags.LaneByLane) || each);
        if (each && (call.Text.Contains("{immediate}", StringComparison.Ordinal) ||
            Part().Matches(call.Text).Where(part => part.Value.StartsWith("{float ", StringComparison.Ordinal)).ToArray() is [var only] && Input(item, only) is { } input && Lanes(input) == 1)) return null;
        string Fill(int lane) => Part().Replace(call.Text, part => part.Groups["setting"].Value switch
        {
            "aux" => aux.ToString(CultureInfo.InvariantCulture) + "u",
            "integer" => item.Integer.ToString(CultureInfo.InvariantCulture) + "u",
            "type" => ((uint)type).ToString(CultureInfo.InvariantCulture) + "u",
            "immediate" => $"float4({string.Join(", ", item.ImmediateBits.ToArray().Select(Number))})",
            _ => Convert(part.Groups["type"].Value == "same" ? own : part.Groups["type"].Value, Input(item, part), wide, lane)
        });
        if (each) return $"{own}({string.Join(", ", Enumerable.Range(0, Lanes(own)).Select(Fill))})";
        var text = Fill(0);
        if (call.Gives is "none" or "same" || call.Gives == own) return text;
        if (call.Gives == "bits")
            return type switch
            {
                GpuType.Float4 => $"asfloat({text})",
                GpuType.Float2 or GpuType.Float3 => $"asfloat({text}).{"xyzw"[..Lanes(own)]}",
                _ => Scalar(own, $"{text}.x", "uint")
            };
        return Lanes(own) > 1 ? $"{text}.{"xyzw"[..Lanes(own)]}" : Scalar(own, $"{text}.x", "float");
    }

    private static bool Whole(GpuType type) => type is GpuType.Int or GpuType.UInt;

    private static IrOperand? Input(IrInstruction item, Match part) => part.Groups["input"].Value is { Length: 1 } letter && letter[0] - 'a' < item.Inputs.Count ? item.Inputs[letter[0] - 'a'] : null;

    private static int Lanes(IrOperand operand) => operand.Lane == IrOperand.Whole ? (int)GpuEncodedKernel.Lanes(operand.Value.ValueType) : 1;
    private static int Lanes(string type) => type is "float2" or "float3" or "float4" ? type[^1] - '0' : 1;

    private static bool Loses(IrInstruction item, Match part) => part.Groups["type"].Value is not ("" or "same" or "bits" or "whole" or "id") && Input(item, part) is { } input && Lanes(input) > Lanes(part.Groups["type"].Value);

    /// <summary>An operand as a call wants it. An input that is not there is 0, and so are the lanes that a value does not have.</summary>
    /// <param name="lane">Of a vector that a call of one float reads.</param>
    private string Convert(string to, IrOperand? operand, bool wide, int lane)
    {
        if (operand is not { } from) return to switch { "bits" => "uint4(0u, 0u, 0u, 0u)", "int" => "0", "uint" or "whole" or "id" => "0u", "bool" => "false", "float" => "0.0", _ => $"{to}({Zeros(Lanes(to))})" };
        var (name, type) = (_names[from.Value], Name(from.Value.ValueType));
        if (from.Lane != IrOperand.Whole && Lanes(type) > 1) (name, type) = ($"{name}.{"xyzw"[from.Lane]}", "float");
        // The interpreter reads a lane as a float, whatever the value is.
        else if (from.Lane != IrOperand.Whole) (name, type) = (Scalar("float", name, type), "float");
        var lanes = Lanes(type);
        if (to == "whole") return type == "float" ? $"LiberaGpuWhole(0u, asuint({name}))" : Scalar("uint", lanes > 1 ? name + ".x" : name, lanes > 1 ? "float" : type);
        // The interpreter's function takes the type of the operand's word: a Float, or the bits of a whole number.
        if (to == "id") return $"LiberaGpuWholeId({(type == "float" ? 0 : (uint)(type == "uint" ? GpuType.UInt : GpuType.Int) << 24).ToString(CultureInfo.InvariantCulture)}u, {Scalar("uint", name, type)})";
        if (to == "bits") return lanes > 1 ? $"asuint({Convert("float4", operand, false, 0)})" : $"uint4({Scalar("uint", name, type)}, 0u, 0u, 0u)";
        if (type == to) return name;
        if (Lanes(to) == 1) return lanes > 1 ? Scalar(to, $"{name}.{"xyzw"[Math.Min(lane, lanes - 1)]}", "float") : Scalar(to, name, type);
        if (lanes >= Lanes(to)) return $"{name}.{"xyzw"[..Lanes(to)]}";
        if (lanes == 1) name = Scalar("float", name, type);
        return lanes == 1 && wide && to == "float4" ? $"LIBERA_SPLAT4({name})" : $"{to}({name}, {Zeros(Lanes(to) - lanes)})";
    }

    /// <summary>The same bits as another type, as the interpreter's registers give them.</summary>
    private static string Scalar(string to, string value, string from)
    {
        if (to == from) return value;
        var bits = from switch { "uint" => value, "bool" => $"({value} ? 1u : 0u)", _ => $"asuint({value})" };
        return to switch { "uint" => bits, "int" => $"asint({bits})", "bool" => $"{bits} != 0u", _ => $"asfloat({bits})" };
    }

    private static string Name(GpuType type) => type switch
    {
        GpuType.Int => "int", GpuType.UInt => "uint", GpuType.Bool => "bool", GpuType.Float2 => "float2", GpuType.Float3 => "float3", GpuType.Float4 => "float4", _ => "float"
    };

    private static string Zeros(int count) => string.Join(", ", Enumerable.Repeat("0.0", count));

    private static string Constant(IrInstruction item) => item.ValueType switch
    {
        GpuType.Int => item.Integer == 0x8000_0000u ? "-2147483647 - 1" : ((int)item.Integer).ToString(CultureInfo.InvariantCulture),
        GpuType.UInt => item.Integer.ToString(CultureInfo.InvariantCulture) + "u",
        GpuType.Bool => item.Integer != 0 ? "true" : "false",
        GpuType.Float => Number(item.ImmediateBits[0]),
        var type => $"{Name(type)}({string.Join(", ", item.ImmediateBits[..(int)GpuEncodedKernel.Lanes(type)].ToArray().Select(Number))})"
    };

    /// <summary>A number that every compiler reads back to the same bits. A decimal very large or small, -0 and what is no number stand as bits.</summary>
    private static string Number(uint bits)
    {
        var value = BitConverter.UInt32BitsToSingle(bits);
        if (bits == 0) return "0.0";
        if (!float.IsFinite(value) || Math.Abs(value) is < 1e-6f or > 1e9f) return $"asfloat(0x{bits:x8}u)";
        // The shortest text that gives the bits; as a decimal it has no exponent.
        return decimal.Parse(value.ToString("R", CultureInfo.InvariantCulture), NumberStyles.Float, CultureInfo.InvariantCulture).ToString("0.0##########################", CultureInfo.InvariantCulture);
    }

    [GeneratedRegex(@"\{(?:(?<setting>aux|integer|immediate|type)|(?<type>\w+) (?<input>[a-d]))\}")]
    private static partial Regex Part();
}
