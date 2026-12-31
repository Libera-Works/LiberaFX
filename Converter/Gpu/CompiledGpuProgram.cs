using System.Collections.ObjectModel;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Ir;

namespace LiberaFx.Converter.Gpu;

public enum CompilationPurpose { SourceExport }
public sealed record ResourceMetadata(string Id, ResourceKind Kind, int Register, uint Width, uint Height);
public sealed record KernelMetadata(string Id, KernelStage Stage, uint ThreadsX, uint DispatchGroupsX);
public sealed record FlowMetadata(string Id, FlowKind Kind, string? KernelId, string? ResourceId);
public sealed record GpuCustomAttributeMetadata(string Id, Guid Key, GpuType Type, int Word);
public sealed record GpuExportMetadata
{
    /// <summary>The one metadata version (docs/design/format-versions.md; mirrors FormatVersions.GpuMetadata and
    /// liberafx::formatVersions::gpuMetadata). Every field below is always present in it.</summary>
    public const int CurrentVersion = 1;
    public bool HasSpawnRate { get; init; }
    public bool DynamicSpawnRate { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuCustomAttributeMetadata>? CustomAttributes { get; init; }
    /// <summary>#225: for reports (GpuUnwrittenReport); no engine reads it.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<string>? UnwrittenAttributes { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool EmitterMatrix { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool EmitterDeltaMatrix { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public double? SpawnRate { get; init; }
    /// <summary>Constraint solver dispatch (#108, #469): GpuConstraint Begin and the first one's links before Update, then for each
    /// Constraint Solve substeps x iterations times and Finish (from the second on, its links first).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuConstraintMetadata>? Constraints { get; init; }
    public int Version { get; init; } = CurrentVersion;
    public CompilationPurpose Purpose { get; init; } = CompilationPurpose.SourceExport;
    public bool RuntimeExecuted { get; init; }
    public string ProgramId { get; init; } = "";
    public string ContentHash { get; init; } = "";
    public uint Capacity { get; init; }
    /// <summary>The bytes of one particle in Particles (<see cref="CompiledGpuProgram.ParticleLayout"/>).</summary>
    public int ParticleStride { get; init; }
    public IReadOnlyList<KernelMetadata> Kernels { get; init; } = [];
    public IReadOnlyList<FlowMetadata> Flow { get; init; } = [];
    public IReadOnlyList<ResourceMetadata> Resources { get; init; } = [];
}
public sealed class CompiledGpuProgram
{
    public int Version => 1;
    public CompilationPurpose Purpose => CompilationPurpose.SourceExport;
    public bool RuntimeExecuted => false;
    public string ProgramId { get; }
    public string CanonicalJson { get; }
    /// <summary>Of what the simulation runs (<see cref="GpuProgramHash"/>), not of <see cref="CanonicalJson"/>.</summary>
    public string ContentHash { get; }
    public uint Capacity { get; }
    public ulong ParticleBufferBytes => (ulong)Capacity * (uint)ParticleStride;
    /// <summary>#225: what a particle holds, and where.</summary>
    public GpuParticleRecord Record { get; }
    /// <summary>Which rows of 16 bytes a particle has (GpuParticleLayout), in the header of both packets.</summary>
    public uint ParticleLayout => Record.Layout;
    public int ParticleStride => GpuParticleLayout.Bytes(ParticleLayout);
    public IReadOnlyList<KernelMetadata> Kernels { get; }
    public IReadOnlyList<ResourceMetadata> Resources { get; }
    public IReadOnlyList<FlowMetadata> Flow { get; }
    public IReadOnlyList<CompiledRegisterKernel> RegisterKernels { get; }
    /// <summary>The Field table World Field reads index (#82 W6-1).</summary>
    public IReadOnlyList<string> WorldFields { get; }
    /// <summary>The Point Set table Point Set reads index.</summary>
    public IReadOnlyList<string> PointSets { get; }
    /// <summary>#347: the names that its Emit Events number.</summary>
    public IReadOnlyList<string> EventNames { get; }
    /// <summary>The constraint solver contract (#108), one entry a Constraint, or null.</summary>
    public IReadOnlyList<GpuConstraintMetadata>? Constraints => GpuConstraints.Metadata(snapshot);
    public IReadOnlyList<GpuDiagnostic> Diagnostics { get; } = Array.AsReadOnly(Array.Empty<GpuDiagnostic>());
    private readonly GpuProgram snapshot;
    private readonly IrHead head;
    /// <summary>#225: the named attributes nothing writes. They take no space and every reader gets 0.</summary>
    public IReadOnlyList<AttributeDeclaration> UnwrittenAttributes { get; }
    internal CompiledGpuProgram(GpuProgram lowered, IReadOnlyList<GpuIrKernel> kernels, string json, IReadOnlyList<AttributeDeclaration> unwritten)
    {
        // The lists below name only what an instruction reads.
        var p = lowered with { Kernels = kernels.Select(kernel => kernel.Graph).ToList() };
        UnwrittenAttributes = unwritten;
        snapshot = p; ProgramId = p.Id; Capacity = p.Capacity; CanonicalJson = json;
        Kernels = Array.AsReadOnly(p.Kernels.Select((k, i) => new KernelMetadata(
            k.Id, k.Stage, 64, (p.Capacity + 63) / 64)).ToArray());
        head = IrHead.Of(kernels.Select(kernel => kernel.Program.Head));
        var slots = head.Has(IrUseKind.Texture, GpuSceneDepth.SlotId) ? [.. p.Resources, GpuSceneDepth.Slot] : p.Resources;
        Resources = Array.AsReadOnly(slots.Select((r, i) =>
            new ResourceMetadata(r.Id, r.Kind, i, r.Width, r.Height)).ToArray());
        Flow = Array.AsReadOnly(p.Flow.Select(f => new FlowMetadata(f.Id, f.Kind, f.Kernel, f.Resource)).ToArray());
        var worldFields = p.WorldFields ?? [.. head.Names(IrUseKind.WorldField)];
        WorldFields = Array.AsReadOnly(worldFields.ToArray());
        var pointSets = p.PointSets ?? GpuPointSets.Used(p);
        PointSets = Array.AsReadOnly(pointSets.ToArray());
        EventNames = GpuEventNames.Checked(GpuEventNames.Of(p), "this particle system");
        Record = GpuStoredAttributes.Record(p, head);
        var remembered = GpuRememberedAttributes.Of(head);
        RegisterKernels = Array.AsReadOnly(kernels.Select(k => new CompiledRegisterKernel(k, slots, Record, worldFields, pointSets, p.Seed ?? 1, EventNames, remembered, p.WorldFields is null ? null : p.WorldFieldKinds)).ToArray());
        ContentHash = GpuProgramHash.Of(Capacity, ParticleStride, RegisterKernels, Resources, Constraints);
    }
    /// <summary>The hash of the program whose packets record events (<see cref="CompiledRegisterKernel.SerializeLittleEndian"/>).</summary>
    public string ContentHashWithEvents() => GpuProgramHash.Of(Capacity, ParticleStride, RegisterKernels, Resources, Constraints, recordsEvents: true);
    /// <summary>What every engine needs besides the register packets: capacity, flow, resources and
    /// emitter settings. The shaders are the shared interpreter (shader SDK module GpuParticle).</summary>
    public GpuExportMetadata GetExportMetadata()
    {
        return new()
        {
            ProgramId = ProgramId,
            EmitterMatrix = snapshot.TransformEmitterShape ||
                head.Names(IrUseKind.Uniform).Any(name => name.StartsWith("emitterRow", StringComparison.Ordinal)),
            EmitterDeltaMatrix = head.Names(IrUseKind.Uniform).Any(name => name.StartsWith("emitterDelta", StringComparison.Ordinal)),
            Version = GpuExportMetadata.CurrentVersion,
            HasSpawnRate = snapshot.SpawnRate is not null,
            CustomAttributes = Record.Named.Count > 0 ? snapshot.Attributes.Where(a => Record.Named.ContainsKey(a.Id))
                .OrderBy(a => a.Id, StringComparer.Ordinal).Select(a => new GpuCustomAttributeMetadata(a.Id, ParticleAbi.AttributeKey(a), a.Type,
                    Record.Named[a.Id].Word)).ToArray() : null,
            UnwrittenAttributes = UnwrittenAttributes.Count > 0 ? UnwrittenAttributes.Select(a => a.Id).ToArray() : null,
            SpawnRate = snapshot.SpawnRate,
            Constraints = GpuConstraints.Metadata(snapshot),
            ContentHash = ContentHash,
            Capacity = Capacity,
            ParticleStride = ParticleStride,
            Kernels = Kernels,
            Flow = Flow,
            Resources = Resources
        };
    }
    public string ExportMetadataJson() => GpuCompiler.SerializeMetadata(GetExportMetadata());
}
