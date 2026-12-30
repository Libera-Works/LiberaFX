using System.Globalization;
using System.Text.RegularExpressions;

/// <summary>#395: the recorded results of the shared formulas (Core/tests/Vm/FormulaReference.txt, the CPU VM's own bits) as cases
/// that the three engines run on the graphics card, with the tolerance that Core/Shared/Vm/Formulas.lsl states for the operation.
/// Left out: what JSON has no number for (infinite, not a number), and denormal inputs, which a graphics card may take for 0.</summary>
internal static class FormulaReferenceCases
{
    // A result below the smallest normal number may be 0 on the graphics card.
    private const float SmallestNormal = 1.17549435e-38f;

    // A graphics card may divide by multiplying with 1 / x, and above this that is too small for it: the vectors are divided by their largest lane.
    private const float LargestDivisor = 8.0e37f;

    /// <summary>One case: the kernel of the math probe, what its particle holds and what the attribute Output has to be then.</summary>
    internal sealed record Case(string Kernel, float[] Position, float[] Velocity, float[] Color, string Output, float[] Expected, float Absolute, float Relative);

    internal static List<Case> Read()
    {
        var folder = Path.Combine(AppContext.BaseDirectory, "Formulas");
        var tolerances = new Dictionary<string, int>();
        var fixedInputs = new Dictionary<string, float>();
        HashSet<string> formulas = [], onlyCpu = [], ownRule = [];
        var name = "";
        foreach (var line in File.ReadLines(Path.Combine(folder, "Formulas.lsl")))
        {
            if (Regex.Match(line, @"^// operation (\w+): (?:no node$|table operation$|nodes? )") is { Success: true } operation) name = operation.Groups[1].Value;
            if (Regex.Match(line, @"^// tolerance: (\d+)$") is { Success: true } steps) tolerances.Add(name, int.Parse(steps.Groups[1].Value, CultureInfo.InvariantCulture));
            if (line == "// gpu: formula") formulas.Add(name);
            if (line == "// gpu: none") onlyCpu.Add(name);
            if (line == "// rule: own") ownRule.Add(name);
            // An input that the GPU instruction does not have: only the cases with the number that the GPU takes for it. It stands last.
            if (Regex.Match(line, @"^// packet: .+ = ([\d.]+)$") is { Success: true } without) fixedInputs.Add(name, float.Parse(without.Groups[1].Value, CultureInfo.InvariantCulture));
        }
        var cases = new List<Case>();
        var lines = File.ReadLines(Path.Combine(folder, "FormulaReference.txt")).Where(line => line.Length > 0 && line[0] != '#')
            .Select(line => line.Split(' ')).GroupBy(words => words[0]);
        foreach (var group in lines)
        {
            if (onlyCpu.Contains(group.Key)) continue;
            // An error on the CPU is 0 on the graphics card. After ~ stands the size of a sum's terms; where they are too large for a float, a card
            // that rounds once less may still have a result.
            var values = group.Select(words => (Words: words, At: System.Array.IndexOf(words, "=")))
                .Where(line => !ownRule.Contains(group.Key) || line.Words[line.At + 1].Length == 8) // only Div gives 0 for an error of the CPU
                .Select(line => (Inputs: line.Words[1..line.At].Select(Number).ToArray(), Results: line.Words[(line.At + 1)..].TakeWhile(word => word != "~").Select(word => word.Length == 8 ? Number(word) : 0).ToArray(),
                    Terms: line.Words[^2] == "~" ? Number(line.Words[^1]) : 0))
                .Where(value => float.IsFinite(value.Terms) && value.Inputs.All(input => float.IsFinite(input) && (input == 0 || float.IsNormal(input)))).ToArray();
            var lanes = values.Max(value => value.Results.Length);
            values = [.. values.Select(value => value with { Results = [.. value.Results, .. new float[lanes - value.Results.Length]] })];
            if (fixedInputs.TryGetValue(group.Key, out var only))
                values = [.. values.Where(value => value.Inputs[^1] == only).Select(value => value with { Inputs = value.Inputs[..^1] })];
            // The converter's instructions give 0 for a difference that is too large for a float, and a card may divide by multiplying.
            if (formulas.Contains(group.Key) || group.Key == "Remap")
                values = [.. values.Where(value => value.Inputs.All(input => MathF.Abs(input) <= LargestDivisor / 2))];
            if (group.Key == "Div") values = [.. values.Where(value => MathF.Abs(value.Inputs[1]) <= LargestDivisor)];
            // A float step is at most 2^-23 of the number.
            var relative = tolerances[group.Key] * MathF.Pow(2, -23);
            // So near to the largest float the card's own result may be infinite, and then it gives 0.
            if (relative > 0) values = [.. values.Where(value => value.Results.All(result => MathF.Abs(result) <= float.MaxValue * (1 - relative)))];
            var kernel = group.Key.ToLowerInvariant();
            var count = values[0].Inputs.Length;
            float[] none = new float[3], noColor = new float[4];
            float Absolute(float terms) => SmallestNormal + relative * terms;
            // One number: four values a particle. More: one value a particle (the math probe holds 256). Of three numbers the last of the record, which are
            // the chosen edges; of two some from everywhere. Vectors: the pairs of the chosen vectors are more than that, so some from everywhere too.
            if (count == 1 && !formulas.Contains(group.Key))
                // Of an angle beyond 65536 the terms leave only the range, -1 to 1. The four of a particle have one tolerance, so such angles are among themselves.
                foreach (var alike in values.GroupBy(value => kernel is "sin" or "cos" && value.Terms > 1))
                    cases.AddRange(alike.Chunk(4).Select(four => new Case(kernel, none, none,
                        [.. Enumerable.Range(0, 4).Select(lane => four[Math.Min(lane, four.Length - 1)].Inputs[0])], "Color",
                        [.. Enumerable.Range(0, 4).Select(lane => alike.Key ? 0 : four[Math.Min(lane, four.Length - 1)].Results[0])],
                        alike.Key ? 1 + relative : Absolute(four.Max(value => value.Terms)), relative)));
            else if (count is 1 or 2 or 3 or 5)
                cases.AddRange((count == 3 ? values.TakeLast(250) : Spread(values)).Select(value => new Case(kernel + "Edges",
                    [.. value.Inputs.Take(3), .. new float[Math.Max(0, 3 - count)]], count == 5 ? [value.Inputs[3], value.Inputs[4], 0] : none, noColor, "Rotation", value.Results, Absolute(value.Terms), relative)));
            else
                cases.AddRange(Spread([.. values.Where(value => value.Inputs.All(input => MathF.Abs(input) <= LargestDivisor))]).Select(value => count switch
                {
                    // Cross; Dot; Length and Normalize.
                    6 => new Case(kernel + "Edges", value.Inputs[..3], value.Inputs[3..], noColor, "Position", value.Results, Absolute(value.Terms), relative),
                    8 => new Case(kernel + "Edges", value.Inputs[4..7], [value.Inputs[7], 0, 0], value.Inputs[..4], "Rotation", value.Results, Absolute(value.Terms), relative),
                    _ => new Case(kernel + "Edges", none, none, value.Inputs, value.Results.Length == 1 ? "Rotation" : "Color", value.Results, Absolute(value.Terms), relative)
                }));
        }
        return cases;
    }

    private static IEnumerable<T> Spread<T>(T[] values) => values.Where((_, index) => index % Math.Max(1, values.Length / 100) == 0);
    private static float Number(string bits) => BitConverter.UInt32BitsToSingle(uint.Parse(bits, NumberStyles.HexNumber, CultureInfo.InvariantCulture));
}
