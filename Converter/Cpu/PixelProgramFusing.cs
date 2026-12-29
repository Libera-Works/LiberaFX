using LiberaFx.Converter.Ir;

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

    /// <summary>In which order the parts of a long sum or product are taken.</summary>
    internal enum Chain { MostRegistersFirst, FirstMadeFirst }

    // ---- What is known of operands

    private static bool AllLanes(PixelRow? row, Func<float, bool> rule) => row is { } lanes && rule(lanes.X) && rule(lanes.Y) && rule(lanes.Z) && rule(lanes.W);
    private static bool Is(PixelRow? row, float number) => AllLanes(row, lane => lane == number);

    /// <summary>
    /// The result of a step or a constant in its range. An inner operation may only read these: a wire can write any number, and the
    /// UV is not limited either, so their products may not be finite, and a separate step makes 0 of that.
    /// </summary>
    private static bool Limited(IrInstruction operand) => operand.IsStep || AllLanes(operand.Row, lane => MathF.Abs(lane) <= Largest);

    /// <summary>What the shader writes to a register: 0 in all lanes if one of them is not finite.</summary>
    private static PixelRow Limit(PixelRow row) => AllLanes(row, float.IsFinite)
        ? new(Math.Clamp(row.X, -Largest, Largest), Math.Clamp(row.Y, -Largest, Largest), Math.Clamp(row.Z, -Largest, Largest), Math.Clamp(row.W, -Largest, Largest)) : default;

    /// <summary>Whether a value surely is from 0 to 1. Only what rounding cannot push over the edge counts. <paramref name="known"/> has the answers for the steps before it.</summary>
    private static bool FromZeroToOne(HashSet<IrInstruction> known, IrInstruction value) => known.Contains(value) || AllLanes(value.Row, lane => lane is >= 0 and <= 1);

    private static bool FromZeroToOne(HashSet<IrInstruction> known, in PixelCall step)
    {
        bool Input(IrInstruction? operand) => FromZeroToOne(known, operand!);
        return step.Saturate || step.Kind switch
        {
            PixelStepKind.Saturate or PixelStepKind.Checker or PixelStepKind.DepthFade or PixelStepKind.CameraFade or PixelStepKind.Fresnel or PixelStepKind.Edge or PixelStepKind.Less => true,
            PixelStepKind.Noise => step.Variant is < 4 or > 7, // the cells also give places
            PixelStepKind.Multiply or PixelStepKind.Min or PixelStepKind.Max => Input(step.A) && Input(step.B),
            PixelStepKind.Subtract => Is(step.A!.Row, 1) && Input(step.B),
            _ => false
        };
    }

    /// <summary>Which steps give 0 or 1 and nothing between, in every lane.</summary>
    private static bool ZeroOrOne(IrInstruction step) => step.Kind is PixelStepKind.Less or PixelStepKind.Checker;

    /// <summary>How often the steps that the result needs read each value.</summary>
    private static Dictionary<IrInstruction, int> Reads(PixelIr picture)
    {
        var reads = new Dictionary<IrInstruction, int> { [picture.Result] = 1 };
        foreach (var step in PixelIr.Steps(picture.Program).Reverse())
            if (reads.ContainsKey(step))
                foreach (var input in step.Inputs) reads[input.Value] = reads.GetValueOrDefault(input.Value) + 1;
        return reads;
    }

    /// <summary>Writes the steps that the result needs again, each with its operands in the new program.</summary>
    private static PixelIr Rewrite(PixelIr old, Dictionary<IrInstruction, int> reads, Func<PixelIr, IrInstruction, PixelCall, Func<IrInstruction, IrInstruction>, IrInstruction> write)
    {
        var made = new PixelIr(old.Tables);
        var map = new Dictionary<IrInstruction, IrInstruction> { [old.Uv] = made.Uv };
        IrInstruction Map(IrInstruction operand) => map.TryGetValue(operand, out var known) ? known : map[operand] = made.Row(operand.Node, old.BlockOf(operand));
        IrInstruction? Input(IrInstruction? operand) => operand is null ? null : Map(operand);
        foreach (var step in PixelIr.Steps(old.Program))
        {
            if (!reads.ContainsKey(step)) continue;
            var call = step.Call;
            map[step] = write(made, step, call with { A = Input(call.A), B = Input(call.B), C = Input(call.C), D = Input(call.D) }, Map);
        }
        made.Finish(Map(old.Result));
        return made;
    }

    // ---- Steps that change nothing

    /// <summary>Leaves out steps whose result is already there (x + 0, x * 1, a Saturate of a noise), and computes constants.</summary>
    public static void Simplify(PixelIr picture)
    {
        var program = picture.Program;
        do IrPasses.FoldConstants(program, PixelIr.Constant, Calculate);
        while (IrPasses.PassOn(program, PassesOn(program)));
        IrPasses.ShareEqual(program);
        IrPasses.RemoveUnread(program);
    }

    // The operand that has the step's result.
    private static Func<IrInstruction, IrInstruction?> PassesOn(IrProgram program)
    {
        var known = new HashSet<IrInstruction>();
        // Asked in the order of the program, so what a step reads has its answer.
        foreach (var step in PixelIr.Steps(program))
            if (FromZeroToOne(known, step.Call)) known.Add(step);
        return item =>
        {
            var step = item.Call;
            var (a, b) = (step.A!, step.B!);
            // Only a step's own result is sure to be within the range that this step would limit it to.
            return step.Kind switch
            {
                PixelStepKind.Add when Is(a.Row, 0) && b.IsStep => b,
                PixelStepKind.Add or PixelStepKind.Subtract when Is(b.Row, 0) && a.IsStep => a,
                PixelStepKind.Multiply when Is(a.Row, 1) && b.IsStep => b,
                PixelStepKind.Multiply when Is(b.Row, 1) && a.IsStep => a,
                // Exactly +0: the other one may be anything, and what is not finite becomes 0.
                PixelStepKind.Multiply when a.Row == default(PixelRow) => a,
                PixelStepKind.Multiply when b.Row == default(PixelRow) => b,
                // 1 - (1 - x), as a Step that is inverted: exact only for an x of 0 or 1.
                PixelStepKind.Subtract when Is(a.Row, 1) && b.IsStep && b.Call is { Kind: PixelStepKind.Subtract, A: { } one, B: { IsStep: true } inner } && Is(one.Row, 1) && ZeroOrOne(inner) => inner,
                PixelStepKind.Min or PixelStepKind.Max when a == b && a.IsStep => a,
                // Not where A is B: a * (1 - t) + a * t may differ from a in its last bit (#395).
                PixelStepKind.Lerp when a.IsStep && Is(step.C!.Row, 0) && Limited(b) => a,
                PixelStepKind.Saturate when a.IsStep && FromZeroToOne(known, a) => a,
                _ => null
            };
        };
    }

    // The numbers of a step that only reads numbers, or null where the shader's exact bits are not known here.
    private static uint[]? Calculate(IrInstruction step)
    {
        float Lane(int lane)
        {
            float Of(int input) => step.Inputs[input].Value.Row!.Value[lane];
            return step.Kind switch
            {
                PixelStepKind.Add => Of(0) + Of(1), PixelStepKind.Subtract => Of(0) - Of(1), PixelStepKind.Multiply => Of(0) * Of(1),
                PixelStepKind.Min => Of(1) < Of(0) ? Of(1) : Of(0), PixelStepKind.Max => Of(0) < Of(1) ? Of(1) : Of(0), PixelStepKind.Clamp => Math.Min(Math.Max(Of(0), Of(1)), Of(2)),
                _ => Math.Clamp(Of(0), 0, 1)
            };
        }
        return step.IsStep && step.Kind is PixelStepKind.Add or PixelStepKind.Subtract or PixelStepKind.Multiply or PixelStepKind.Min or PixelStepKind.Max or PixelStepKind.Clamp or PixelStepKind.Saturate
            ? Limit(new(Lane(0), Lane(1), Lane(2), Lane(3))).Bits : null;
    }

    // ---- Several steps in one

    /// <summary>Takes a step that only one other step reads into that step, where an operation for both exists.</summary>
    public static PixelIr Fuse(PixelIr old)
    {
        var reads = Reads(old);
        return Rewrite(old, reads, (made, item, step, map) =>
        {
            var before = item.Call;
            var taken = new List<IrInstruction>();
            var result = Together(made, item.Node, step, Taken, taken);
            return made.Joined([.. taken.SelectMany(made.Makers).Concat(old.Makers(item)).Distinct()], result ?? step);

            // The step that makes an input, if nothing else reads it and nothing limits it to 0..1.
            PixelCall? Taken(int input) => before[input] is { IsStep: true } source && reads[source] == 1 && map(source) is { IsStep: true, Saturate: false } maker ? maker.Call : null;
        });
    }

    private static PixelCall? Together(PixelIr values, IrNode node, PixelCall step, Func<int, PixelCall?> maker, List<IrInstruction> taken)
    {
        static bool Inner(params IrInstruction?[] operands) => operands.All(operand => Limited(operand!));
        PixelCall? Take(int input, PixelCall result) { taken.Add(step[input]!); return result; }
        PixelCall Of(PixelStepKind kind, IrInstruction? a, IrInstruction? b, IrInstruction? c = null, IrInstruction? d = null) => new(kind, a, b, c, d);
        IrInstruction Negative(PixelRow row) => values.Row(node, values.Tables.Rows([new(-row.X, -row.Y, -row.Z, -row.W)]));

        switch (step.Kind)
        {
            case PixelStepKind.Saturate:
                return maker(0) is { } any ? Take(0, any with { Saturate = true }) : null;
            case PixelStepKind.Power:
                return maker(0) is { Kind: PixelStepKind.Max } most && most.A!.IsStep && Is(most.B!.Row, 1e-6f)
                    ? Take(0, Of(PixelStepKind.PowerPositive, most.A, step.B)) : null;
            case PixelStepKind.Subtract:
                if (step.B!.Row is { } less && maker(0) is { Kind: PixelStepKind.Multiply } from && Inner(from.A, from.B))
                    return Take(0, Of(PixelStepKind.MultiplyAdd, from.A, from.B, Negative(less)));
                if (maker(1) is { Kind: PixelStepKind.Multiply } away && Inner(away.A, away.B))
                {
                    if (away.B!.Row is { } right) return Take(1, Of(PixelStepKind.MultiplyAdd, away.A, Negative(right), step.A));
                    if (away.A!.Row is { } left) return Take(1, Of(PixelStepKind.MultiplyAdd, away.B, Negative(left), step.A));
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
                        case (PixelStepKind.Add, PixelStepKind.Sum) when inner.D is null && Inner(inner.C):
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
    public static PixelIr Reorder(PixelIr old, Chain chain)
    {
        var reads = Reads(old);
        var bounds = Bounds(old);
        var steps = new PixelSteps(old);
        var need = PixelProgramRegisters.Needs(steps);
        var within = new HashSet<IrInstruction>();
        var parts = new Dictionary<IrInstruction, (List<IrInstruction> List, IrNode[] Owners)>();
        foreach (var value in PixelIr.Steps(old.Program).Reverse())
        {
            if (!reads.ContainsKey(value) || within.Contains(value) || !Joins(value, out var kind)) continue;
            var (found, open, links) = (new List<IrInstruction>(), new Stack<IrInstruction>([value]), new List<IrInstruction>());
            while (open.Count > 0)
            {
                var part = open.Pop();
                if (part != value && !(part.IsStep && reads[part] == 1 && Joins(part, out var same) && same == kind)) { found.Add(part); continue; }
                if (part != value) links.Add(part);
                open.Push(part.Input(1)!);
                open.Push(part.Input(0)!);
            }
            if (found.Count < 3 || !found.All(Limited) || !Stays(kind, found)) continue;
            within.UnionWith(links);
            // OrderBy keeps the order of equal ones, so one graph always gives one program.
            parts[value] = ([.. chain == Chain.MostRegistersFirst ? found.OrderByDescending(part => part.IsStep ? need[steps.Number(part)] : 0) : found.OrderBy(part => part.IsStep ? steps.Number(part) : int.MaxValue)],
                [.. links.Append(value).SelectMany(old.Makers).Distinct()]);
        }
        return Rewrite(old, reads, (made, value, step, map) =>
        {
            if (within.Contains(value)) return made.Uv; // nobody asks
            if (!parts.TryGetValue(value, out var part)) return made.Joined(old.Makers(value), step);
            var result = map(part.List[0]);
            foreach (var next in part.List.Skip(1)) result = made.Joined(part.Owners, new(step.Kind, result, map(next)));
            return result;
        });

        static bool Joins(IrInstruction step, out PixelStepKind kind) =>
            (kind = step.Kind) is PixelStepKind.Add or PixelStepKind.Multiply or PixelStepKind.Min or PixelStepKind.Max && !step.Saturate;
        bool Stays(PixelStepKind kind, List<IrInstruction> found) => kind switch
        {
            PixelStepKind.Add => found.Sum(part => (double)Bound(bounds, part)) <= Largest,
            PixelStepKind.Multiply => found.Aggregate(1.0, (all, part) => all * Math.Max(1, Bound(bounds, part))) <= Largest,
            _ => true
        };
    }

    private static float Bound(Dictionary<IrInstruction, float> bounds, IrInstruction operand) => operand.IsStep ? bounds[operand]
        : operand.Row is { } row ? Math.Max(Math.Max(MathF.Abs(row.X), MathF.Abs(row.Y)), Math.Max(MathF.Abs(row.Z), MathF.Abs(row.W))) : float.PositiveInfinity;

    // How far from 0 each value can be, a little too large rather than too small.
    private static Dictionary<IrInstruction, float> Bounds(PixelIr picture)
    {
        var bounds = new Dictionary<IrInstruction, float>();
        foreach (var value in PixelIr.Steps(picture.Program))
        {
            var step = value.Call;
            float Of(IrInstruction? operand) => Bound(bounds, operand!);
            var bound = step.Saturate ? 1 : step.Kind switch
            {
                PixelStepKind.Noise when step.Variant is < 4 or > 7 => 1,
                PixelStepKind.Saturate or PixelStepKind.Smoothstep or PixelStepKind.Stripes or PixelStepKind.Checker or PixelStepKind.Ring or
                    PixelStepKind.DepthFade or PixelStepKind.CameraFade or PixelStepKind.Fresnel or PixelStepKind.SurfaceNormal or PixelStepKind.BendNormal or PixelStepKind.Edge => 1,
                PixelStepKind.Add or PixelStepKind.Subtract => Of(step.A) + Of(step.B),
                PixelStepKind.Multiply => Of(step.A) * Of(step.B),
                PixelStepKind.Min or PixelStepKind.Max => Math.Max(Of(step.A), Of(step.B)),
                PixelStepKind.Lerp when AllLanes(step.C!.Row, lane => lane is >= 0 and <= 1) => Of(step.A) + Of(step.B),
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
            var form = picture.Tables[table];
            if (form.Links is not [{ Block: var levels }]) return Largest;
            var most = picture.Tables[levels].Rows.Max(row => Enumerable.Range(0, 4).Max(lane => row[lane] >= PixelProgram.CurveHolds ? row[lane] - PixelProgram.CurveHolds : row[lane]));
            // A level times 256 parts of the way to the next one.
            return MathF.Abs(form.Rows[0].W) + most * 256 * MathF.Abs(form.Rows[0].Z);
        }
    }
}
