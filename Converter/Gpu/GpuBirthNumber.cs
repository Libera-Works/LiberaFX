namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #562: the Particle ID, one meaning on the CPU and the GPU: the number of the birth in its system, from 1, never used again. The Spawn
/// kernel gets it from the engine; a particle keeps it (4 bytes, a whole number) only when a later kernel or a Render Graph reads it. The Float of
/// the pin is exact up to 16,777,216 and the nearest Float after that, as on the CPU. The slot of a particle, which later particles get
/// again, is the uniform particleId.
/// </summary>
public static class GpuBirthNumber
{
    public const string Uniform = "birthNumber";
    /// <summary>The same as a UInt, to store it. Not for authors.</summary>
    internal const string WholeUniform = "__birthNumber";
    public const string Attribute = "__ParticleId";

    internal static void Validate(GpuProgram program, IReadOnlyDictionary<string, GpuType> attributes, List<GpuDiagnostic> diagnostics)
    {
        if (program.Flow.All(flow => flow.Kind != FlowKind.Spawn) && program.Kernels.Any(kernel => kernel.Nodes.Any(GpuRememberedAttributes.Reads)))
            diagnostics.Add(new("ReadByIdSpawn", "A particle is found by the ID that its Spawn kernel stores, and this program has no Spawn kernel."));
        if (attributes.TryGetValue(Attribute, out var type) && type != GpuType.UInt)
            diagnostics.Add(new("AttributeAbi", $"The attribute name '{Attribute}' is reserved for the Particle ID."));
    }

    /// <summary>The program of an emitter whose renderers read the ID: declared, so that Spawn stores it.</summary>
    public static GpuProgram Keep(GpuProgram program) => program.Attributes.Any(attribute => attribute.Id == Attribute) ? program
        : program with { Attributes = [.. program.Attributes, new(Attribute, GpuType.UInt)] };

    /// <summary>Spawn stores the number that a later kernel or a Render Graph (<see cref="Keep"/>) reads.</summary>
    public static GpuProgram Lower(GpuProgram program)
    {
        static bool Reads(GpuNode node) => node.Op == GpuOp.ReadUniform && node.Uniform == Uniform;
        if (program.Attributes.All(attribute => attribute.Id != Attribute) && !program.Kernels.Any(kernel => kernel.Stage == KernelStage.Update && kernel.Nodes.Any(Reads) ||
            kernel.Nodes.Any(GpuRememberedAttributes.Reads))) return program;
        var spawn = program.Flow.FirstOrDefault(flow => flow.Kind == FlowKind.Spawn)?.Kernel;
        return program with
        {
            Attributes = [.. program.Attributes.Where(attribute => attribute.Id != Attribute), new(Attribute, GpuType.UInt)],
            Kernels = program.Kernels.Select(kernel =>
            {
                if (kernel.Id != spawn) return kernel;
                var builder = new GpuKernelBuilder(kernel, "__particleId_");
                var number = builder.Uniform(WholeUniform, GpuType.UInt);
                return kernel with { Nodes = builder.Nodes, Writes = [.. kernel.Writes, new AttributeWrite(builder.Id(), Attribute, number)] };
            }).ToList()
        };
    }
}
