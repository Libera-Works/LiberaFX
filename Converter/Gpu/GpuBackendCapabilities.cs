using System.Collections.Frozen;

namespace LiberaFx.Converter.Gpu;

public enum GpuBackendInput { RegisterPackets, GeneratedShader }

public sealed class GpuBackendCapabilities
{
    private const ulong Budget = 256UL * 1024 * 1024;
    // Ease (48, #99), Decompose Transform (66, #182), the Fast ops (70-76, #144; #252) and CurveLut (77, #270) are in the shared interpreter
    // (GpuInterpreterCore.lsl) for every engine; Emit Event (69, #175) is in GpuParticle.lsl for every engine.
    private static readonly GpuInstructionOpcode[] V1Operations =
        Enum.GetValues<GpuInstructionOpcode>().Where(opcode => (uint)opcode <= 43 || (uint)opcode is >= 70 and <= 76)
            .Append(GpuInstructionOpcode.Ease).Append(GpuInstructionOpcode.DecomposeTransform).Append(GpuInstructionOpcode.CurveLut).ToArray();

    // Fields (#82) are implemented on Unreal first; Unity and Godot report them as unsupported.
    public static GpuBackendCapabilities Unreal { get; } = new("unreal-lgpk", GpuBackendInput.RegisterPackets, 1,
        [.. V1Operations, GpuInstructionOpcode.SampleField, GpuInstructionOpcode.FieldInside, GpuInstructionOpcode.WorldField,
            GpuInstructionOpcode.SceneDepth, GpuInstructionOpcode.SceneCollide,
            GpuInstructionOpcode.PointSetSample, GpuInstructionOpcode.PointSetRead, GpuInstructionOpcode.PointSetCount, GpuInstructionOpcode.EmitEvent],
        [ResourceKind.Texture2D, ResourceKind.FlowMap2D, ResourceKind.Field2D, ResourceKind.SceneDepth], GpuEncodedKernel.MaxRegisterWords, Budget);
    public static GpuBackendCapabilities Unity { get; } = new("unity-compute", GpuBackendInput.GeneratedShader, 1,
        [.. V1Operations, GpuInstructionOpcode.EmitEvent], [ResourceKind.Texture2D, ResourceKind.FlowMap2D], null, Budget);
    public static GpuBackendCapabilities Godot { get; } = new("godot-lgpk", GpuBackendInput.RegisterPackets, 1,
        [.. V1Operations, GpuInstructionOpcode.EmitEvent], [ResourceKind.Texture2D, ResourceKind.FlowMap2D], GpuEncodedKernel.MaxRegisterWords, Budget);

    public string Id { get; }
    public GpuBackendInput Input { get; }
    public int AbiVersion { get; }
    public IReadOnlySet<GpuInstructionOpcode> Opcodes { get; }
    public IReadOnlySet<ResourceKind> Resources { get; }
    /// <summary>#225: register words per particle (packet header word 4) a register-packet backend accepts.</summary>
    public uint? MaxRegisters { get; }
    public ulong MaxWorkBytes { get; }

    public GpuBackendCapabilities(string id, GpuBackendInput input, int abiVersion,
        IEnumerable<GpuInstructionOpcode> opcodes, IEnumerable<ResourceKind> resources,
        uint? maxRegisters, ulong maxWorkBytes)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(id);
        if (!Enum.IsDefined(input) || abiVersion < 1 || maxWorkBytes == 0 ||
            (input == GpuBackendInput.RegisterPackets) != maxRegisters.HasValue)
        {
            throw new ArgumentException("Invalid GPU backend capability profile.");
        }

        Id = id;
        Input = input;
        AbiVersion = abiVersion;
        Opcodes = opcodes.ToFrozenSet();
        Resources = resources.ToFrozenSet();
        MaxRegisters = maxRegisters;
        MaxWorkBytes = maxWorkBytes;
    }

    public IReadOnlyList<GpuDiagnostic> Validate(CompiledGpuProgram program)
    {
        ArgumentNullException.ThrowIfNull(program);
        var diagnostics = new List<GpuDiagnostic>();
        if (program.Version != AbiVersion)
        {
            diagnostics.Add(new("BackendAbi", $"{Id} requires GPU ABI {AbiVersion}; got {program.Version}."));
            return diagnostics.AsReadOnly();
        }

        foreach (var resource in program.Resources)
        {
            if (!Resources.Contains(resource.Kind))
            {
                diagnostics.Add(new("BackendResource", $"{Id} does not support {resource.Kind} resource '{resource.Id}'."));
            }
        }

        ulong packetBytes = 0;
        uint registerCount = 0;
        foreach (var kernel in program.RegisterKernels)
        {
            registerCount = Math.Max(registerCount, kernel.RegisterWords);
            packetBytes += CompiledRegisterKernel.HeaderBytes +
                (ulong)CompiledRegisterKernel.InstructionStride * (uint)kernel.Encoded.Instructions.Count +
                (ulong)(kernel.Encoded.Constants.Count + 3) / 4 * 16;
            if (MaxRegisters is { } limit && kernel.RegisterWords > limit)
            {
                diagnostics.Add(new("BackendRegisters", $"{Id} supports at most {limit} register words.", kernel.KernelId));
            }

            var reported = new HashSet<GpuInstructionOpcode>();
            for (var index = 0; index < kernel.Instructions.Count; index++)
            {
                var opcode = kernel.Instructions[index].Opcode;
                // #326: an engine without the project's interpreter refuses the package by the pack's name.
                if ((uint)opcode < GpuBuiltInPack.Numbers && !Opcodes.Contains(opcode) && reported.Add(opcode))
                {
                    var mapping = kernel.Mappings[index];
                    diagnostics.Add(new("BackendOpcode", $"{Id} does not support {opcode}.",
                        kernel.KernelId, mapping.NodeId, mapping.PinId, mapping.Span));
                }
            }
        }

        var bytes = program.ParticleBufferBytes + program.CustomBufferBytes + (Input == GpuBackendInput.RegisterPackets
            ? packetBytes + (ulong)program.Capacity * registerCount * 4 : 0);
        if (bytes > MaxWorkBytes)
        {
            diagnostics.Add(new("BackendBudget", $"{Id} needs {bytes} work bytes; limit is {MaxWorkBytes}."));
        }

        return diagnostics.AsReadOnly();
    }
}
