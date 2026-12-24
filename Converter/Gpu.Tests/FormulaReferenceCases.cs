using System.Globalization;
using System.Text.RegularExpressions;

/// <summary>#395: the recorded results of the shared formulas (Core/tests/Vm/FormulaReference.txt, the CPU VM's own bits) as cases
/// that the three engines run on the graphics card, with the tolerance that Core/Shared/Vm/Formulas.lsl states for the operation.
/// Left out: what JSON has no number for (infinite, not a number), and denormal inputs, which a graphics card may take for 0.</summary>
internal static class FormulaReferenceCases
{
    // A result below the smallest normal number may be 0 on the graphics card.
    private const float SmallestNormal = 1.17549435e-38f;

    /// <summary>One case: the kernel of the math probe, up to four lanes of input and what each has to give.</summary>
    internal sealed record Case(string Kernel, float[] Inputs, float[] Expected, float Absolute, float Relative);

    internal static List<Case> Read()
    {
        var folder = Path.Combine(AppContext.BaseDirectory, "Formulas");
        var tolerances = new Dictionary<string, int>();
        var fixedInputs = new Dictionary<string, float>();
        var name = "";
        foreach (var line in File.ReadLines(Path.Combine(folder, "Formulas.lsl")))
        {
            if (Regex.Match(line, @"^// operation (\w+): node ") is { Success: true } operation) name = operation.Groups[1].Value;
            if (Regex.Match(line, @"^// tolerance: (\d+)$") is { Success: true } steps) tolerances.Add(name, int.Parse(steps.Groups[1].Value, CultureInfo.InvariantCulture));
            // An input that the GPU instruction does not have: only the cases with the number that the GPU takes for it. It stands last.
            if (Regex.Match(line, @"^// packet: .+ = ([\d.]+)$") is { Success: true } without) fixedInputs.Add(name, float.Parse(without.Groups[1].Value, CultureInfo.InvariantCulture));
        }
        var cases = new List<Case>();
        var lines = File.ReadLines(Path.Combine(folder, "FormulaReference.txt")).Where(line => line.Length > 0 && line[0] != '#')
            .Select(line => line.Split(' ')).GroupBy(words => words[0]);
        foreach (var group in lines)
        {
            // An error on the CPU is 0 on the graphics card. After ~ stands the size of a sum's terms; where they are too large for a float, a card
            // that rounds once less may still have a result.
            var values = group.Select(words => (Words: words, At: System.Array.IndexOf(words, "=")))
                .Select(line => (Inputs: line.Words[1..line.At].Select(Number).ToArray(), Result: line.Words[line.At + 1].Length == 8 ? Number(line.Words[line.At + 1]) : 0,
                    Terms: line.Words.Length > line.At + 3 ? Number(line.Words[line.At + 3]) : 0))
                .Where(value => float.IsFinite(value.Terms) && value.Inputs.All(input => float.IsFinite(input) && (input == 0 || float.IsNormal(input)))).ToArray();
            if (fixedInputs.TryGetValue(group.Key, out var only))
                values = [.. values.Where(value => value.Inputs[^1] == only).Select(value => value with { Inputs = value.Inputs[..^1] })];
            // A float step is at most 2^-23 of the number.
            var relative = tolerances[group.Key] * MathF.Pow(2, -23);
            // One input: four values a particle. More: one value a particle (the math probe holds 256). Of three inputs the last of the record, which are the
            // chosen edges; of two some from everywhere.
            if (values[0].Inputs.Length == 1)
                cases.AddRange(values.Chunk(4).Select(four => new Case(group.Key.ToLowerInvariant(),
                    [.. Enumerable.Range(0, 4).Select(lane => four[Math.Min(lane, four.Length - 1)].Inputs[0])],
                    [.. Enumerable.Range(0, 4).Select(lane => four[Math.Min(lane, four.Length - 1)].Result)], SmallestNormal, relative)));
            else
                cases.AddRange((values[0].Inputs.Length == 2 ? values.Where((_, index) => index % (values.Length / 100) == 0) : values.TakeLast(250)).Select(value =>
                    new Case(group.Key.ToLowerInvariant() + "Edges", [.. value.Inputs, .. new float[3 - value.Inputs.Length]], [value.Result],
                        SmallestNormal + relative * value.Terms, relative)));
        }
        return cases;
    }

    private static float Number(string bits) => BitConverter.UInt32BitsToSingle(uint.Parse(bits, NumberStyles.HexNumber, CultureInfo.InvariantCulture));
}
