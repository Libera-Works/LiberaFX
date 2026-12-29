using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// What a picture knows about its own steps, for the shared passes (docs/design/effect-ir.md, section 2.3). They never change a bit of the result, for any value of a wire, and
/// no step takes over the work of another node: every one that is left does what its node asked for, with the inputs that it asked for.
/// </summary>
internal static class PixelIrPasses
{
    /// <summary>The largest number a register can hold.</summary>
    private const float Largest = 65504;

    // ---- What is known of operands

    private static bool AllLanes(PixelRow? row, Func<float, bool> rule) => row is { } lanes && rule(lanes.X) && rule(lanes.Y) && rule(lanes.Z) && rule(lanes.W);
    private static bool Is(PixelRow? row, float number) => AllLanes(row, lane => lane == number);
    /// <summary>0 in every bit, not -0.</summary>
    private static bool IsZero(PixelRow? row) => row?.Bits is [0, 0, 0, 0];

    /// <summary>The result of a step or a constant in its range: a wire can write any number, and the UV is not limited either.</summary>
    private static bool Limited(IrInstruction operand) => operand.IsStep || AllLanes(operand.Row, lane => MathF.Abs(lane) <= Largest);

    /// <summary>What the shader writes to a register: 0 in all lanes if one of them is not finite.</summary>
    private static PixelRow Limit(PixelRow row) => AllLanes(row, float.IsFinite)
        ? new(Math.Clamp(row.X, -Largest, Largest), Math.Clamp(row.Y, -Largest, Largest), Math.Clamp(row.Z, -Largest, Largest), Math.Clamp(row.W, -Largest, Largest)) : default;

    /// <summary>Whether a value surely is from 0 to 1. Only what rounding cannot push over the edge counts. <paramref name="known"/> has the answers for the steps before it.</summary>
    private static bool FromZeroToOne(HashSet<IrInstruction> known, IrInstruction value) => known.Contains(value) || AllLanes(value.Row, lane => lane is >= 0 and <= 1);

    private static bool FromZeroToOne(HashSet<IrInstruction> known, in PixelCall step)
    {
        bool Input(IrInstruction? operand) => FromZeroToOne(known, operand!);
        return step.Kind switch
        {
            PixelStepKind.Saturate or PixelStepKind.Checker or PixelStepKind.DepthFade or PixelStepKind.CameraFade or PixelStepKind.Fresnel or PixelStepKind.Edge or PixelStepKind.Less => true,
            PixelStepKind.Noise => step.Variant is < 4 or > 7, // the cells also give places
            PixelStepKind.Multiply or PixelStepKind.Min or PixelStepKind.Max => Input(step.A) && Input(step.B),
            PixelStepKind.Subtract => Is(step.A!.Row, 1) && Input(step.B),
            _ => false
        };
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
                PixelStepKind.Multiply when IsZero(a.Row) => a,
                PixelStepKind.Multiply when IsZero(b.Row) => b,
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
}
