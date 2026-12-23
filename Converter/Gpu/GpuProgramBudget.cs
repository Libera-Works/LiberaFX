namespace LiberaFx.Converter.Gpu;

/// <summary>
/// What a compiled program may use, on every engine alike. There is no list of operations per engine (#392): every engine
/// runs the one interpreter generated from Core/Shared/Shaders/GpuParticle, Tools/Write-VmOperations.py --check holds its
/// cases to <see cref="GpuInstructionOpcode"/>, and Core refuses a package with an instruction the engine does not have.
/// What a renderer of an engine cannot draw is in its engine definition (docs/design/target-renderers.md).
/// </summary>
public static class GpuProgramBudget
{
    /// <summary>Particles, custom attributes, registers and packets of one program (limit gpu-work-budget).</summary>
    public const ulong MaxWorkBytes = 256UL * 1024 * 1024;

    public static IReadOnlyList<GpuDiagnostic> Check(CompiledGpuProgram program)
    {
        ArgumentNullException.ThrowIfNull(program);
        var diagnostics = new List<GpuDiagnostic>();
        ulong packetBytes = 0;
        uint registerWords = 0;
        foreach (var kernel in program.RegisterKernels)
        {
            registerWords = Math.Max(registerWords, kernel.RegisterWords);
            packetBytes += CompiledRegisterKernel.HeaderBytes +
                (ulong)CompiledRegisterKernel.InstructionStride * (uint)kernel.Encoded.Instructions.Count +
                (ulong)(kernel.Encoded.Constants.Count + 3) / 4 * 16;
            if (kernel.RegisterWords > GpuEncodedKernel.MaxRegisterWords)
                diagnostics.Add(new("RegisterWords", $"Kernel '{kernel.KernelId}' needs {kernel.RegisterWords} register words; " +
                    $"the limit is {GpuEncodedKernel.MaxRegisterWords}.", kernel.KernelId));
        }

        var bytes = program.ParticleBufferBytes + program.CustomBufferBytes + packetBytes + (ulong)program.Capacity * registerWords * 4;
        if (bytes > MaxWorkBytes)
            diagnostics.Add(new("WorkBudget", $"The program needs {bytes} work bytes; the limit is {MaxWorkBytes}."));
        return diagnostics.AsReadOnly();
    }
}
