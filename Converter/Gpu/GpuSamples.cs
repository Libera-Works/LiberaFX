namespace LiberaFx.Converter.Gpu;

public static class GpuSamples
{
    public static GpuProgram CreateCurlCloud(uint capacity = 100_000)
    {
        var program = CreateEmitter(capacity);
        var spawn = GpuDsl.Compile("""
            @Position = emitterPosition;
            @Velocity = float3(0, 0, 0);
            @Lifetime = 12;
            @Size = float2(0.022, 0.022);
            @Color = float4(0.01, 0.03, 0.16, 0);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("""
            let frequency = 0.65;
            let strength = 1.2;
            let drift = float3(0, 0.3, 0);
            let animatedPosition = @Position * frequency + drift * time * 0.33;
            @Velocity = curlnoise(animatedPosition, 17u, 3i, 0.5) * strength + drift;
            @Position += @Velocity * dt;
            let speed = dot(@Velocity, @Velocity);
            let quick = 0.44 * speed;
            @Color = float4(quick * quick, quick, 0.25 + speed, clamp(@Age, 0, 1) * clamp(@Lifetime - @Age, 0, 1));
            """, "update", KernelStage.Update);
        return program with { Id = "curlCloud100k", SpawnRate = capacity / 8d,
            Kernels = [spawn, update], Flow = program.Flow.Select(flow => flow.Kind == FlowKind.Spawn
                ? flow with { SpawnShape = new() { Kind = GpuSpawnShapeKind.Sphere, Radius = 1.5 } } : flow).ToList() };
    }
    public static GpuProgram CreateCurlTurbulence()
    {
        var program = CreateCurlCloud(4096);
        var spawn = GpuDsl.Compile("""
            @Position = emitterPosition;
            @Velocity = float3(0, 0, 0);
            @Lifetime = 12;
            @Size = float2(0.08, 0.08);
            @Color = float4(0.3, 1.1, 2.4, 0.9);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("""
            let frequency = 0.65;
            let strength = 1.2;
            let drift = float3(0, 0.3, 0);
            let animatedPosition = @Position * frequency + float3(0, time * 0.1, 0);
            let variation = turbulence(animatedPosition, 31u, 3i, 0.5);
            @Velocity = curlnoise(animatedPosition, 17u, 3i, 0.5) * strength * (0.35 + 0.65 * variation) + drift;
            @Position += @Velocity * dt;
            @Color.a = 0.9 * clamp(@Age, 0, 1) * clamp(@Lifetime - @Age, 0, 1);
            """, "update", KernelStage.Update);
        return program with { Id = "curlTurbulence", SpawnRate = 320, Kernels = [spawn, update] };
    }
    /// <summary>Particles that read a Fluid 2D producer's velocity and density fields (#82).</summary>
    public static GpuProgram CreateFluidVelocityParticles(Guid producer)
    {
        var program = CreateEmitter(2048);
        List<Fields.FieldDescriptor> fields =
        [
            Fields.FieldProviders.Describe(Fields.FieldProviders.Fluid2D[0], producer, "velocity",
                new Guid("6b0f7f5e-6a0e-4f0e-9a51-0c2f3c1d7a01")) with { OutOfBounds = Fields.FieldOutOfBounds.Zero },
            Fields.FieldProviders.Describe(Fields.FieldProviders.Fluid2D[1], producer, "density",
                new Guid("6b0f7f5e-6a0e-4f0e-9a51-0c2f3c1d7a02")) with { OutOfBounds = Fields.FieldOutOfBounds.Zero }
        ];
        var slots = program.Resources.Concat(fields.Select(GpuFieldSlots.Slot)).ToList();
        var spawn = GpuDsl.Compile("""
            @Position = emitterPosition + float3(0, -0.38, 0);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 4;
            @Size = float2(0.05, 0.05);
            @Color = float4(1, 0.8, 0.2, 0.8);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("""
            @Velocity = sampleField("velocity", @Position);
            @Position += @Velocity * dt;
            let glow = clamp(sampleField("density", @Position) * 4, 0.25, 1);
            @Color.a = 0.8 * glow * clamp(@Age, 0, 1) * clamp(@Lifetime - @Age, 0, 1);
            """, "update", KernelStage.Update, resources: slots);
        return program with
        {
            Id = "fluidVelocityParticles", SpawnRate = 100, Fields = fields, Kernels = [spawn, update],
            Flow = program.Flow.Select(flow => flow.Kind == FlowKind.Spawn
                ? flow with { SpawnShape = new() { Kind = GpuSpawnShapeKind.Circle, Radius = 0.06 } } : flow).ToList()
        };
    }
    /// <summary>GPU particles carried by a Fluid 3D's volume velocity, glowing where it is dense (docs/design/fluid-3d.md §6.1).</summary>
    public static GpuProgram CreateVolumeVelocityParticles(Guid producer)
    {
        var program = CreateEmitter(4096);
        List<Fields.FieldDescriptor> fields =
        [
            Fields.FieldProviders.Describe(Fields.FieldProviders.Fluid3D[0], producer, "velocity",
                new Guid("6b0f7f5e-6a0e-4f0e-9a51-0c2f3c1d7b01")) with { OutOfBounds = Fields.FieldOutOfBounds.Zero },
            Fields.FieldProviders.Describe(Fields.FieldProviders.Fluid3D[1], producer, "density",
                new Guid("6b0f7f5e-6a0e-4f0e-9a51-0c2f3c1d7b02")) with { OutOfBounds = Fields.FieldOutOfBounds.Zero }
        ];
        var slots = program.Resources.Concat(fields.Select(GpuFieldSlots.Slot)).ToList();
        var spawn = GpuDsl.Compile("""
            @Position = emitterPosition + float3(0.5, 0.1, 0.5);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 5;
            @Size = float2(0.03, 0.03);
            @Color = float4(1, 0.75, 0.3, 0.8);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("""
            @Velocity = sampleField("velocity", @Position);
            @Position += @Velocity * dt;
            let glow = clamp(sampleField("density", @Position) * 2, 0.2, 1);
            @Color.a = 0.8 * glow * clamp(@Age, 0, 1) * clamp(@Lifetime - @Age, 0, 1);
            """, "update", KernelStage.Update, resources: slots);
        return program with
        {
            Id = "volumeVelocityParticles", SpawnRate = 300, Fields = fields, Kernels = [spawn, update],
            Flow = program.Flow.Select(flow => flow.Kind == FlowKind.Spawn
                ? flow with { SpawnShape = new() { Kind = GpuSpawnShapeKind.Sphere, Radius = 0.08 } } : flow).ToList()
        };
    }
    /// <summary>GPU particles pulled towards a World Field (here the cloud a tagged Fluid 3D publishes).</summary>
    // A point Field (Collect Particles) has no force: Force is the attractors' output. Seekers steer
    // along the direction to the nearest point, weighted by influence.
    public static GpuProgram CreateWorldFieldSeekers(string field)
    {
        var program = CreateEmitter(2048);
        var spawn = GpuDsl.Compile("""
            @Position = emitterPosition + float3(0.5, 1.4, 0.5);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 6;
            @Size = float2(0.04, 0.04);
            @Color = float4(0.4, 0.8, 1, 0.9);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile($$"""
            @Velocity += worldField("{{field}}:direction", @Position) * (worldField("{{field}}", @Position) * 3.0) * dt;
            @Velocity *= 0.98;
            @Position += @Velocity * dt;
            """, "update", KernelStage.Update);
        return program with
        {
            Id = "worldFieldSeekers", SpawnRate = 120, Kernels = [spawn, update],
            Flow = program.Flow.Select(flow => flow.Kind == FlowKind.Spawn
                ? flow with { SpawnShape = new() { Kind = GpuSpawnShapeKind.Sphere, Radius = 0.6 } } : flow).ToList()
        };
    }
    public static GpuProgram CreateNoiseProbe(uint capacity = 256)
    {
        var k = GpuDsl.Compile("""
            let p = @Position;
            let s = @Seed;
            @Velocity = float3(gradientnoise3d(p,s),fbm(p,s,3i,0.5),turbulence(p,s,3i,0.5));
            @Position = curlnoise(p,s,3i,0.5);
            @Color = float4(gradientnoise3d(p,s+1u),fbm(p,s,8i,1),turbulence(p,s,8i,1),1);
            @Size = float2(fbm(p,s,1i,0),turbulence(p,s,1i,0));
            @Age = 0;
            @Lifetime = 100;
            """, "noise", KernelStage.Update);
        return new() { Id = "noiseProbe", Capacity = capacity, Kernels = [k], Flow = [new() { Id = "evaluateNoise", Kind = FlowKind.Update, Kernel = k.Id }] };
    }
    public static GpuProgram CreateNoiseGuardProbe(uint capacity = 256)
    {
        var k = GpuDsl.Compile("""
            let p = @Position;
            let s = @Seed;
            @Position = curlnoise(p,s,0i+0i,0.5);
            @Velocity = float3(fbm(p,s,8i+1i,0.5),turbulence(p,s,4i,0.5+1),gradientnoise3d(p*1e38,s));
            @Color = float4(0,0,0,1);
            @Age = 0;
            @Lifetime = 100;
            """, "noiseGuards", KernelStage.Update);
        return new() { Id = "noiseGuardProbe", Capacity = capacity, Kernels = [k], Flow = [new() { Id = "evaluateNoiseGuards", Kind = FlowKind.Update, Kernel = k.Id }] };
    }
    public static GpuProgram CreateMathProbe(uint capacity = 256)
    {
        var kernels = new List<KernelGraph>();
        // #144: Sin and Cos (LiberaMath.lsl) and the Fast ops (FSin … FPow) join the common math ops.
        foreach (var op in GpuOperationRegistry.Operations.Keys.Where(op => op is >= GpuOp.Abs and <= GpuOp.Saturate or GpuOp.Sin or GpuOp.Cos or >= GpuOp.FSin and <= GpuOp.FPow))
        {
            var name = GpuOperationRegistry.Operations[op].DslName;
            string expression = op switch
            {
                GpuOp.Mod or GpuOp.Pow or GpuOp.FAtan2 or GpuOp.FPow => $"{name}(a,b)",
                GpuOp.Lerp => "lerp(a,b,0.25)",
                GpuOp.Smoothstep => "smoothstep(-1,1,a)",
                GpuOp.Remap => "remap(a,float2(-1,1),float2(0,10))",
                GpuOp.Dot or GpuOp.Cross or GpuOp.Distance => $"{name}(@Position,@Velocity)",
                _ => $"{name}(a)"
            };
            string target = op == GpuOp.Cross ? "Position" : op is GpuOp.Dot or GpuOp.Distance ? "Rotation" : "Color";
            kernels.Add(GpuDsl.Compile($"let a = @Color; let b = float4(0.5,2,-2,0); @{target} = {expression}; @Age = 0; @Lifetime = 100;", name, KernelStage.Update));
        }
        // #395: every input comes from the particle, for the recorded cases.
        foreach (var (name, arguments) in new[] { ("smoothstep", "@Position.y, @Position.z, @Position.x"), ("clamp", "@Position.x, @Position.y, @Position.z"),
            ("lerp", "@Position.x, @Position.y, @Position.z"), ("min", "@Position.x, @Position.y"), ("max", "@Position.x, @Position.y"),
            ("mod", "@Position.x, @Position.y"), ("pow", "@Position.x, @Position.y"), ("ease", "@Position.x, @Position.y"),
            ("easespeeds", "@Position.x, @Position.y, @Position.z") })
            kernels.Add(GpuDsl.Compile($"@Rotation = {name}({arguments}); @Age = 0; @Lifetime = 100;", name + "Edges", KernelStage.Update));
        kernels.Add(GpuDsl.Compile("@Rotation = remap(@Position.x, float2(@Position.y, @Position.z), float2(@Velocity.x, @Velocity.y)); @Age = 0; @Lifetime = 100;", "remapEdges", KernelStage.Update));
        // Those without an instruction; Floor has one, for whole numbers.
        foreach (var name in VmFormulas.Names.Where(name => name is not ("Remap" or "Floor")))
            kernels.Add(GpuDsl.Compile($"@Rotation = {VmFormulas.Text(name, "@Position.x", "@Position.y", "@Position.z")}; @Age = 0; @Lifetime = 100;", name.ToLowerInvariant() + "Edges", KernelStage.Update));
        kernels.Add(GpuDsl.Compile("@Rotation = dot(@Color, float4(@Position.x, @Position.y, @Position.z, @Velocity.x)); @Age = 0; @Lifetime = 100;", "dotEdges", KernelStage.Update));
        kernels.Add(GpuDsl.Compile("@Position = cross(@Position, @Velocity); @Age = 0; @Lifetime = 100;", "crossEdges", KernelStage.Update));
        kernels.Add(GpuDsl.Compile("@Rotation = length(@Color); @Age = 0; @Lifetime = 100;", "lengthEdges", KernelStage.Update));
        kernels.Add(GpuDsl.Compile("@Color = normalize(@Color); @Age = 0; @Lifetime = 100;", "normalizeEdges", KernelStage.Update));
        kernels.AddRange(Enumerable.Range(0, GpuOperationRegistry.DecomposeOutputs.Count).Select(CreateDecomposeProbe));
        return new() { Id = "mathProbe", Capacity = capacity, Kernels = kernels, Flow = [new() { Id = "evaluateMath", Kind = FlowKind.Update, Kernel = "abs" }] };
    }

    /// <summary>#182: one Update kernel per Decompose Transform output for the canonical math references. Each
    /// particle carries its own matrix: rows (Color), (Position, 2), (Velocity, -3), (0, 0, 0, 1). Position,
    /// rotation and scale go to Position, the quaternion to Color and Valid to Rotation.</summary>
    public static KernelGraph CreateDecomposeProbe(int selector)
    {
        var output = GpuOperationRegistry.DecomposeOutputs[selector];
        GpuNode Node(string id, GpuOp op, GpuType type, string[] inputs, double[]? value = null, string? attribute = null, int? component = null) =>
            new() { Id = id, Op = op, Type = type, Inputs = [.. inputs], Value = [.. value ?? []], Attribute = attribute, ComponentIndex = component };
        List<GpuNode> nodes =
        [
            Node("row0", GpuOp.ReadAttribute, GpuType.Float4, [], attribute: "Color"),
            Node("p", GpuOp.ReadAttribute, GpuType.Float3, [], attribute: "Position"),
            Node("v", GpuOp.ReadAttribute, GpuType.Float3, [], attribute: "Velocity"),
            Node("ty", GpuOp.Constant, GpuType.Float, [], [2]),
            Node("tz", GpuOp.Constant, GpuType.Float, [], [-3]),
            Node("row3", GpuOp.Constant, GpuType.Float4, [], [0, 0, 0, 1]),
            Node("zero", GpuOp.Constant, GpuType.Float, [], [0]),
            Node("life", GpuOp.Constant, GpuType.Float, [], [100])
        ];
        foreach (var (source, row, w) in new[] { ("p", "row1", "ty"), ("v", "row2", "tz") })
        {
            for (var lane = 0; lane < 3; lane++) nodes.Add(Node($"{source}{lane}", GpuOp.Component, GpuType.Float, [source], component: lane));
            nodes.Add(Node(row, GpuOp.Compose, GpuType.Float4, [$"{source}0", $"{source}1", $"{source}2", w]));
        }
        nodes.Add(Node("decompose", GpuOp.DecomposeTransform, GpuOperationRegistry.DecomposeType(selector), ["row0", "row1", "row2", "row3"], component: selector));
        var target = selector == 4 ? "Color" : selector == 3 ? "Rotation" : "Position";
        return new()
        {
            Id = "decompose" + char.ToUpperInvariant(output[0]) + output[1..], Stage = KernelStage.Update, Nodes = nodes,
            Writes = [new("w0", target, "decompose"), new("w1", "Age", "zero"), new("w2", "Lifetime", "life")]
        };
    }
    public static GpuProgram CreateEmitter(uint capacity = 4096)
    {
        var spawn = GpuDsl.Compile("""
            @Position = emitterPosition;
            @Velocity = float3(0, 3, 0);
            @Lifetime = 2;
            @Size = float2(0.2, 0.2);
            @Color = float4(1, 0.7, 0.2, 1);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile("""
            @Velocity += float3(0, -9.81, 0) * dt;
            @Position += @Velocity * dt;
            let fade = clamp(1 - @Age / @Lifetime, 0, 1);
            @Color.a = fade;
            """, "update", KernelStage.Update);
        return new()
        {
            Id = "sampleEmitter",
            Capacity = capacity,
            Kernels = [spawn, update],
            Resources = [],
            Flow =
            [
                new() { Id="spawnStep",Kind=FlowKind.Spawn,Kernel="spawn",SpawnShape=new() },
                new() { Id="updateStep",Kind=FlowKind.Update,Kernel="update" },
                new() { Id="renderStep",Kind=FlowKind.RenderSprite }
            ]
        };
    }
}
