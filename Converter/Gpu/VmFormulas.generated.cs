// Generated from Core/Shared/Vm/Formulas.lsl by Tools/Write-VmFormulas.py. DO NOT EDIT.
namespace LiberaFx.Converter.Gpu;

public static partial class VmFormulas
{
    private static (string Name, string[] Inputs, string Text, Step[] Steps)[] Formulas =>
    [
        ("Floor", ["x", "size"], "floor(x / size) * size",
            [new(GpuOp.Div, 0, [0, 1]), new(GpuOp.Floor, 0, [2]), new(GpuOp.Mul, 0, [3, 1])]),
        ("Remap", ["x", "low", "high", "toLow", "toHigh"], "toLow + (x - low) / (high - low) * (toHigh - toLow)",
            [new(GpuOp.Sub, 0, [0, 1]), new(GpuOp.Sub, 0, [2, 1]), new(GpuOp.Div, 0, [5, 6]), new(GpuOp.Sub, 0, [4, 3]), new(GpuOp.Mul, 0, [7, 8]), new(GpuOp.Add, 0, [3, 9])]),
        ("InverseLerp", ["x", "low", "high"], "(x - low) / (high - low)",
            [new(GpuOp.Sub, 0, [0, 1]), new(GpuOp.Sub, 0, [2, 1]), new(GpuOp.Div, 0, [3, 4])]),
        ("Step", ["x", "edge"], "select(lessthan(x, edge), 0.0, 1.0)",
            [new(GpuOp.LessThan, 0, [0, 1]), new(GpuOp.Constant, 0.0, []), new(GpuOp.Constant, 1.0, []), new(GpuOp.Select, 0, [2, 3, 4])]),
        ("Truncate", ["x"], "select(greaterthan(x, 0.0), floor(x), ceil(x))",
            [new(GpuOp.Constant, 0.0, []), new(GpuOp.GreaterThan, 0, [0, 1]), new(GpuOp.Floor, 0, [0]), new(GpuOp.Ceil, 0, [0]), new(GpuOp.Select, 0, [2, 3, 4])]),
        ("Mad", ["x", "y", "z"], "x * y + z",
            [new(GpuOp.Mul, 0, [0, 1]), new(GpuOp.Add, 0, [3, 2])]),
        ("DegToRad", ["x"], "x * 0.0174532924",
            [new(GpuOp.Constant, 0.0174532924, []), new(GpuOp.Mul, 0, [0, 1])]),
        ("RadToDeg", ["x"], "x * 57.2957764",
            [new(GpuOp.Constant, 57.2957764, []), new(GpuOp.Mul, 0, [0, 1])]),
        ("Tan", ["x"], "(sin(x) / cos(x))",
            [new(GpuOp.Sin, 0, [0]), new(GpuOp.Cos, 0, [0]), new(GpuOp.Div, 0, [1, 2])]),
        ("Exp2", ["x"], "pow(2.0, x)",
            [new(GpuOp.Constant, 2.0, []), new(GpuOp.Pow, 0, [1, 0])]),
        ("Log10", ["x"], "(log(x) * 0.4342944819032518)",
            [new(GpuOp.Log, 0, [0]), new(GpuOp.Constant, 0.4342944819032518, []), new(GpuOp.Mul, 0, [1, 2])]),
    ];
}
