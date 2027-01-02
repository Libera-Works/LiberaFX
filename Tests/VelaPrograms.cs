using LiberaFx.Converter;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

/// <summary>A GPU Particle whose Spawn and Update <see cref="VelaTests"/> and <see cref="VelaValueTests"/> look at.</summary>
internal sealed record VelaParticle(string Name, CompiledRegisterKernel? Spawn, GpuVela? SpawnVela, CompiledRegisterKernel? Update, GpuVela? UpdateVela, Func<IrNode, string> Node)
{
    /// <summary>The fields and the Point Sets of its effect, as Core packs them for the graphics card; null without any.</summary>
    public uint[]? Fields { get; init; }
    /// <summary>For made-up programs: its particles come from its Spawn, not from made-up values.</summary>
    public bool Spawned { get; init; }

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
    public static IReadOnlyList<(string Sample, IReadOnlyList<VelaParticle> Particles)> Samples() => Samples(false, out _);

    /// <param name="withFields">Runs each effect in Core for the data of its fields and Point Sets.</param>
    /// <param name="data">That data, for each sample that has any.</param>
    public static IReadOnlyList<(string Sample, IReadOnlyList<VelaParticle> Particles)> Samples(bool withFields, out IReadOnlyList<(string Sample, uint[] Fields)> data)
    {
        var files = SampleFiles;
        var found = new IReadOnlyList<VelaParticle>[files.Length];
        var blocks = new (string, uint[])?[files.Length];
        // Not on this thread, which is the user interface's: reading a project comes back to it.
        Task.Run(() => Parallel.For(0, files.Length, new ParallelOptions { MaxDegreeOfParallelism = 6 }, index =>
        {
            var name = Path.GetFileNameWithoutExtension(files[index]);
            var (programs, package) = PyxisText.VelaAndPackageAsync(files[index], "godot").GetAwaiter().GetResult();
            var fields = withFields ? VelaFields.Of(package) : null;
            if (fields is not null) blocks[index] = (name, fields);
            found[index] = [.. programs.GroupBy(program => program.Kernel.Record).Select((particle, number) => Particle($"{name}-{number}", [.. particle]) with { Fields = fields })];
        })).GetAwaiter().GetResult();
        data = [.. blocks.OfType<(string, uint[])>()];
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

    /// <summary>What reads something beside its particle, or tells others about it: <see cref="Readers"/> has them.</summary>
    private static readonly IrOp[] Reading = [IrOp.PointSetCount, IrOp.PointSetRead, IrOp.PointSetSample, IrOp.WorldField, IrOp.WorldFieldOutput, IrOp.SceneDepth, IrOp.SceneCollide, IrOp.EmitEvent, IrOp.ReadAttributeById, IrOp.ReadParticleFound];

    public static string InputName(GpuType type, int index) => $"in{type}{index}";

    /// <summary>Every operation that Vela is written for, with every combination of types that an effect can have, and every uniform, in as many Updates as they need.</summary>
    public static IReadOnlyList<VelaParticle> Operations()
    {
        var wanted = new List<(string Name, GpuNode Node, GpuType[] Reads)>();
        GpuType[] types = [.. Inputs.Select(item => item.Type)];
        foreach (var op in Enum.GetValues<GpuOp>())
        {
            var operation = GpuIr.Operation((GpuInstructionOpcode)(uint)op).Op;
            if ((uint)op >= GpuBuiltInPack.Instructions.Length || operation is IrOp.None or IrOp.ReadAttribute or IrOp.ReadUniform or IrOp.DecomposeTransform || Reading.Contains(operation) || GpuVelaCalls.Of(operation).Length == 0) continue;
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

    /// <summary>Those operations with each of their outputs. Fields and Point Sets are read by number, so one program goes with the data of any effect.</summary>
    public static (IReadOnlyList<VelaParticle> Fields, IReadOnlyList<VelaParticle> PointSets, IReadOnlyList<VelaParticle> Others) Readers()
    {
        static GpuNode Node(GpuOp op, GpuType type, int? output = null, string? resource = null, params double[] value) => new() { Op = op, Type = type, ComponentIndex = output, Resource = resource, Value = [.. value] };
        string[] fields = ["field0", "field1", "field2"], sets = ["set0", "set1"];
        List<VelaParticle> ofFields = [], ofSets = [], others = [];
        // One output in a program: each read has the whole function of the fields in it.
        foreach (var (name, output) in GpuWorldFields.Outputs)
            ofFields.Add(Operations($"field-{name}", [.. fields.Select(field => ($"{name}{field}", Node(GpuOp.WorldField, GpuWorldFields.Type(output), output, field), new[] { GpuType.Float3 }))],
                program => program with { WorldFields = [.. fields] }));

        // #521, #523: outputs of one node from one search, which the particle decides on, and a node behind it that always searches.
        ofFields.Add(Operations("field-once", [.. new[] { "on", "off" }.SelectMany(way => GpuWorldFields.Outputs.Where(output => output.Value is 0 or 2 or 10 || way == "off" && output.Value is 7 or 27).Select(output =>
                ($"{way}{output.Key}", Node(GpuOp.WorldField, GpuWorldFields.Type(output.Value), output.Value, fields[0]) with { Search = way }, way == "off" ? new[] { GpuType.Float3, GpuType.Bool } : [GpuType.Float3])))],
            program => program with { WorldFields = [.. fields] }));

        foreach (var (set, pick, curve) in from set in sets from pick in Enumerable.Range(0, 5) from curve in new[] { false, true } where (!curve || pick > 1) && (set == "set0" || pick < 2) select (set, pick, curve))
        {
            var place = $"place{pick}";
            var reads = Enumerable.Range(0, GpuPointSets.Attributes.Count).Select(column => ($"read{column}", Node(GpuOp.PointSetRead, GpuPointSets.AttributeType(column), column) with { Inputs = [place] }, Array.Empty<GpuType>()));
            var own = Enumerable.Range(0, 4).Select(column => ($"own{column}", Node(GpuOp.PointSetRead, GpuPointSets.UserType(column + 1), GpuPointSets.FirstUserColumn + column, $"own{column}") with { Inputs = [place] }, Array.Empty<GpuType>()));
            ofSets.Add(Operations($"{set}-{place}{(curve ? "-curve" : "")}", [(place, Node(GpuOp.PointSetSample, GpuType.Float4, pick, set, pick switch { < 2 => [7], 3 => [1.5], _ => [] }), curve ? [GpuType.Float, GpuType.Float] : [GpuType.Float]),
                .. pick > 1 ? [] : new[] { ("count", Node(GpuOp.PointSetCount, GpuType.Float, pick, set), Array.Empty<GpuType>()) }, .. reads, .. own], program => program with { PointSets = [.. sets] }));
        }

        others.Add(Operations("scene-depth", [.. GpuSceneDepth.Outputs.Values.Select(output => ($"depth{output}", Node(GpuOp.SceneDepth, GpuSceneDepth.Type(GpuOp.SceneDepth, output), output, "Depth", 0.75), new[] { GpuType.Float3 })),
            .. GpuSceneDepth.CollideOutputs.Values.Select(output => ($"collide{output}", Node(GpuOp.SceneCollide, GpuSceneDepth.Type(GpuOp.SceneCollide, output), output, "Depth", 1.25), new[] { GpuType.Float3, GpuType.Float3, GpuType.Float3 }))]));
        others.Add(Operations("events", [.. new[] { "", "Hit", "Gone" }.Select((name, index) => ($"event{index}", Node(GpuOp.EmitEvent, GpuType.Float, null, name.Length == 0 ? null : name), new[] { GpuType.Float }))]));
        others.Add(ByNumber());
        return (ofFields, ofSets, others);
    }

    /// <summary>Every output of one row of a table of fields, for a shader that knows only these kinds.</summary>
    public static IReadOnlyList<VelaParticle> ReadersOf(uint row, GpuFieldKinds kinds)
    {
        string[] table = [.. Enumerable.Range(0, (int)row + 1).Select(index => $"field{index}")];
        return [.. GpuWorldFields.Outputs.Chunk(3).Select((outputs, part) => Operations($"row{row}-{part}", [.. outputs.Select(output =>
                (output.Key, new GpuNode { Op = GpuOp.WorldField, Type = GpuWorldFields.Type(output.Value), ComponentIndex = output.Value, Resource = table[^1] }, new[] { GpuType.Float3 }))],
            program => program with { WorldFields = [.. table], WorldFieldKinds = [.. table.Select(_ => (uint)kinds)] }))];
    }

    /// <summary>The effects that the tests make for data that no sample has: their GPU Particles and that data.</summary>
    public static IReadOnlyList<(string Name, IReadOnlyList<VelaParticle> Particles, uint[] Fields)> MadeEffects() => [.. WorldFieldTests.WithGpuData().Select(effect =>
    {
        var kernels = new List<CompiledRegisterKernel>();
        var before = GpuVela.Listener;
        GpuVela.Listener = kernels.Add;
        byte[] package;
        try { package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(effect.Graph)); }
        finally { GpuVela.Listener = before; }
        var fields = VelaFields.Of(package) ?? throw new InvalidOperationException(effect.Name + " has no data.");
        VelaParticle[] particles = [.. kernels.Where(kernel => kernel.Stage != KernelStage.Render && kernel.Encoded.Program.Instructions.Count > 0).GroupBy(kernel => kernel.Record).Select((particle, number) =>
        {
            var (spawn, update) = (particle.FirstOrDefault(kernel => kernel.Stage == KernelStage.Spawn), particle.FirstOrDefault(kernel => kernel.Stage == KernelStage.Update));
            return new VelaParticle($"{effect.Name}-{number}", spawn, spawn is null ? null : new(spawn), update, update is null ? null : new(update), node => node.Id) { Fields = fields };
        })];
        return (effect.Name, (IReadOnlyList<VelaParticle>)particles, fields);
    })];

    // Particles that read the one before, the one after and themselves, with the ID as a Float and as whole numbers; most IDs are gone or not born yet.
    private static VelaParticle ByNumber()
    {
        var nodes = new List<GpuNode> { new() { Id = "own", Op = GpuOp.ReadUniform, Uniform = GpuBirthNumber.Uniform, Type = GpuType.Float }, new() { Id = "index", Op = GpuOp.ReadUniform, Uniform = "particleId", Type = GpuType.Float } };
        var writes = new List<AttributeWrite>();
        var attributes = new List<AttributeDeclaration>();
        void Store(string id, GpuType type) { writes.Add(new("w" + id, "out" + id, id)); attributes.Add(new("out" + id, type)); }
        foreach (var (name, type, value) in new[] { ("before", GpuType.Float, -1.0), ("after", GpuType.Float, 1.0), ("near", GpuType.Float, 0.4), ("fixed", GpuType.UInt, 77.0), ("int", GpuType.Int, 90.0), ("none", GpuType.Int, -3.0) })
        {
            nodes.Add(new() { Id = "c" + name, Op = GpuOp.Constant, Type = type, Value = [value] });
            if (type == GpuType.Float) nodes.Add(new() { Id = name, Op = GpuOp.Add, Type = type, Inputs = ["own", "c" + name] });
            var id = type == GpuType.Float ? name : "c" + name;
            nodes.Add(new() { Id = "found" + name, Op = GpuOp.ReadParticleFound, Type = GpuType.Bool, Inputs = [id] });
            Store("found" + name, GpuType.Bool);
            foreach (var (attribute, read) in new[] { ("Position", GpuType.Float3), ("Color", GpuType.Float4), ("Mark", GpuType.Float) })
            {
                nodes.Add(new() { Id = attribute + name, Op = GpuOp.ReadAttributeById, Type = read, Attribute = attribute, Inputs = [id] });
                if (attribute != "Color" || name == "before") Store(attribute + name, read);
            }
        }
        var spawn = new KernelGraph
        {
            Id = "spawn", Stage = KernelStage.Spawn,
            Nodes = [new() { Id = "own", Op = GpuOp.ReadUniform, Uniform = GpuBirthNumber.Uniform, Type = GpuType.Float }, new() { Id = "time", Op = GpuOp.ReadUniform, Uniform = "time", Type = GpuType.Float },
                new() { Id = "place", Op = GpuOp.Compose, Type = GpuType.Float3, Inputs = ["own", "time", "own"] }],
            Writes = [new("wPosition", "Position", "place"), new("wMark", "Mark", "own")]
        };
        // It moves too, so that a value from after the step would show.
        nodes.AddRange([new() { Id = "at", Op = GpuOp.ReadAttribute, Type = GpuType.Float3, Attribute = "Position" }, new() { Id = "one", Op = GpuOp.Constant, Type = GpuType.Float3, Value = [1, 2, 3] },
            new() { Id = "moved", Op = GpuOp.Add, Type = GpuType.Float3, Inputs = ["at", "one"] }]);
        writes.Add(new("wPosition", "Position", "moved"));
        return Made("by-number", spawn, new() { Id = "update", Stage = KernelStage.Update, Nodes = nodes, Writes = writes }, [new("Mark", GpuType.Float), .. attributes]) with { Spawned = true };
    }

    private static VelaParticle Operations(string name, IReadOnlyList<(string Name, GpuNode Node, GpuType[] Reads)> wanted, Func<GpuProgram, GpuProgram>? change = null)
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
        return Made(name, spawn, update, [.. inputs.Select(input => new AttributeDeclaration(input.Name, input.Type)), .. wanted.Select(item => new AttributeDeclaration("out" + item.Name, item.Node.Type))], change);
    }

    private static VelaParticle Made(string name, KernelGraph spawn, KernelGraph update, IEnumerable<AttributeDeclaration> attributes, Func<GpuProgram, GpuProgram>? change = null)
    {
        var program = GpuSamples.CreateEmitter(512) with { Id = name, Kernels = [spawn, update], Attributes = [.. ParticleAbi.Attributes, .. attributes] };
        var kernels = GpuCompiler.Compile(change?.Invoke(program) ?? program).RegisterKernels;
        CompiledRegisterKernel Of(KernelStage stage) => kernels.Single(kernel => kernel.Stage == stage);
        return new(name, Of(KernelStage.Spawn), new(Of(KernelStage.Spawn)), Of(KernelStage.Update), new(Of(KernelStage.Update)), node => node.Id);
    }
}
