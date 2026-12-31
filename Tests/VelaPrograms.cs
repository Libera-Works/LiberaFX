using LiberaFx.Converter;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

/// <summary>A GPU Particle whose Spawn and Update <see cref="VelaTests"/> and <see cref="VelaValueTests"/> look at.</summary>
internal sealed record VelaParticle(string Name, CompiledRegisterKernel? Spawn, GpuVela? SpawnVela, CompiledRegisterKernel? Update, GpuVela? UpdateVela, Func<IrNode, string> Node)
{
    public IEnumerable<(CompiledRegisterKernel Kernel, GpuVela Vela)> Kernels
    {
        get
        {
            if (Spawn is not null) yield return (Spawn, SpawnVela!);
            if (Update is not null) yield return (Update, UpdateVela!);
        }
    }
}

internal static class VelaPrograms
{
    public static string[] SampleFiles => [.. Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj", SearchOption.AllDirectories).Order(StringComparer.Ordinal)];

    /// <summary>The GPU Particles of every sample.</summary>
    public static IReadOnlyList<(string Sample, IReadOnlyList<VelaParticle> Particles)> Samples()
    {
        var files = SampleFiles;
        var found = new IReadOnlyList<VelaParticle>[files.Length];
        // Not on this thread, which is the user interface's: reading a project comes back to it.
        Task.Run(() => Parallel.For(0, files.Length, new ParallelOptions { MaxDegreeOfParallelism = 6 }, index =>
        {
            var name = Path.GetFileNameWithoutExtension(files[index]);
            try
            {
                found[index] = [.. PyxisText.VelaOfFileAsync(files[index], "godot").GetAwaiter().GetResult().GroupBy(program => program.Kernel.Record)
                    .Select((particle, number) => Particle($"{name}-{number}", [.. particle]))];
            }
            // A sample that needs a project's names converts only there (NodePackSampleTests).
            catch (InvalidDataException error) when (error.Message.Contains("is not registered in this project", StringComparison.Ordinal)) { found[index] = []; }
        })).GetAwaiter().GetResult();
        return [.. files.Select((file, index) => (Path.GetFileNameWithoutExtension(file), found[index]))];
    }

    private static VelaParticle Particle(string name, VelaProgram[] programs)
    {
        var (spawn, update) = (programs.SingleOrDefault(item => item.Kernel.Stage == KernelStage.Spawn), programs.SingleOrDefault(item => item.Kernel.Stage == KernelStage.Update));
        return new(name, spawn?.Kernel, spawn?.Vela, update?.Kernel, update?.Vela, programs[0].Node);
    }

    // What an operation reads, stored in the particle, so that nothing is known before it runs.
    private static readonly (GpuType Type, int Count)[] Inputs = [(GpuType.Float4, 4), (GpuType.Float3, 3), (GpuType.Float2, 3), (GpuType.Float, 4), (GpuType.Int, 4), (GpuType.UInt, 4), (GpuType.Bool, 2)];
    private static readonly string[] Uniforms = ["deltaTime", "time", "emitterPosition", "emitterRow0", "emitterRow1", "emitterRow2", "emitterRow3", "emitterDeltaRow0", "emitterDeltaRow1", "emitterDeltaRow2",
        "emitterDeltaRow3", "emitterDeltaPosition", "particleId", "spawnIndex", GpuBirthNumber.Uniform, "qualityTier", GpuFinishUniforms.Finishing, GpuFinishUniforms.Time, GpuFinishUniforms.Progress,
        "discontinuity", "discontinuityKind", "discontinuityDistance", "discontinuityOffset", "discontinuityDeltaRow0", "discontinuityDeltaRow1", "discontinuityDeltaRow2", "discontinuityDeltaRow3"];

    private const string Matrix = "emitterMatrix";

    public static string InputName(GpuType type, int index) => $"in{type}{index}";

    /// <summary>Every operation that Vela is written for, with every combination of types that an effect can have, and every uniform, in as many Updates as they need.</summary>
    public static IReadOnlyList<VelaParticle> Operations()
    {
        var wanted = new List<(string Name, GpuNode Node, GpuType[] Reads)>();
        GpuType[] types = [.. Inputs.Select(item => item.Type)];
        foreach (var op in Enum.GetValues<GpuOp>())
        {
            var operation = GpuIr.Operation((GpuInstructionOpcode)(uint)op).Op;
            if ((uint)op >= GpuBuiltInPack.Instructions.Length || operation is IrOp.None or IrOp.ReadAttribute or IrOp.ReadUniform or IrOp.DecomposeTransform || GpuVelaCalls.Of(operation).Length == 0) continue;
            foreach (var result in types)
            for (var count = 1; count <= 4; ++count)
            for (var code = 0; code < (int)Math.Pow(types.Length, count); ++code)
            {
                GpuType[] reads = [.. Enumerable.Range(0, count).Select(index => types[code / (int)Math.Pow(types.Length, index) % types.Length])];
                if (GpuOperationRegistry.TypesMatch(op, result, reads)) wanted.Add(($"{op}{result}{wanted.Count}", new() { Op = op, Type = result }, reads));
            }
        }
        for (var output = 0; output < GpuOperationRegistry.DecomposeOutputs.Count; ++output)
            wanted.Add(($"Decompose{output}", new() { Op = GpuOp.DecomposeTransform, ComponentIndex = output, Type = GpuOperationRegistry.DecomposeType(output), Inputs = [Matrix] }, []));
        foreach (var table in new[] { GpuCurveTable.Bake(time => Math.Sin(time * 5), 0, 1), GpuCurveTable.Bake(time => time * time, -1, 2) })
            wanted.Add(($"Curve{wanted.Count}", new() { Op = GpuOp.FCurve, Type = GpuType.Float, CurveTable = table }, [GpuType.Float]));
        foreach (var uniform in Uniforms)
            wanted.Add((uniform, new() { Op = GpuOp.ReadUniform, Uniform = uniform, Type = ParticleAbi.TryGetUniform(uniform, out var type) ? type : throw new InvalidOperationException(uniform) }, []));

        var made = new List<VelaParticle>();
        for (var first = 0; first < wanted.Count;)
        {
            // 32 rows hold a particle: 5 fixed ones, 13 of inputs.
            var (last, words) = (first, 0);
            while (last < wanted.Count && words + 4 <= 48) words += Math.Max(1, ParticleAbi.FloatComponentCount(wanted[last++].Node.Type));
            made.Add(Operations($"operations-{made.Count}", wanted[first..last]));
            first = last;
        }
        return made;
    }

    private static VelaParticle Operations(string name, IReadOnlyList<(string Name, GpuNode Node, GpuType[] Reads)> wanted)
    {
        var inputs = Inputs.SelectMany(input => Enumerable.Range(0, input.Count).Select(index => (Name: InputName(input.Type, index), input.Type))).ToArray();
        var spawn = new KernelGraph
        {
            Id = "spawn", Stage = KernelStage.Spawn,
            Nodes = [.. Inputs.Select(input => new GpuNode { Id = $"one{input.Type}", Op = GpuOp.Constant, Type = input.Type, Value = [.. Enumerable.Repeat(1.0, ParticleAbi.FloatComponentCount(input.Type))] })],
            Writes = [.. inputs.Select(input => new AttributeWrite("w" + input.Name, input.Name, $"one{input.Type}"))]
        };
        var update = new KernelGraph
        {
            Id = "update", Stage = KernelStage.Update,
            Nodes = [.. inputs.Select(input => new GpuNode { Id = input.Name, Op = GpuOp.ReadAttribute, Type = input.Type, Attribute = input.Name }),
                new GpuNode { Id = Matrix, Op = GpuOp.ReadUniform, Uniform = Matrix, Type = GpuType.Matrix },
                .. wanted.Select(item => item.Node with { Id = item.Name, Inputs = [.. item.Node.Inputs, .. item.Reads.Select((type, index) => InputName(type, item.Reads.Take(index).Count(other => other == type) % Inputs.First(input => input.Type == type).Count))] })],
            Writes = [.. wanted.Select(item => new AttributeWrite("w" + item.Name, "out" + item.Name, item.Name))]
        };
        var program = GpuSamples.CreateEmitter(512) with
        {
            Id = name, Kernels = [spawn, update],
            Attributes = [.. ParticleAbi.Attributes, .. inputs.Select(input => new AttributeDeclaration(input.Name, input.Type)), .. wanted.Select(item => new AttributeDeclaration("out" + item.Name, item.Node.Type))]
        };
        var kernels = GpuCompiler.Compile(program).RegisterKernels;
        CompiledRegisterKernel Of(KernelStage stage) => kernels.Single(kernel => kernel.Stage == stage);
        return new(name, Of(KernelStage.Spawn), new(Of(KernelStage.Spawn)), Of(KernelStage.Update), new(Of(KernelStage.Update)), node => node.Id);
    }
}
