using LibraGpu.Core;
using LibraGpu.Core.Fields;

internal static partial class Program
{
    private static void RunFieldContractTests()
    {
        var producer = Guid.NewGuid();
        FieldDescriptor Velocity() => FieldProviders.Describe(FieldProviders.Fluid2D[0], producer, "velocity");
        void Expect(FieldDescriptor field, string code) =>
            Check(FieldContract.Validate(field).Any(d => d.Code == code),
                $"Expected {code}, got {string.Join(',', FieldContract.Validate(field).Select(d => d.Code))}");

        Run("field contract accepts provider outputs", () =>
        {
            foreach (var output in FieldProviders.Fluid2D.Concat(FieldProviders.RibbonProximity))
                Check(FieldContract.Validate(FieldProviders.Describe(output, producer, output.OutputId)).Count == 0, output.OutputId);
            Check(Velocity().Backend == FieldBackend.Gpu && Velocity().Provider == new FieldProviderReference(producer, "Velocity"), "provider");
        });
        Run("field contract rejects semantic, unit and default mismatches", () =>
        {
            Expect(Velocity() with { ValueType = FieldValueType.Scalar }, "FieldUnitMismatch");
            Expect(Velocity() with { Unit = FieldUnit.Metres }, "FieldUnitMismatch");
            Expect(Velocity() with { Semantic = FieldSemantic.Direction, Unit = FieldUnit.None, ValueType = FieldValueType.Vector2 }, "FieldUnitMismatch");
            Expect(Velocity() with { Unit = (FieldUnit)42 }, "FieldEnumInvalid");
            Expect(Velocity() with { Id = Guid.Empty }, "FieldIdMissing");
            Expect(Velocity() with { Name = " " }, "FieldNameMissing");
            Expect(Velocity() with { Provider = null }, "FieldProviderMissing");
            Expect(Velocity() with { OutOfBounds = FieldOutOfBounds.Default }, "FieldDefaultMissing");
            Expect(Velocity() with { DefaultValue = [1, 2] }, "FieldDefaultInvalid");
            Expect(Velocity() with { DefaultValue = [1, double.NaN, 0] }, "FieldDefaultInvalid");
            Check(FieldContract.Validate(Velocity() with { OutOfBounds = FieldOutOfBounds.Default, DefaultValue = [0, 1, 0] }).Count == 0, "default ok");
        });
        Run("field sets reject duplicate ids and names", () =>
        {
            var a = Velocity();
            var codes = FieldContract.ValidateAll([a, a with { Name = "other" }, Velocity()]).Select(d => d.Code).ToList();
            Check(codes.Contains("FieldIdDuplicate") && codes.Contains("FieldNameDuplicate"), string.Join(',', codes));
        });
        Run("field enums match the native package values", () =>
        {
            Check((int)FieldSemantic.Influence == 7 && (int)FieldValueType.Vector4 == 4 && (int)FieldUnit.Kelvin == 4, "enum values");
            Check((int)FieldOutOfBounds.Default == 2 && (int)FieldTime.PreviousFrame == 1, "policy values");
        });
        Run("field descriptors round-trip through JSON", () =>
        {
            var field = Velocity() with { OutOfBounds = FieldOutOfBounds.Zero };
            var json = System.Text.Json.JsonSerializer.Serialize(field);
            var back = System.Text.Json.JsonSerializer.Deserialize<FieldDescriptor>(json)!;
            Check(back with { DefaultValue = null } == field with { DefaultValue = null } && !json.Contains("Sampling"), json);
        });
    }
}

internal static partial class Program
{
    private static void RunFieldSamplingTests()
    {
        var producer = Guid.NewGuid();
        Run("sampleField compiles to field slots, packets and shaders", () =>
        {
            var program = GpuSamples.CreateFluidVelocityParticles(producer);
            var compiled = GpuCompiler.Compile(program);
            var velocitySlot = program.Resources.Count;
            Check(compiled.Resources.Count == program.Resources.Count + 2 &&
                compiled.Resources[velocitySlot] is { Kind: ResourceKind.Field2D, Field.Name: "velocity" } &&
                compiled.Resources[velocitySlot + 1].Field?.Semantic == FieldSemantic.Density, "Fields occupy slots after authored resources.");
            var update = compiled.RegisterKernels.Single(kernel => kernel.Stage == KernelStage.Update);
            var samples = update.Instructions.Where(instruction => instruction.Opcode == GpuInstructionOpcode.SampleField).ToArray();
            // Velocity: RG channel (0), Zero out of bounds (1 << 4); density: B channel (2).
            Check(samples.Length == 2 && samples[0].Aux == velocitySlot && samples[0].Type == GpuType.Float3 &&
                samples[0].Integer0 == (0u | 1u << 4) && samples[1].Aux == velocitySlot + 1 && samples[1].Type == GpuType.Float &&
                samples[1].Integer0 == (2u | 1u << 4), "Packets encode slot, channel and out-of-bounds policy.");
            var usf = compiled.EmitUsf().Text;
            Check(usf.Contains($"LibraGpuSampleField_{velocitySlot:D4}(float3 position)", StringComparison.Ordinal) &&
                usf.Contains($"LibraGpuFieldMappings[{velocitySlot * 4 + 2}].xyz * sampled.r", StringComparison.Ordinal) &&
                usf.Contains("if (!LibraGpuFieldInside_", StringComparison.Ordinal), "Shaders sample fields on the producer plane.");
            var json = GpuCompiler.Serialize(program);
            Check(GpuCompiler.Parse(json) is { Fields.Count: 2 }, "Programs with fields round-trip.");
        });
        Run("field sampling rejects undeclared fields, CPU fields and wrong types", () =>
        {
            Check(GpuBackendCapabilities.Unreal.Validate(GpuCompiler.Compile(GpuSamples.CreateFluidVelocityParticles(producer))).Count == 0 &&
                GpuBackendCapabilities.Unity.Validate(GpuCompiler.Compile(GpuSamples.CreateFluidVelocityParticles(producer))).Count > 0,
                "Fields run on Unreal first and are reported unsupported elsewhere.");
            var program = GpuSamples.CreateFluidVelocityParticles(producer);
            var cpu = FieldProviders.Describe(FieldProviders.RibbonProximity[0], producer, "influence");
            Reject(program with { Fields = [.. program.Fields!, cpu] }, "FieldProvider");
            var update = program.Kernels.Single(kernel => kernel.Stage == KernelStage.Update);
            Reject(program with { Fields = [program.Fields![1]] }, "FieldReference");
            var wrong = update with { Nodes = update.Nodes.Select(node => node.Op == GpuOp.SampleField && node.Resource == "density"
                ? node with { Type = GpuType.Float3 } : node).ToList() };
            Reject(program with { Kernels = program.Kernels.Select(kernel => kernel.Id == update.Id ? wrong : kernel).ToList() }, "TypeMismatch");
            Reject(program with { Resources = [.. program.Resources, new() { Id = "velocity", Kind = ResourceKind.Texture2D }] }, "DuplicateId");
            DslReject("@Velocity = sampleField(\"missing\", @Position);");
        });
        Run("fieldInside returns a Bool inside flag", () =>
        {
            var program = GpuSamples.CreateFluidVelocityParticles(producer);
            var slots = GpuFieldSlots.Resources(program);
            var kernel = GpuDsl.Compile("@Alive = fieldInside(\"density\", @Position);", "update", KernelStage.Update, resources: slots);
            Check(kernel.Nodes.Single(node => node.Op == GpuOp.FieldInside).Type == GpuType.Bool, "Inside flag type.");
            var emitted = GpuDsl.Emit(kernel, resources: slots).Text;
            Check(emitted.Contains("fieldInside(\"density\"", StringComparison.Ordinal), emitted);
        });
    }
}
