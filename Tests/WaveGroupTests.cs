using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using static ValueLogicTests;

/// <summary>
/// #207 Wave (docs/design/wave.md): the bundled group gives the table's values in a GPU kernel and in the Update of a CPU particle, runs with
/// the time of its place without a wire, can stand in every graph, and only the chosen shape is in the program.
/// </summary>
internal static class WaveGroupTests
{
    private static readonly string[] Shapes = ["Sine", "Triangle", "Square", "Saw"];
    private const double Frame = 1 / 60.0;

    public static void Run()
    {
        VerifyModule();
        VerifyKnownValues();
        VerifyParticles();
        VerifyCost();
        Console.WriteLine("Wave: the module, four shapes on CPU and GPU, the time without a wire, and one shape in the program passed.");
    }

    private static (GraphNodeSnapshot Group, GraphNodeSnapshot Input, GraphNodeSnapshot Output) Wave(int shape, params (string Setting, object Value)[] settings)
    {
        var group = StandardModuleInstance.Create(CpuParticleModuleLibrary.WaveId, Guid.NewGuid(), null, 0, 0, [("Shape", shape), .. settings]).Node;
        return (group, group.ChildGraph!.Nodes.Single(node => GroupBoundarySchema.IsInput(node.Kind) && node.Name == "Time"),
            group.ChildGraph.Nodes.Single(node => GroupBoundarySchema.IsOutput(node.Kind)));
    }

    private static double Expected(int shape, double turns)
    {
        var part = turns - Math.Floor(turns);
        return shape switch { 0 => Math.Sin(2 * Math.PI * part), 1 => 2 / Math.PI * Math.Asin(Math.Sin(2 * Math.PI * part)), 2 => part < 0.5 ? 1 : -1, _ => 2 * part - 1 };
    }

    private static void VerifyModule()
    {
        var library = new StandardGroupAssetLibrary();
        var asset = library.LoadAll(out var warnings).Single(item => item.Id == CpuParticleModuleLibrary.WaveId);
        Require(warnings.Count == 0 && asset is { Locked: true, Origin: GroupAssetOrigin.Standard }, "Wave is a locked standard group: " + string.Join("; ", warnings));
        Require(string.Join(" ", asset.Graph.Nodes.Where(node => GroupBoundarySchema.IsInput(node.Kind)).Select(node => node.Name)) == "Time Frequency Phase Amplitude Offset", "The pins of Wave.");
        Require(string.Join(" ", asset.Graph.ExposedItems!.Select(item => item.Name)) == "Shape Frequency Phase Amplitude Offset", "The settings of Wave; Shape has no pin.");
        Require(GraphEnumDefinition.All[CpuParticleModuleLibrary.WaveShapeType].Values.Select(value => value.Name).SequenceEqual(Shapes), "The shapes of the enum, in this order.");
        foreach (var word in new[] { "oscillate", "lfo", "sine", "square", "sawtooth" })
            Require(library.Metadata(asset.Id)!.Keywords.Contains(word), $"The search finds Wave by '{word}'.");
        Require(GroupPlaces.Shown(asset.Graph).Where(place => !GroupPlaces.IsUsable(asset.Graph, place)).ToArray() is { Length: 0 } closed,
            "Wave can stand everywhere: " + string.Join("; ", GroupPlaces.Shown(asset.Graph).Select(place => GroupPlaces.Problem(asset.Graph, place)?.ToString()).Where(text => text is not null)));
    }

    // Where the shapes start, turn and jump, in a kernel. At a jump the new half counts; the numbers are exact in binary.
    private static void VerifyKnownValues()
    {
        (double Time, double Frequency, double Phase, double[] Values)[] known =
        [
            (0, 1, 0, [0, 0, 1, -1]), (0.125, 1, 0, [Math.Sqrt(0.5), 0.5, 1, -0.75]), (0.25, 1, 0, [1, 1, 1, -0.5]), (0.5, 1, 0, [0, 0, -1, 0]), (0.75, 1, 0, [-1, -1, -1, 0.5]),
            (7, 1, 0, [0, 0, 1, -1]), (0, 1, 0.25, [1, 1, 1, -0.5]), (0.25, 1, -0.5, [-1, -1, -1, 0.5]),
            // Backwards: a quarter of a second before the start.
            (0.25, -1, 0, [-1, -1, -1, 0.5]), (0.75, -1, 0, [1, 1, 1, -0.5]), (3.5, -1, 0, [0, 0, -1, 0]), (5, 0, 0, [0, 0, 1, -1]),
            // After a day a sine has not drifted.
            (86400, 1, 0.25, [1, 1, 1, -0.5])
        ];
        for (var shape = 0; shape < Shapes.Length; shape++)
            foreach (var row in known)
            {
                var kernel = Kernel(Wave(shape, ("Frequency", row.Frequency), ("Phase", row.Phase), ("Amplitude", 2d), ("Offset", 1d)), true);
                var value = GpuKernelGroupTests.Evaluate(kernel, new() { ["Age"] = [(float)row.Time] }, []);
                Require(Math.Abs(value - (row.Values[shape] * 2 + 1)) <= (shape == 0 ? 4e-6 : 0), $"{Shapes[shape]} at {row.Time} s, {row.Frequency} per second, phase {row.Phase}: {value}.");
            }
    }

    private static KernelGraph Kernel((GraphNodeSnapshot, GraphNodeSnapshot, GraphNodeSnapshot) wave, bool wired) =>
        GpuKernelGroupTests.Expanded(GpuKernelGroupTests.Particle(wave, wired)).Program.Kernels.Single(kernel => kernel.Id == "update");

    // The same wave in the Update of a CPU particle and in a kernel: over the particle's age by a wire, over the time without one.
    private static void VerifyParticles()
    {
        using var native = new GroupInputDefaultTests.NativeLibraryScope();
        for (var shape = 0; shape < Shapes.Length; shape++)
            foreach (var wired in new[] { true, false })
                foreach (var (frequency, phase, amplitude, offset) in new[] { (1.7, 0.13, 1d, 0d), (-2.6, -4.35, -3, 10) })
                {
                    var wave = Wave(shape, ("Frequency", frequency), ("Phase", phase), ("Amplitude", amplitude), ("Offset", offset));
                    var kernel = Kernel(wave, wired);
                    VariableTests.Steps(native.Handle, GpuKernelGroupTests.Cpu(wave, wired), Shapes[shape], 60, (frame, lane) =>
                    {
                        var time = wired ? lane(1) : (float)(frame * Frame);
                        var turns = time * frequency + phase;
                        if (shape >= 2 && Math.Abs(turns * 2 - Math.Round(turns * 2)) < 1e-4) return; // on a jump
                        var want = Expected(shape, turns) * amplitude + offset;
                        var gpu = GpuKernelGroupTests.Evaluate(kernel, new() { ["Age"] = [time] }, new() { ["time"] = [time] });
                        Require(Math.Abs(lane(0) - want) < 2e-5 && Math.Abs(gpu - want) < 2e-5, $"{Shapes[shape]}, {(wired ? "age" : "time")}, step {frame}: CPU {lane(0)}, GPU {gpu}, not {want}.");
                    });
                }
    }

    private static void VerifyCost()
    {
        // The Step of Square is a comparison and a Select.
        foreach (var (shape, most) in new[] { (0, 7), (1, 10), (2, 9), (3, 7) })
        {
            var added = Kernel(Wave(shape), true).Nodes.Where(node => node.Id.StartsWith("__group_", StringComparison.Ordinal) && node.Op != GpuOp.Constant).ToArray();
            Require(added.Length <= most && added.Count(node => node.Op == GpuOp.Select) == (shape == 2 ? 1 : 0), $"{Shapes[shape]} alone is in the kernel, {added.Length} operations: {string.Join(" ", added.Select(node => node.Op))}.");
        }
    }
}
