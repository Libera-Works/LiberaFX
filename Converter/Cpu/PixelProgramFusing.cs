namespace LiberaFx.Converter.Cpu;

/// <summary>
/// Makes fewer steps of the same picture (docs/design/procedural-textures-2.md section 4). <see cref="Simplify"/> and
/// <see cref="Fuse"/> never change a bit of the result, for any value of a wire. <see cref="Reorder"/> changes the last bits,
/// so only a picture that does not fit in the registers uses it.
/// </summary>
internal static class PixelProgramFusing
{
    /// <summary>The largest number a register can hold.</summary>
    private const float Largest = 65504;
    private const int None = PixelProgramValues.None;

    /// <summary>In which order the parts of a long sum or product are taken.</summary>
    internal enum Chain { MostRegistersFirst, FirstMadeFirst }

    // ---- What is known of operands

    private static PixelRow? Fixed(PixelProgramValues values, int operand) =>
        operand < 0 && values.Blocks[-1 - operand] is { Wires.Length: 0, Links.Length: 0, Rows: [var row, ..] } ? row : null;

    private static bool AllLanes(PixelRow? row, Func<float, bool> rule) => row is { } lanes && rule(lanes.X) && rule(lanes.Y) && rule(lanes.Z) && rule(lanes.W);
    private static bool Is(PixelRow? row, float number) => AllLanes(row, lane => lane == number);

    /// <summary>
    /// The result of a step or a constant in its range. An inner operation may only read these: a wire can write any number, and the
    /// UV is not limited either, so their products may not be finite, and a separate step makes 0 of that.
    /// </summary>
    private static bool Limited(PixelProgramValues values, int operand) =>
        operand is > PixelProgramValues.Uv and not None || AllLanes(Fixed(values, operand), lane => MathF.Abs(lane) <= Largest);

    /// <summary>What the shader writes to a register: 0 in all lanes if one of them is not finite.</summary>
    private static PixelRow Limit(PixelRow row) => AllLanes(row, float.IsFinite)
        ? new(Math.Clamp(row.X, -Largest, Largest), Math.Clamp(row.Y, -Largest, Largest), Math.Clamp(row.Z, -Largest, Largest), Math.Clamp(row.W, -Largest, Largest)) : default;

    /// <summary>Which values surely are from 0 to 1. Only what rounding cannot push over the edge counts.</summary>
    private static bool FromZeroToOne(PixelProgramValues values, List<bool> known, int operand) => operand is >= 0 and not None ? known[operand]
        : AllLanes(Fixed(values, operand), lane => lane is >= 0 and <= 1);

    private static bool FromZeroToOne(PixelProgramValues values, List<bool> known, in PixelProgramValues.Value step)
    {
        bool Input(int operand) => FromZeroToOne(values, known, operand);
        return step.Saturate || step.Kind switch
        {
            PixelStepKind.Saturate or PixelStepKind.Checker or PixelStepKind.DepthFade or PixelStepKind.CameraFade or PixelStepKind.Fresnel or PixelStepKind.Edge or PixelStepKind.Less => true,
            PixelStepKind.Noise => step.Variant is < 4 or > 7, // the cells also give places
            PixelStepKind.Multiply or PixelStepKind.Min or PixelStepKind.Max => Input(step.A) && Input(step.B),
            PixelStepKind.Subtract => Is(Fixed(values, step.A), 1) && Input(step.B),
            _ => false
        };
    }

    /// <summary>Which steps give 0 or 1 and nothing between, in every lane.</summary>
    private static bool ZeroOrOne(in PixelProgramValues.Value step) => step.Kind is PixelStepKind.Less or PixelStepKind.Checker;

    private static int[] Reads(PixelProgramValues values, int output)
    {
        var reads = new int[values.Values.Count];
        if (output >= 0) reads[output] = 1;
        for (var value = Math.Max(output, 0); value > 0; --value)
        {
            if (reads[value] == 0) continue;
            for (var input = 0; input < 4; ++input)
                if (values.Values[value].Input(input) is >= 0 and not None and var source) ++reads[source];
        }
        return reads;
    }

    /// <summary>Writes the values that the output needs again, each with its operands in the new list.</summary>
    private static (PixelProgramValues Values, int Output) Rewrite(PixelProgramValues old, int output, int[] reads,
        Func<PixelProgramValues, int, PixelProgramValues.Value, Func<int, int>, int> write)
    {
        var made = new PixelProgramValues(old);
        var map = new int[old.Values.Count];
        int Map(int operand) => operand is > 0 and not None ? map[operand] : operand;
        for (var value = 1; value <= output; ++value)
        {
            if (reads[value] == 0) continue;
            var step = old.Values[value];
            map[value] = write(made, value, step with { A = Map(step.A), B = Map(step.B), C = Map(step.C), D = Map(step.D) }, Map);
        }
        return (made, Map(output));
    }

    // ---- Steps that change nothing

    /// <summary>Leaves out steps whose result is already there (x + 0, x * 1, a Saturate of a noise), and computes constants.</summary>
    public static (PixelProgramValues Values, int Output) Simplify(PixelProgramValues old, int output)
    {
        var known = new List<bool> { false };
        return Rewrite(old, output, Reads(old, output), (made, value, step, _) =>
        {
            if (Known(made, known, step) is { } operand) return operand;
            var (result, added) = made.Step(old.Owners[value], step);
            if (added) known.Add(FromZeroToOne(made, known, step));
            return result;
        });
    }

    // The operand that has the step's result.
    private static int? Known(PixelProgramValues values, List<bool> known, in PixelProgramValues.Value step)
    {
        // Only a step's own result is sure to be within the range that this step would limit it to.
        static bool Made(int operand) => operand is > PixelProgramValues.Uv and not None;
        var (a, b, c) = (Fixed(values, step.A), Fixed(values, step.B), Fixed(values, step.C));
        switch (step.Kind)
        {
            case PixelStepKind.Add when Is(a, 0) && Made(step.B): return step.B;
            case PixelStepKind.Add or PixelStepKind.Subtract when Is(b, 0) && Made(step.A): return step.A;
            case PixelStepKind.Multiply when Is(a, 1) && Made(step.B): return step.B;
            case PixelStepKind.Multiply when Is(b, 1) && Made(step.A): return step.A;
            // 1 - (1 - x), as a Step that is inverted: exact only for an x of 0 or 1.
            case PixelStepKind.Subtract when Is(a, 1) && Made(step.B) && values.Values[step.B] is { Kind: PixelStepKind.Subtract } inner &&
                Is(Fixed(values, inner.A), 1) && Made(inner.B) && ZeroOrOne(values.Values[inner.B]): return inner.B;
            case PixelStepKind.Subtract when step.A == step.B:
            case PixelStepKind.Multiply when Is(a, 0) || Is(b, 0): return PixelProgramValues.Constant(values.Rows([default]));
            case PixelStepKind.Min or PixelStepKind.Max when step.A == step.B && Made(step.A): return step.A;
            // Not where A is B: a * (1 - t) + a * t may differ from a in its last bit (#395).
            case PixelStepKind.Lerp when Made(step.A) && Is(c, 0) && Limited(values, step.B): return step.A;
            case PixelStepKind.Saturate when Made(step.A) && FromZeroToOne(values, known, step.A): return step.A;
        }
        var kind = step.Kind;
        float Lane(int lane)
        {
            var (x, y, z) = (a?[lane] ?? 0, b?[lane] ?? 0, c?[lane] ?? 0);
            return kind switch
            {
                PixelStepKind.Add => x + y, PixelStepKind.Subtract => x - y, PixelStepKind.Multiply => x * y,
                PixelStepKind.Min => y < x ? y : x, PixelStepKind.Max => x < y ? y : x, PixelStepKind.Clamp => Math.Min(Math.Max(x, y), z),
                _ => Math.Clamp(x, 0, 1)
            };
        }
        var inputs = kind switch
        {
            PixelStepKind.Add or PixelStepKind.Subtract or PixelStepKind.Multiply or PixelStepKind.Min or PixelStepKind.Max => a is not null && b is not null,
            PixelStepKind.Clamp => a is not null && b is not null && c is not null,
            PixelStepKind.Saturate => a is not null,
            _ => false
        };
        return inputs ? PixelProgramValues.Constant(values.Rows([Limit(new(Lane(0), Lane(1), Lane(2), Lane(3)))])) : null;
    }

    // ---- Several steps in one

    /// <summary>Takes a step that only one other step reads into that step, where an operation for both exists.</summary>
    public static (PixelProgramValues Values, int Output) Fuse(PixelProgramValues old, int output)
    {
        var reads = Reads(old, output);
        return Rewrite(old, output, reads, (made, value, step, map) =>
        {
            var before = old.Values[value];
            var taken = new List<int>();
            var result = Together(made, step, Taken, taken);
            return made.Step([.. taken.SelectMany(source => made.Owners[source]).Concat(old.Owners[value]).Distinct()], result ?? step).Value;

            // The step that makes an input, if nothing else reads it and nothing limits it to 0..1.
            PixelProgramValues.Value? Taken(int input) => before.Input(input) is > 0 and not None and var source && reads[source] == 1 && map(source) > 0 &&
                made.Values[map(source)] is { Saturate: false } maker ? maker : null;
        });
    }

    private static PixelProgramValues.Value? Together(PixelProgramValues values, PixelProgramValues.Value step, Func<int, PixelProgramValues.Value?> maker, List<int> taken)
    {
        bool Inner(params int[] operands) => operands.All(operand => Limited(values, operand));
        PixelProgramValues.Value? Take(int input, PixelProgramValues.Value result) { taken.Add(step.Input(input)); return result; }
        PixelProgramValues.Value Of(PixelStepKind kind, int a, int b, int c = None, int d = None) => new(kind, a, b, c, d, -1, 0);
        int Negative(PixelRow row) => PixelProgramValues.Constant(values.Rows([new(-row.X, -row.Y, -row.Z, -row.W)]));

        switch (step.Kind)
        {
            case PixelStepKind.Saturate:
                return maker(0) is { } any ? Take(0, any with { Saturate = true }) : null;
            case PixelStepKind.Power:
                return maker(0) is { Kind: PixelStepKind.Max } most && most.A is > 0 and not None && Is(Fixed(values, most.B), 1e-6f)
                    ? Take(0, Of(PixelStepKind.PowerPositive, most.A, step.B)) : null;
            case PixelStepKind.Subtract:
                if (Fixed(values, step.B) is { } less && maker(0) is { Kind: PixelStepKind.Multiply } from && Inner(from.A, from.B))
                    return Take(0, Of(PixelStepKind.MultiplyAdd, from.A, from.B, Negative(less)));
                if (maker(1) is { Kind: PixelStepKind.Multiply } away && Inner(away.A, away.B))
                {
                    if (Fixed(values, away.B) is { } right) return Take(1, Of(PixelStepKind.MultiplyAdd, away.A, Negative(right), step.A));
                    if (Fixed(values, away.A) is { } left) return Take(1, Of(PixelStepKind.MultiplyAdd, away.B, Negative(left), step.A));
                }
                return null;
            case PixelStepKind.Add or PixelStepKind.Multiply or PixelStepKind.Max:
                for (var input = 0; input < 2; ++input)
                {
                    if (maker(input) is not { } inner) continue;
                    var other = input == 0 ? step.B : step.A;
                    switch (step.Kind, inner.Kind)
                    {
                        case (PixelStepKind.Add, PixelStepKind.Multiply) when Inner(inner.A, inner.B):
                            return Take(input, Of(PixelStepKind.MultiplyAdd, inner.A, inner.B, other));
                        case (PixelStepKind.Multiply, PixelStepKind.Subtract) when Inner(inner.A, inner.B):
                            return Take(input, Of(PixelStepKind.MultiplyDifference, other, inner.A, inner.B));
                        case (PixelStepKind.Add, PixelStepKind.Add) when Inner(inner.A, inner.B):
                            return Take(input, Of(PixelStepKind.Sum, inner.A, inner.B, other));
                        case (PixelStepKind.Add, PixelStepKind.Sum) when inner.D == None && Inner(inner.C):
                            return Take(input, inner with { D = other });
                        case (PixelStepKind.Multiply, PixelStepKind.Multiply) when Inner(inner.A, inner.B):
                            return Take(input, Of(PixelStepKind.Product3, inner.A, inner.B, other));
                        case (PixelStepKind.Multiply, PixelStepKind.Product3) when Inner(inner.C):
                            return Take(input, inner with { Kind = PixelStepKind.Product4, D = other });
                        case (PixelStepKind.Max, PixelStepKind.Max) when Inner(inner.A, inner.B):
                            return Take(input, Of(PixelStepKind.Maximum, inner.A, inner.B, other, other));
                        case (PixelStepKind.Max, PixelStepKind.Maximum) when inner.C == inner.D && Inner(inner.C):
                            return Take(input, inner with { D = other });
                    }
                }
                return null;
            default: return null;
        }
    }

    // ---- Long sums and products in another order

    /// <summary>
    /// Takes the parts of each sum, product, minimum and maximum one after the other, so that only one running result waits. Sums and
    /// products only where no order can leave the range of a register.
    /// </summary>
    public static (PixelProgramValues Values, int Output) Reorder(PixelProgramValues old, int output, Chain chain)
    {
        var reads = Reads(old, output);
        var bounds = Bounds(old, output);
        var need = PixelProgramRegisters.Needs(old.Values, Math.Max(output, 0));
        var within = new bool[old.Values.Count];
        var parts = new Dictionary<int, (List<int> List, Guid[] Owners)>();
        for (var value = output; value > 0; --value)
        {
            if (reads[value] == 0 || within[value] || !Joins(old.Values[value], out var kind)) continue;
            var (found, open, links) = (new List<int>(), new Stack<int>([value]), new List<int>());
            while (open.Count > 0)
            {
                var part = open.Pop();
                if (part != value && !(part is > 0 and not None && reads[part] == 1 && Joins(old.Values[part], out var same) && same == kind)) { found.Add(part); continue; }
                if (part != value) links.Add(part);
                open.Push(old.Values[part].B);
                open.Push(old.Values[part].A);
            }
            if (found.Count < 3 || !found.All(part => Limited(old, part)) || !Stays(kind, found)) continue;
            foreach (var link in links) within[link] = true;
            // OrderBy keeps the order of equal ones, so one graph always gives one program.
            parts[value] = ([.. chain == Chain.MostRegistersFirst ? found.OrderByDescending(part => part < 0 ? 0 : need[part]) : found.OrderBy(part => part < 0 ? int.MaxValue : part)],
                [.. links.Append(value).SelectMany(link => old.Owners[link]).Distinct()]);
        }
        return Rewrite(old, output, reads, (made, value, step, map) =>
        {
            if (within[value]) return PixelProgramValues.Uv; // nobody asks
            if (!parts.TryGetValue(value, out var part)) return made.Step(old.Owners[value], step).Value;
            var result = map(part.List[0]);
            foreach (var next in part.List.Skip(1)) result = made.Step(part.Owners, new(step.Kind, result, map(next), None, None, -1, 0)).Value;
            return result;
        });

        static bool Joins(in PixelProgramValues.Value step, out PixelStepKind kind) =>
            (kind = step.Kind) is PixelStepKind.Add or PixelStepKind.Multiply or PixelStepKind.Min or PixelStepKind.Max && !step.Saturate;
        bool Stays(PixelStepKind kind, List<int> found) => kind switch
        {
            PixelStepKind.Add => found.Sum(part => (double)Bound(old, bounds, part)) <= Largest,
            PixelStepKind.Multiply => found.Aggregate(1.0, (all, part) => all * Math.Max(1, Bound(old, bounds, part))) <= Largest,
            _ => true
        };
    }

    private static float Bound(PixelProgramValues values, float[] bounds, int operand) => operand is >= 0 and not None ? bounds[operand]
        : Fixed(values, operand) is { } row ? Math.Max(Math.Max(MathF.Abs(row.X), MathF.Abs(row.Y)), Math.Max(MathF.Abs(row.Z), MathF.Abs(row.W))) : float.PositiveInfinity;

    // How far from 0 each value can be, a little too large rather than too small.
    private static float[] Bounds(PixelProgramValues values, int output)
    {
        var bounds = new float[values.Values.Count];
        bounds[PixelProgramValues.Uv] = float.PositiveInfinity;
        for (var value = 1; value <= output; ++value)
        {
            var step = values.Values[value];
            float Of(int operand) => Bound(values, bounds, operand);
            var bound = step.Saturate ? 1 : step.Kind switch
            {
                PixelStepKind.Noise when step.Variant is < 4 or > 7 => 1,
                PixelStepKind.Saturate or PixelStepKind.Smoothstep or PixelStepKind.Stripes or PixelStepKind.Checker or PixelStepKind.Ring or
                    PixelStepKind.DepthFade or PixelStepKind.CameraFade or PixelStepKind.Fresnel or PixelStepKind.SurfaceNormal or PixelStepKind.BendNormal or PixelStepKind.Edge => 1,
                PixelStepKind.Add or PixelStepKind.Subtract => Of(step.A) + Of(step.B),
                PixelStepKind.Multiply => Of(step.A) * Of(step.B),
                PixelStepKind.Min or PixelStepKind.Max => Math.Max(Of(step.A), Of(step.B)),
                PixelStepKind.Lerp when AllLanes(Fixed(values, step.C), lane => lane is >= 0 and <= 1) => Of(step.A) + Of(step.B),
                PixelStepKind.Swizzle => Of(step.A),
                PixelStepKind.AlphaMask => Of(step.A) * Math.Max(1, Of(step.B)),
                PixelStepKind.Compose => Math.Max(Math.Max(Of(step.A), Of(step.B)), Math.Max(Of(step.C), Of(step.D))),
                PixelStepKind.Curve => Curve(step.Table),
                _ => Largest
            } * 1.0001f;
            bounds[value] = bound <= Largest ? bound : Largest; // also what is not a number
        }
        return bounds;

        float Curve(int table)
        {
            var form = values.Blocks[table];
            if (form.Links is not [{ Block: var levels }]) return Largest;
            var most = values.Blocks[levels].Rows.Max(row => Enumerable.Range(0, 4).Max(lane => row[lane] >= PixelProgram.CurveHolds ? row[lane] - PixelProgram.CurveHolds : row[lane]));
            // A level times 256 parts of the way to the next one.
            return MathF.Abs(form.Rows[0].W) + most * 256 * MathF.Abs(form.Rows[0].Z);
        }
    }
}
