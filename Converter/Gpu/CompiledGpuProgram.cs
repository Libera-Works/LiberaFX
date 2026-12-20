using System.Collections.ObjectModel;
using System.Text.Json.Serialization;

namespace LiberaFx.Converter.Gpu;

public enum CompilationPurpose { SourceExport }
public sealed record ResourceMetadata(string Id, ResourceKind Kind, int Register, uint Width, uint Height,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] FlowMapSettings? FlowMap = null)
{
    /// <summary>Field2D slots carry the field contract the runtime samples with.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Fields.FieldDescriptor? Field { get; init; }
}
public sealed record KernelMetadata(string Id, KernelStage Stage, uint ThreadsX, uint DispatchGroupsX)
{
    public IReadOnlyList<string> FlowMapResourceIds { get; init; } = [];
}
public sealed record FlowMetadata(string Id, FlowKind Kind, string? KernelId, string? ResourceId);
public sealed record GpuCustomAttributeMetadata(string Id, Guid Key, GpuType Type, int FloatOffset);
public sealed record GpuExportMetadata
{
    /// <summary>The one metadata version (docs/design/format-versions.md; mirrors FormatVersions.GpuMetadata and
    /// liberafx::formatVersions::gpuMetadata). Every field below is always present in it.</summary>
    public const int CurrentVersion = 1;
    public int CustomFloatStride { get; init; }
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
    /// <summary>Constraint solver dispatch (#108): the engines run GpuConstraint Begin before Update, then
    /// Solve substeps x iterations times and Finish after it.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuConstraintMetadata? Constraints { get; init; }
    public int Version { get; init; } = CurrentVersion;
    public CompilationPurpose Purpose { get; init; } = CompilationPurpose.SourceExport;
    public bool RuntimeExecuted { get; init; }
    public string ProgramId { get; init; } = "";
    public string ContentHash { get; init; } = "";
    public uint Capacity { get; init; }
    public int ParticleStride { get; init; } = GpuParticleLayout.Stride;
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
    public string ContentHash { get; }
    public uint Capacity { get; }
    public ulong ParticleBufferBytes => (ulong)Capacity * ParticleAbi.Stride;
    public int CustomFloatStride => ParticleAbi.ComputeExtendedLayout(snapshot.Attributes).FloatStride;
    public ulong CustomBufferBytes => (ulong)Capacity * (uint)CustomFloatStride * sizeof(float);
    public int ParticleStride => ParticleAbi.Stride;
    public IReadOnlyList<KernelMetadata> Kernels { get; }
    public IReadOnlyList<ResourceMetadata> Resources { get; }
    public IReadOnlyList<FlowMetadata> Flow { get; }
    public IReadOnlyList<CompiledRegisterKernel> RegisterKernels { get; }
    /// <summary>The Field table World Field reads index (#82 W6-1).</summary>
    public IReadOnlyList<string> WorldFields { get; }
    /// <summary>The Point Set table Point Set reads index.</summary>
    public IReadOnlyList<string> PointSets { get; }
    /// <summary>The constraint solver contract (#108), or null.</summary>
    public GpuConstraintMetadata? Constraints => GpuConstraints.Metadata(snapshot);
    public IReadOnlyList<GpuDiagnostic> Diagnostics { get; } = Array.AsReadOnly(Array.Empty<GpuDiagnostic>());
    private readonly GpuProgram snapshot;
    /// <summary>#225: the named attributes nothing writes. They take no space and every reader gets 0.</summary>
    public IReadOnlyList<AttributeDeclaration> UnwrittenAttributes { get; }
    internal CompiledGpuProgram(GpuProgram p, string json, IReadOnlyList<AttributeDeclaration> unwritten)
    {
        UnwrittenAttributes = unwritten;
        snapshot = p; ProgramId = p.Id; Capacity = p.Capacity; CanonicalJson = json; ContentHash = GpuHash.Of(json);
        Kernels = Array.AsReadOnly(p.Kernels.Select((k, i) => new KernelMetadata(
            k.Id, k.Stage, 64, (p.Capacity + 63) / 64)
        {
            FlowMapResourceIds = Array.AsReadOnly(k.Nodes.Where(node => node.Op is GpuOp.SampleFlowMap or GpuOp.SampleField or GpuOp.FieldInside)
                .Select(node => node.Resource!).Distinct(StringComparer.Ordinal).OrderBy(id => id, StringComparer.Ordinal).ToArray())
        }).ToArray());
        var slots = GpuFieldSlots.Resources(p);
        Resources = Array.AsReadOnly(slots.Select((r, i) =>
            new ResourceMetadata(r.Id, r.Kind, i, r.Width, r.Height, r.FlowMap) { Field = r.Field }).ToArray());
        Flow = Array.AsReadOnly(p.Flow.Select(f => new FlowMetadata(f.Id, f.Kind, f.Kernel, f.Resource)).ToArray());
        var worldFields = p.WorldFields ?? GpuWorldFields.Used(p);
        WorldFields = Array.AsReadOnly(worldFields.ToArray());
        var pointSets = p.PointSets ?? GpuPointSets.Used(p);
        PointSets = Array.AsReadOnly(pointSets.ToArray());
        RegisterKernels = Array.AsReadOnly(p.Kernels.Select(k => new CompiledRegisterKernel(k, slots, p.Attributes, worldFields, pointSets, p.Seed ?? 1)).ToArray());
    }
    /// <summary>What every engine needs besides the register packets: capacity, flow, resources and
    /// emitter settings. The shaders are the shared interpreter (shader SDK module GpuParticle).</summary>
    public GpuExportMetadata GetExportMetadata()
    {
        return new()
        {
            ProgramId = ProgramId,
            EmitterMatrix = snapshot.TransformEmitterShape ||
                snapshot.Kernels.Any(k => k.Nodes.Any(n => n.Uniform?.StartsWith("emitterRow", StringComparison.Ordinal) == true)),
            EmitterDeltaMatrix = snapshot.Kernels.Any(k => k.Nodes.Any(n => n.Uniform?.StartsWith("emitterDelta", StringComparison.Ordinal) == true)),
            Version = GpuExportMetadata.CurrentVersion,
            CustomFloatStride = CustomFloatStride,
            HasSpawnRate = snapshot.SpawnRate is not null,
            CustomAttributes = CustomFloatStride > 0 ? snapshot.Attributes.Where(a => !ParticleAbi.IsBuiltinAttribute(a.Id))
                .OrderBy(a => a.Id, StringComparer.Ordinal).Select(a => new GpuCustomAttributeMetadata(a.Id, ParticleAbi.AttributeKey(a), a.Type,
                    ParticleAbi.ComputeExtendedLayout(snapshot.Attributes).Offsets[a.Id].FloatOffset)).ToArray() : null,
            UnwrittenAttributes = UnwrittenAttributes.Count > 0 ? UnwrittenAttributes.Select(a => a.Id).ToArray() : null,
            SpawnRate = snapshot.SpawnRate,
            Constraints = GpuConstraints.Metadata(snapshot),
            ContentHash = ContentHash,
            Capacity = Capacity,
            Kernels = Kernels,
            Flow = Flow,
            Resources = Resources
        };
    }
    public string ExportMetadataJson() => GpuCompiler.SerializeMetadata(GetExportMetadata());
}
