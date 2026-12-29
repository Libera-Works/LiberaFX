using LiberaFx.Converter.Gpu;

// #225 stage 3a (docs/design/particle-layout.md): a named attribute nothing writes is not stored and reads 0.
internal static partial class Program
{
    private static void VerifyUnwrittenAttributes()
    {
        GpuProgram With(AttributeDeclaration[] named, string spawn, string update)
        {
            List<AttributeDeclaration> attributes = [.. ParticleAbi.Attributes, .. named];
            var options = new DslLoweringOptions { AttributeDeclarations = attributes };
            return GpuSamples.CreateEmitter() with
            {
                Id = "unwritten", Attributes = attributes,
                Kernels = [GpuDsl.Compile(spawn, "spawn", KernelStage.Spawn, options: options), GpuDsl.Compile(update, "update", KernelStage.Update, options: options)]
            };
        }

        AttributeDeclaration[] all = [new("A", GpuType.Float), new("B", GpuType.Float2), new("C", GpuType.Float3), new("D", GpuType.Float4),
            new("E", GpuType.Int), new("F", GpuType.UInt), new("G", GpuType.Bool), new("H", GpuType.Int), new("I", GpuType.UInt)];
        const string reads = "@Size = @B; @Velocity = @C; @Color = @D; @Rotation = select(@G, @A, 2.0); @H = @E; @I = @F;";
        var none = With(all, "@Lifetime = 1;", reads);
        var compiled = GpuCompiler.Compile(none);
        Check(compiled.Record.NamedNumbers == 2 && compiled.GetExportMetadata() is { CustomAttributes.Count: 2, UnwrittenAttributes.Count: 7 },
            "Attributes nothing writes take no space, and the compiled program names all seven.");
        var update = GpuCompiler.Lower(none).Kernels.Single(kernel => kernel.Id == "update");
        Check(!update.Nodes.Any(node => node.Op == GpuOp.ReadAttribute && all.Take(7).Any(item => item.Id == node.Attribute)), "No kernel reads a word that is not there.");
        var state = ParticleAbi.Attributes.ToDictionary(item => item.Id, item => new float[ParticleAbi.FloatComponentCount(item.Type)], StringComparer.Ordinal);
        Evaluate(update, state, new Dictionary<string, float[]>(StringComparer.Ordinal));
        Check(state["Color"].All(value => value == 0) && state["Velocity"].All(value => value == 0) && state["Rotation"][0] == 2f &&
            state["H"][0] == 0 && state["I"][0] == 0, "They read 0, and false.");

        // Written in one stage is written; the ones after it move up.
        var some = GpuCompiler.Compile(With(all, "@Lifetime = 1;", reads + " @C = @Position; @F = 3u;"));
        Check(some.Record.NamedNumbers == 6 && some.Record.Words == 24 && some.UnwrittenAttributes.Select(item => item.Id).SequenceEqual(["A", "B", "D", "E", "G"]) &&
            some.GetExportMetadata().CustomAttributes!.Select(item => (item.Id, item.Word)).SequenceEqual([("C", 16), ("F", 19), ("H", 20), ("I", 21)]),
            "Only C, F, H and I are stored, behind the four fixed rows: the largest first, and F in the lane that C leaves.");
        Check(some.RegisterKernels.All(kernel => kernel.ParticleLayout == some.ParticleLayout), "Every packet has the layout of the stored attributes.");

        // What the lowering writes counts: Home records the birth position, Orientation starts at the identity.
        var lowered = GpuCompiler.Compile(With([new(GpuGoalLowering.HomeAttribute, GpuType.Float3), new(GpuOrientation.Attribute, GpuType.Float4)],
            "@Lifetime = 1;", "@Velocity = @Home;"));
        Check(lowered.Record.NamedNumbers == 7 && lowered.UnwrittenAttributes.Count == 0, "Home and Orientation are written for the author.");

        // #562: Spawn stores the number of the birth only when a later kernel reads it.
        var inSpawn = GpuCompiler.Compile(With([], "@Lifetime = 1; @Rotation = birthNumber;", "@Velocity = float3(0, 1, 0);"));
        var inUpdate = GpuCompiler.Compile(With([], "@Lifetime = 1;", "@Rotation = birthNumber;"));
        Check(inSpawn.Record.NamedNumbers == 0 && inUpdate.Record.NamedNumbers == 1, "The Particle ID has a place when Update reads it, and none when only Spawn does.");

        // The constraint solver writes outside the program, and an absent Rest Scale would mean 1.
        var rope = GpuConstraintSamples.CreateRope();
        AttributeDeclaration[] solver = [new(GpuConstraints.TensionAttribute, GpuType.Float), new(GpuConstraints.RestScaleAttribute, GpuType.Float)];
        var solved = GpuCompiler.Compile(rope with { Attributes = [.. rope.Attributes, .. solver, new("Spare", GpuType.Float)] });
        Check(solved.Record.NamedNumbers == GpuCompiler.Compile(rope).Record.NamedNumbers + 2 && solved.Constraints is [{ TensionOffset: >= 0, RestScaleOffset: >= 0 }] &&
            solved.UnwrittenAttributes.Select(item => item.Id).SequenceEqual(["Spare"]), "The solver's attributes are stored; only Spare is not.");
        var free = GpuCompiler.Compile(With(solver, "@Lifetime = 1;", "@Rotation = @Tension;"));
        Check(free.Record.NamedNumbers == 0, "Without a solver nothing writes Tension.");

        // #225: a particle has at most 32 rows of 16 bytes. Four are fixed here: 28 Float4 fit, and one number more does not.
        GpuProgram Wide(int count, bool more)
        {
            var many = Enumerable.Range(0, count).Select(index => new AttributeDeclaration($"W{index:D2}", GpuType.Float4)).ToList();
            if (more) many.Add(new("Last", GpuType.Float));
            return With([.. many], "@Lifetime = 1;", "@Velocity = float3(0, 1, 0); @Color = float4(1, 1, 1, 1); " +
                string.Join(' ', many.Select(item => item.Type == GpuType.Float ? $"@{item.Id} = 1;" : $"@{item.Id} = float4(1, 2, 3, 4);")));
        }
        Check(GpuCompiler.Compile(Wide(28, false)).ParticleStride == 512, "A particle of 512 bytes is allowed.");
        try
        {
            GpuCompiler.Compile(Wide(28, true));
            throw new InvalidOperationException("A particle of 528 bytes was compiled.");
        }
        catch (GpuValidationException error) { Check(error.Diagnostics.Single().Code == "ParticleStride" && error.Message.Contains("528"), "The refusal names the size: " + error.Message); }
    }
}
