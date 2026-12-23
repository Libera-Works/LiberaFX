using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Assets;

// #207 Wave (docs/design/wave.md): a value that swings over time, as a locked standard Graph Group of ordinary nodes that does in every
// graph, also in the kernels of a GPU particle (#360).
public static partial class CpuParticleModuleLibrary
{
    public static readonly Guid WaveId = Guid.Parse("29000000-0000-4000-8000-00000000002a");
    /// <summary>The enum WaveShape (Editor/Assets/Enums/WaveShape.json): Sine, Triangle, Square, Saw.</summary>
    public static readonly Guid WaveShapeType = Guid.Parse("e9778c40-209b-4ce8-918d-35c000000160");

    private static GraphSnapshot CreateWave()
    {
        var b = new Builder("Wave");
        b.Block("Where in the wave", "Time × Frequency + Phase, in turns. The fraction comes first, so the shape loses nothing in a long effect.\n時間 × 周波数 + 位相を、周で数えます。先に小数部を取るので、長く再生しても形は崩れません。");
        var shape = b.Setting("Shape", WaveShapeType);
        var time = b.InputFloat("Time", 0d);
        b.Connect(b.Node("Time", "Time"), time, "value");
        var frequency = b.InputFloat("Frequency", 1d, setting: true);
        var phase = b.InputFloat("Phase", 0d, setting: true);
        var turns = b.Binary("Add", b.Binary("Multiply", time, frequency, "Time * Frequency"), phase, "Turns");
        var part = b.Unary("Fraction", turns, "Part of the Wave");

        b.Block("Sine", "sin(2π p)");
        var angle = b.Node("Multiply", "Angle", ("b", "float", 2 * Math.PI));
        b.Connect(part, angle, "a");
        var sine = b.Unary("FSin", angle, "Sine");

        b.Block("Triangle", "1 − 4 |fraction(turns + 1/4) − 1/2|");
        var shifted = b.Node("Add", "A Quarter Later", ("b", "float", 0.25));
        b.Connect(turns, shifted, "a");
        var centered = b.Node("Subtract", "From the Middle", ("b", "float", 0.5));
        b.Connect(b.Unary("Fraction", shifted, "Shifted Part"), centered, "a");
        var slope = b.Node("Multiply", "Slope", ("b", "float", 4d));
        b.Connect(b.Unary("Abs", centered, "Distance to the Middle"), slope, "a");
        var triangle = b.Node("Subtract", "Triangle", ("a", "float", 1d));
        b.Connect(slope, triangle, "b");

        b.Block("Square", "p < 1/2 ? 1 : −1");
        var half = b.Node("Step", "Second Half", ("b", "float", 0.5));
        b.Connect(part, half, "a");
        var twice = b.Node("Multiply", "Second Half * 2", ("b", "float", 2d));
        b.Connect(half, twice, "a");
        var square = b.Node("Subtract", "Square", ("a", "float", 1d));
        b.Connect(twice, square, "b");

        b.Block("Saw", "2p − 1");
        var rising = b.Node("Multiply", "Part * 2", ("b", "float", 2d));
        b.Connect(part, rising, "a");
        var saw = b.Node("Subtract", "Saw", ("b", "float", 1d));
        b.Connect(rising, saw, "a");

        b.Block("Shape and size", "Only the chosen shape is in the finished effect.\n完成したエフェクトに入るのは、選んだ形だけです。");
        var chosen = b.Node($"EnumSelectFloat_{WaveShapeType:N}", "Chosen Shape");
        b.Connect(shape, chosen, "selector");
        foreach (var (branch, index) in new[] { sine, triangle, square, saw }.Select((branch, index) => (branch, index)))
            b.Connect(branch, chosen, GraphEnumBranchSchema.CasePortId(index));
        var amplitude = b.InputFloat("Amplitude", 1d, setting: true);
        var offset = b.InputFloat("Offset", 0d, setting: true);
        b.OutputFloat("Value", b.Binary("Add", b.Binary("Multiply", chosen, amplitude, "Chosen Shape * Amplitude"), offset, "Value"));
        return b.Build();
    }
}
