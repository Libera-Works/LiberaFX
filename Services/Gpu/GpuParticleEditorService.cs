using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using LibraGpu.Core;
using LibraGpu.Core.Fields;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Sprite;
#if !LIBERAFX_CONVERTER
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
#endif

namespace LiberaFx.Services.Gpu;

public sealed record GpuPosition(double X, double Y);
public sealed record GpuTextDraft(string Text, List<GpuDiagnostic> Diagnostics);
/// <summary>GPU sprite renderer types, matching the CPU Sprite and Sprite Animation renderers.</summary>
public enum GpuSpriteRenderer { Sprite, SpriteAnimation }
/// <summary>Per sprite step settings. Sprite animation data is used only by the Sprite Animation renderer.</summary>
public sealed record GpuRendererSettings(string Material = "builtin:unlit-alpha", double SizeScale = 1,
    SpriteAnimationData? SpriteAnimation = null, SpriteCompositionData? SpriteComposition = null,
    GpuSpriteRenderer Renderer = GpuSpriteRenderer.Sprite)
{
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Name { get; init; }
}
public sealed record GpuGeneratedTextureConsumer(Guid TargetNodeId, string ParameterId, string OutputId = "ColorOutput");
public sealed record GpuEditorState
{
    public GpuProgram Program { get; init; } = GpuSamples.CreateEmitter();
    public Dictionary<string, GpuPosition> Positions { get; init; } = [];
    public Dictionary<string, GpuTextDraft> Drafts { get; init; } = [];
    public Dictionary<string, string> ResourceAssetPaths { get; init; } = [];
    public Dictionary<string, GpuRendererSettings> RendererSettings { get; init; } = [];
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Fluid2DSettings? Fluid2D { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuRendererSettings? FluidRenderer { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Dictionary<string, GeneratedGpuResourceReference>? GeneratedResources { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public bool? FluidAutomaticPlane { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuGeneratedTextureConsumer>? GeneratedConsumers { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuResourcePlan? ResourcePlanDraft { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? RibbonMode { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuRibbonWidthProfile? RibbonWidthProfile { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuRibbonWidthWave? RibbonWidthWave { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuRibbonTrailSettings? RibbonTrail { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? RibbonRendererName { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? SharedSpriteRendererName { get; init; }
}

public sealed record GpuEdit
{
    public string Action { get; init; } = "";
    public string? KernelId { get; init; }
    public GpuNode? Node { get; init; }
    public string? NodeId { get; init; }
    public string? SourceId { get; init; }
    public int Input { get; init; }
    public GpuPosition? Position { get; init; }
    public AttributeDeclaration? Attribute { get; init; }
    public AttributeWrite? Write { get; init; }
    public FlowStep? Flow { get; init; }
    public KernelGraph? Kernel { get; init; }
    public string? Text { get; init; }
    public uint? Capacity { get; init; }
    public uint? InitialBurst { get; init; }
    public double? SpawnRate { get; init; }
    public ResourceDeclaration? Resource { get; init; }
    public string? AssetPath { get; init; }
    public string? Material { get; init; }
    public double? SizeScale { get; init; }
    public GpuSpriteRenderer? SpriteRenderer { get; init; }
    public Fluid2DSettings? Fluid2D { get; init; }
    public GeneratedGpuResourceReference? GeneratedResource { get; init; }
    public bool? AutomaticPlane { get; init; }
    public Fluid2DForceNode? FluidForce { get; init; }
    public GpuGeneratedTextureConsumer? GeneratedConsumer { get; init; }
    /// <summary>field-add / field-update (matched by id) / field-remove (by id).</summary>
    public FieldDescriptor? Field { get; init; }
}

/// <summary>Portable program plus non-portable authoring state, committed as one CPU undo command.</summary>
public static class GpuParticleEditorService
{
    public static readonly GraphNodeKind Kind = new("GpuParticle");
    /// <summary>Fluid 2D node (#82): a field provider sharing the GPU workspace storage.</summary>
    public static readonly GraphNodeKind FluidKind = new("Fluid2D");
    public const string ParameterId = "gpuState";
    public const int MaxStateBytes = 8 * 1024 * 1024;
    internal static bool SharedRibbonExportAvailable => true;
    public static readonly JsonSerializerOptions Json = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        Converters = { new JsonStringEnumConverter() },
        MaxDepth = 32,
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow
    };

    public static IReadOnlyList<NodeParameterSnapshot>? RemapReferences(GraphNodeSnapshot node,
        IReadOnlyDictionary<Guid, Guid> ids, bool cloneRendererIdentity = false)
    {
        if (!IsGpu(node.Kind)) return node.Parameters;
        var state = ReadState(node);
        var cloneShared = cloneRendererIdentity && ids.ContainsKey(node.Id) && state.Program.SharedTopology is not null;
        var topologyId = cloneShared ? Guid.NewGuid() : state.Program.SharedTopology?.Id;
        var mapped = state with
        {
            Program = MapFieldProviders(cloneRendererIdentity && ids.ContainsKey(node.Id) ? state.Program with
            {
                SharedTopology = cloneShared ? state.Program.SharedTopology! with { Id = topologyId!.Value } : state.Program.SharedTopology,
                Flow = state.Program.Flow.Select(flow => flow.RendererId is not null &&
                    (flow.Kind == FlowKind.RenderRibbon || cloneShared && flow.Kind == FlowKind.RenderSprite)
                    ? flow with { RendererId = Guid.NewGuid(), TopologyId = cloneShared ? topologyId : flow.TopologyId }
                    : flow).ToList()
            } : state.Program, ids),
            GeneratedResources = state.GeneratedResources?.ToDictionary(pair => pair.Key,
                pair => ids.TryGetValue(pair.Value.ProducerNodeId, out var replacement)
                    ? pair.Value with { ProducerNodeId = replacement } : pair.Value),
            GeneratedConsumers = state.GeneratedConsumers?.Where(consumer => ids.ContainsKey(consumer.TargetNodeId))
                .Select(consumer => consumer with { TargetNodeId = ids[consumer.TargetNodeId] }).ToArray()
        };
        return (node.Parameters ?? []).Where(parameter => parameter.Id != ParameterId)
            .Append(new NodeParameterSnapshot(ParameterId, "gpuState", JsonSerializer.SerializeToElement(mapped, Json))).ToArray();
    }

    public static bool IsGpu(GraphNodeKind kind) => kind == Kind || kind == FluidKind;
    public static bool IsFluid(GraphNodeKind kind) => kind == FluidKind;
    // Field providers keep their references when copied or pasted with their consumers.
    private static GpuProgram MapFieldProviders(GpuProgram program, IReadOnlyDictionary<Guid, Guid> ids) =>
        program.Fields is not { Count: > 0 } fields ? program : program with
        {
            Fields = fields.Select(field => field.Provider is { } provider && ids.TryGetValue(provider.ProducerNodeId, out var replacement)
                ? field with { Provider = provider with { ProducerNodeId = replacement } } : field).ToList()
        };
    public static string RendererTypeName(GpuEditorState state, FlowStep flow) =>
        flow.Kind == FlowKind.RenderSprite && state.Program.SharedTopology is null &&
        state.RendererSettings.GetValueOrDefault(flow.Id)?.Renderer == GpuSpriteRenderer.SpriteAnimation
            ? "GPU Sprite Animation Renderer" : RendererTypeName(flow.Kind);
    public static string RendererTypeName(FlowKind kind) => kind switch
    {
        FlowKind.RenderSprite => "GPU Sprite Renderer",
        FlowKind.RenderRibbon => "GPU Ribbon Renderer",
        _ => kind.ToString()
    };
    public static string? RendererName(GpuEditorState state, FlowStep flow) => flow.Kind switch
    {
        FlowKind.RenderRibbon => state.RibbonRendererName,
        FlowKind.RenderSprite => state.Program.SharedTopology is not null ? state.SharedSpriteRendererName :
            state.RendererSettings.GetValueOrDefault(flow.Id)?.Name,
        _ => null
    };
    public static string RendererDisplayName(GpuEditorState state, FlowStep flow) =>
        RendererName(state, flow) is { } name && name != flow.Id
            ? $"{RendererTypeName(state, flow)} · {name}" : RendererTypeName(state, flow);
    public static GraphNodeDefinition WithRendererMaterialLabels(GraphNodeDefinition definition,
        IReadOnlyList<NodeParameterSnapshot>? parameters)
    {
        if (!IsGpu(definition.Kind)) return definition;
        var state = ReadState(parameters, Guid.Empty);
        if (state.Fluid2D is not null) return definition;
        var renderers = state.Program.Flow.Where(flow => flow.Kind == FlowKind.RenderSprite).ToArray();
        if (renderers.Length == 0)
            renderers = state.Program.Flow.Where(flow => flow.Kind == FlowKind.RenderRibbon).ToArray();
        if (renderers.Length == 0) return definition;
        var label = string.Join(" / ", renderers.Select(flow => RendererDisplayName(state, flow))) + ": Material";
        return definition with { InputPorts = definition.InputPorts?.Select(port => port.Id == "proceduralMaterial"
            ? port with { Name = label, DisplayNameKey = null, ToolTip = label } : port).ToArray() };
    }
    internal static FlowStep NewPrivateRibbonRenderer(string id) =>
        new() { Id = id, Kind = FlowKind.RenderRibbon, RendererId = Guid.NewGuid() };
    public static bool ContainsPrivateRibbonSource(GraphSnapshot graph) => graph.Nodes.Any(node =>
        IsGpu(node.Kind) && ReadState(node).Program.Version is 2 or 3 ||
        node.ChildGraph is { } child && ContainsPrivateRibbonSource(child));
    public static bool ContainsSharedTopology(GraphSnapshot graph) => graph.Nodes.Any(node =>
        IsGpu(node.Kind) && ReadState(node).Program.Version == 3 ||
        node.ChildGraph is { } child && ContainsSharedTopology(child));
    public static bool ContainsCrossRibbonSource(GraphSnapshot graph) => graph.Nodes.Any(node =>
        IsGpu(node.Kind) && ReadState(node).RibbonMode == "Cross" ||
        node.ChildGraph is { } child && ContainsCrossRibbonSource(child));
    public static bool ContainsRibbonWidthProfile(GraphSnapshot graph) => graph.Nodes.Any(node =>
        IsGpu(node.Kind) && ReadState(node).RibbonWidthProfile is not null ||
        node.ChildGraph is { } child && ContainsRibbonWidthProfile(child));
    public static bool ContainsRibbonTrail(GraphSnapshot graph) => graph.Nodes.Any(node =>
        IsGpu(node.Kind) && ReadState(node).RibbonTrail is not null ||
        node.ChildGraph is { } child && ContainsRibbonTrail(child));
#if !LIBERAFX_CONVERTER
    public static GpuEditorState ReadState(GraphNodeViewModel node) => IsGpu(node.Definition.Kind)
        ? ReadState(node.Parameters, node.Id, node.Definition.Kind) : throw new ArgumentException("Node is not a GPU Particle.");
#endif
    public static GpuEditorState ReadState(GraphNodeSnapshot node) => IsGpu(node.Kind)
        ? ReadState(node.Parameters, node.Id, node.Kind) : throw new ArgumentException("Node is not a GPU Particle.");
    internal static GpuEditorState WithEmissionDefaults(GpuEditorState state, GraphSnapshot? child) =>
        ParticleEmission.TryStaticDefaults(child, out var rate, out var burst)
            ? state with { Program = state.Program with { SpawnRate = rate, InitialBurst = burst == 0 ? null : burst } } : state;
#if !LIBERAFX_CONVERTER
    public static IReadOnlyList<NodeParameterSnapshot> InitialParameters(Guid id, GraphNodeKind? kind = null)
    {
        var state = InitialState(id, kind ?? Kind);
        var program = state.Program;
        var positions = program.Kernels.SelectMany(GpuGraphLayout.CreatePositions).ToDictionary();
        return [new(ParameterId, "gpuState", JsonSerializer.SerializeToElement(state with { Positions = positions }, Json))];
    }
#endif
    private static GpuEditorState InitialState(Guid id, GraphNodeKind kind) => IsFluid(kind) ? new()
    {
        Fluid2D = new(),
        FluidRenderer = new(Fluid2DPresets.RendererMaterial(Fluid2DModel.Smoke), 1)
    } : new()
    {
        Program = GpuSamples.CreateEmitter() with { Id = "gpu_" + id.ToString("N") },
        ResourceAssetPaths = new() { ["billboardTexture"] = "builtin:white" },
        RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) }
    };
    internal static GpuEditorState ReadState(IReadOnlyList<NodeParameterSnapshot>? parameters, Guid id, GraphNodeKind? kind = null)
    {
        var value = parameters?.FirstOrDefault(p => p.Id == ParameterId)?.Value;
        if (value is null || value.Value.GetRawText() == "{}")
            return InitialState(id, kind ?? Kind);
        if (!IsStateValue(value.Value)) throw new InvalidDataException("Invalid GPU workspace state.");
        return value.Value.Deserialize<GpuEditorState>(Json)!;
    }
#if !LIBERAFX_CONVERTER
    public static GpuProgram ReadProgram(GraphNodeViewModel node) => ReadState(node).Program;
#endif
    public static GpuProgram ReadProgram(GraphNodeSnapshot node) => ReadState(node).Program;

    public static GpuTopologyGraphPlan? CompileTopologyGraphPlan(GraphNodeSnapshot node)
    {
        var state = ReadState(node);
        var dag = ParticleTopologyGraph.ReadEffective(node.Parameters);
        if (dag is null || dag.Nodes.Count == 0) return null;
        var specs = dag.Nodes.Select(n => new GpuTopologyGraphNodeSpec(
            n.TopologyId,
            (GpuTopologyPassKind)(int)n.Kind,
            n.ParentTopologyIds,
            n.Settings?.SpatialSettings?.Radius ?? n.Settings?.ShortestPathSettings?.Radius ?? n.Settings?.NeighborPropagationSettings?.Radius ?? 100.0,
            n.Settings?.SpatialSettings?.MaxNeighbors ?? n.Settings?.ShortestPathSettings?.MaxNeighbors ?? n.Settings?.NeighborPropagationSettings?.MaxNeighbors ?? 4,
            8,
            n.Settings?.TrailSettings?.MaxPoints ?? 16)).ToArray();
        return GpuTopologyGraphCompiler.Compile(state.Program.Capacity, specs);
    }
    public static bool IsStateValue(JsonElement value)
    {
        if (value.ValueKind != JsonValueKind.Object || Encoding.UTF8.GetByteCount(value.GetRawText()) > MaxStateBytes)
            return false;
        if (value.GetRawText() == "{}") return true;
        try
        {
            if (!GpuRibbonWidthValidation.ValidShape(value)) return false;
            if (value.TryGetProperty("program", out var programJson) && programJson.ValueKind == JsonValueKind.Object)
            {
                var fields = programJson.EnumerateObject().ToArray();
                if (fields.Count(field => field.Name == "sharedTopology") > 1) return false;
                if (programJson.TryGetProperty("sharedTopology", out var topologyJson) && topologyJson.ValueKind != JsonValueKind.Null)
                {
                    if (topologyJson.ValueKind != JsonValueKind.Object) return false;
                    var topologyFields = topologyJson.EnumerateObject().ToArray();
                    if (topologyFields.Length != 2 || topologyFields.Select(field => field.Name).Distinct(StringComparer.Ordinal).Count() != 2 ||
                        topologyFields.Any(field => field.Name is not ("id" or "name"))) return false;
                }
                if (programJson.TryGetProperty("flow", out var flowJson) && flowJson.ValueKind == JsonValueKind.Array &&
                    flowJson.EnumerateArray().Any(flow => flow.ValueKind == JsonValueKind.Object &&
                        flow.EnumerateObject().Count(field => field.Name == "topologyId") > 1))
                    return false;
            }
            var state = value.Deserialize<GpuEditorState>(Json);
            if (state is null || state.Program is null || state.Program.Kernels is null ||
                state.Program.Attributes is null || state.Program.Flow is null || state.Program.Resources is null ||
                state.Positions is null || state.Drafts is null || state.ResourceAssetPaths is null ||
                state.RendererSettings is null)
                return false;
            if (state.RendererSettings.Values.Any(renderer => renderer is null || renderer.Name is { } name &&
                (string.IsNullOrWhiteSpace(name) || name.Length > 128 || name.Any(char.IsControl)))) return false;
            if (state.Fluid2D is { } fluid)
            {
                Fluid2DCompiler.Validate(fluid);
            }
            if (state.ResourcePlanDraft is { } plan)
            {
                _ = GpuResourcePlanCompiler.Serialize(plan);
            }
            if (state.GeneratedResources is { } generated &&
                (generated.Count > 64 || generated.Any(pair => pair.Key is not { Length: > 0 and <= 128 } ||
                    pair.Value is null || pair.Value.ProducerNodeId == Guid.Empty ||
                    pair.Value.OutputId is not { Length: > 0 and <= 64 } || state.ResourceAssetPaths.ContainsKey(pair.Key))))
                return false;
            if (state.GeneratedConsumers is { } consumers && (consumers.Count > 64 || consumers.Any(consumer =>
                consumer is null || consumer.TargetNodeId == Guid.Empty || consumer.ParameterId is not { Length: > 0 and <= 256 } ||
                consumer.OutputId is not ("DyeOutput" or "ColorOutput" or "FieldOutput"))))
                return false;
            if (state.Program.Fields is { } declaredFields && (declaredFields.Count > 64 || declaredFields.Any(field => field is null) ||
                FieldContract.ValidateAll(declaredFields).Count > 0))
                return false;
            if (state.FluidRenderer is { } renderer &&
                (renderer.Material != Fluid2DPresets.RendererMaterial(state.Fluid2D?.Model ?? Fluid2DModel.Smoke) || !double.IsFinite(renderer.SizeScale) ||
                    renderer.SizeScale <= 0 || renderer.SizeScale > 10000))
            {
                return false;
            }
            var p = state.Program;
            var shared = p.Version == 3;
            var ribbonIds = p.Flow.Where(f => f is not null && f.Kind == FlowKind.RenderRibbon)
                .Select(f => f.RendererId).ToArray();
            if (state.RibbonWidthProfile is { } widthProfile)
                GpuRibbonWidthValidation.Validate(widthProfile, state.RibbonWidthWave);
            else if (state.RibbonWidthWave is not null) return false;
            if (state.RibbonTrail is { } trail)
                GpuRibbonWidthValidation.ValidateTrail(trail, p.Capacity);
            if (p.Id is not { Length: > 0 and <= 128 } || p.Capacity == 0 ||
                state.RibbonRendererName is { } displayName &&
                    (displayName.Length is < 1 or > 128 || string.IsNullOrWhiteSpace(displayName) ||
                     p.Version is not (2 or 3) || ribbonIds.Length != 1) ||
                state.SharedSpriteRendererName is { } spriteName &&
                    (spriteName.Length is < 1 or > 128 || string.IsNullOrWhiteSpace(spriteName) ||
                     spriteName.Any(char.IsControl) || !shared) ||
                state.RibbonMode is not (null or "Cross") ||
                state.RibbonMode == "Cross" && (p.Version is not (2 or 3) || ribbonIds.Length != 1) ||
                state.RibbonWidthProfile is not null && (p.Version is not (2 or 3) || ribbonIds.Length != 1) ||
                state.RibbonTrail is not null && (p.Version is not (2 or 3) || ribbonIds.Length != 1) ||
                ribbonIds.Any(id => id is null || id == Guid.Empty) ||
                ribbonIds.Distinct().Count() != ribbonIds.Length ||
                p.Flow.Any(f => f is not null && f.Kind != FlowKind.RenderRibbon &&
                    !(shared && f.Kind == FlowKind.RenderSprite) && f.RendererId is not null) ||
                (ribbonIds.Length > 0 && p.Version is not (2 or 3)) ||
                (shared ? p.SharedTopology is not { Id: var topologyId, Name: var topologyName } ||
                    topologyId == Guid.Empty || topologyName is not { Length: > 0 and <= 128 } ||
                    string.IsNullOrWhiteSpace(topologyName) || topologyName.Any(char.IsControl) ||
                    p.Flow.Count != 4 || p.Flow.Any(flow => flow is null) || p.Flow[2].Kind != FlowKind.RenderRibbon ||
                    p.Flow[3].Kind != FlowKind.RenderSprite || p.Flow[3].RendererId is null || p.Flow[3].RendererId == Guid.Empty ||
                    p.Flow[2].RendererId == p.Flow[3].RendererId || p.Flow[2].RendererId == topologyId ||
                    p.Flow[3].RendererId == topologyId || p.Flow[2].TopologyId != topologyId ||
                    p.Flow[3].TopologyId != topologyId || p.Flow.Take(2).Any(flow => flow.TopologyId is not null)
                    : p.SharedTopology is not null || p.Flow.Any(flow => flow is not null && flow.TopologyId is not null)) ||
                (ulong)p.Capacity * ParticleAbi.Stride > new GpuLimits().MaxParticleBytes ||
                p.Kernels.Count > 64 || p.Flow.Count > 128 || p.Resources.Count > 64 || p.Attributes.Count > 64 ||
                p.Attributes.Any(a => a is null || a.Id is not { Length: > 0 and <= 128 } || !Enum.IsDefined(a.Type)) ||
                p.Flow.Any(f => f is null || f.Id is not { Length: > 0 and <= 128 } || !Enum.IsDefined(f.Kind) ||
                    f.Kernel is { Length: > 128 } || f.Resource is { Length: > 128 } ||
                    f.SpawnShape is { } shape && (!Enum.IsDefined(shape.Kind) || shape.HalfExtents is null ||
                        shape.HalfExtents.Count != 3 || shape.HalfExtents.Any(value => !double.IsFinite(value)) ||
                        !double.IsFinite(shape.Radius))) ||
                p.Resources.Any(r => r is null || r.Id is not { Length: > 0 and <= 128 } || !Enum.IsDefined(r.Kind) ||
                    (r.Kind == ResourceKind.FlowMap2D) != (r.FlowMap is not null) ||
                    r.FlowMap is { } flowMap && (!Enum.IsDefined(flowMap.AxisU) || !Enum.IsDefined(flowMap.AxisV) ||
                        !double.IsFinite(flowMap.WorldMinimumU) || !double.IsFinite(flowMap.WorldMaximumU) ||
                        !double.IsFinite(flowMap.WorldMinimumV) || !double.IsFinite(flowMap.WorldMaximumV) || !Enum.IsDefined(flowMap.Encoding) || !Enum.IsDefined(flowMap.Coordinates))) ||
                p.Kernels.Any(k => k is null || k.Id is not { Length: > 0 and <= 128 } ||
                    !Enum.IsDefined(k.Stage) ||
                    k.Nodes is null || k.Writes is null || k.Nodes.Count > 4096 || k.Writes.Count > 4096 ||
                    k.Nodes.Any(n => n is null || n.Id is not { Length: > 0 and <= 128 } ||
                        n.Inputs is null || n.Value is null || n.Inputs.Count > 4 || n.Value.Count > 4 ||
                        !Enum.IsDefined(n.Op) || !Enum.IsDefined(n.Type) ||
                        n.Attribute is { Length: > 128 } || n.Uniform is { Length: > 128 } || n.Resource is { Length: > 128 } ||
                        n.Inputs.Any(s => s is null || s.Length > 128) ||
                        n.Value.Any(v => !double.IsFinite(v))) ||
                    k.Writes.Any(w => w is null || w.Id is not { Length: > 0 and <= 128 } ||
                        w.Attribute is not { Length: > 0 and <= 128 } || w.Value is not { Length: > 0 and <= 128 }) ||
                    k.Nodes.Select(n => n.Id).Distinct().Count() != k.Nodes.Count) ||
                p.Kernels.Select(k => k.Id).Distinct().Count() != p.Kernels.Count ||
                state.Positions.Count > 262144 || state.Positions.Any(x =>
                    x.Value is null || !double.IsFinite(x.Value.X) || !double.IsFinite(x.Value.Y)) ||
                state.Drafts.Count > 64 || state.Drafts.Any(d => d.Value is null ||
                    d.Value.Text is null || d.Value.Diagnostics is null || d.Value.Diagnostics.Any(d => d is null) ||
                    d.Value.Text.Length > 1024 * 1024) ||
                state.ResourceAssetPaths.Count > 64 || state.ResourceAssetPaths.Any(r => r.Value is null || r.Value.Length > 4096) ||
                state.RendererSettings.Count > 128 || state.RendererSettings.Any(r =>
                    r.Value is null || r.Key.Length > 128 ||
                    r.Value.Material is not ("builtin:unlit-alpha" or "builtin:unlit-additive") ||
                    !double.IsFinite(r.Value.SizeScale) || r.Value.SizeScale is <= 0 or > 10000 ||
                    !Enum.IsDefined(r.Value.Renderer)))
                return false;
            return true;
        }
        catch (Exception e) when (e is JsonException or NotSupportedException or ArgumentException or InvalidDataException or GpuValidationException) { return false; }
    }

#if !LIBERAFX_CONVERTER
    public static GraphNodeViewModel Create(GraphWorkspaceViewModel graph, double x = 80, double y = 80)
    {
        if (!double.IsFinite(x) || !double.IsFinite(y)) throw new ArgumentException("GPU node coordinates must be finite.");
        return graph.CreateNode(Kind, x, y);
    }

    public static GraphNodeViewModel CreateFluid(GraphWorkspaceViewModel graph, double x = 80, double y = 80)
    {
        if (!double.IsFinite(x) || !double.IsFinite(y)) throw new ArgumentException("Fluid node coordinates must be finite.");
        return graph.CreateNode(FluidKind, x, y);
    }
#endif

    public static IReadOnlyList<ResourceDeclaration> BillboardTextures(GpuEditorState state)
    {
        if (state.Fluid2D is not null)
        {
            return [];
        }
        var ids = state.Program.Flow.Where(f => f.Kind == FlowKind.RenderSprite)
            .Select(f => f.Resource).ToHashSet();
        return state.Program.Resources.Where(r => r.Kind == ResourceKind.Texture2D && ids.Contains(r.Id)).ToArray();
    }
    public static IEnumerable<ResourceDeclaration> TextureResources(GpuEditorState state) =>
        state.Fluid2D is null ? state.Program.Resources.Where(resource =>
            resource.Kind is ResourceKind.Texture2D or ResourceKind.FlowMap2D) : [];

#if !LIBERAFX_CONVERTER
    public static void AssignBillboardTexture(GraphWorkspaceViewModel graph, GraphNodeViewModel node, EngineAsset asset)
    {
        if (asset.AssetClass != "texture") throw new ArgumentException("Select a texture asset.");
        PreviewAssetStore.ValidateAssetPath(asset.Path);
        var resources = BillboardTextures(ReadState(node));
        if (resources.Count != 1) throw new InvalidOperationException("Select the texture resource inside the GPU workspace.");
        AssignTextureResource(graph, node, asset, resources[0].Id);
    }

    public static void AssignTextureResource(GraphWorkspaceViewModel graph, GraphNodeViewModel node,
        EngineAsset asset, string resourceId)
    {
        if (!graph.Nodes.Contains(node)) throw new ArgumentException("Select a node in the active graph.");
        if (asset.AssetClass != "texture") throw new ArgumentException("Select a texture asset.");
        PreviewAssetStore.ValidateAssetPath(asset.Path);
        var resource = ReadState(node).Program.Resources.SingleOrDefault(resource =>
            resource.Id == resourceId && (resource.Kind is ResourceKind.Texture2D or ResourceKind.FlowMap2D))
            ?? throw new ArgumentException("Select an existing texture resource.");
        Apply(graph, node.Id, [new() { Action = "resource", Resource = resource, AssetPath = asset.Path }]);
    }

#endif
    public static IReadOnlyList<GpuDiagnostic> Diagnostics(GpuEditorState state)
    {
        if (state.ResourcePlanDraft is { } draft)
        {
            try
            {
                GpuResourcePlanCompiler.Compile(draft);
                if (!ResourcePlanRuntimeSupported(state))
#if LIBERAFX_CONVERTER
                    return [new("ResourcePlanRuntimeUnsupported", "This resource plan is not supported by the current engine adapters. Restore the built-in plan before playback.")];
#else
                    return [new("ResourcePlanRuntimeUnsupported", LocalizationService.Shared.Get("Fluid.ResourcePlanRuntimeUnsupported"))];
#endif
            }
            catch (GpuValidationException error) { return error.Diagnostics; }
        }
        if (state.Fluid2D is { } fluid)
        {
            try
            {
                Fluid2DCompiler.Validate(fluid);
                GpuResourcePlanCompiler.Compile(Fluid2DCompiler.ResourcePlan(fluid));
                var renderer = state.FluidRenderer ?? new(Fluid2DPresets.RendererMaterial(fluid.Model), 1);
                if (renderer.Material != Fluid2DPresets.RendererMaterial(fluid.Model) || !double.IsFinite(renderer.SizeScale) ||
                    renderer.SizeScale <= 0 || renderer.SizeScale > 10000)
                {
                    return [new("FluidRenderer", "2D fluid rendering requires the selected model's built-in renderer and a positive scale up to 10000.")];
                }
                return [];
            }
            catch (GpuValidationException e)
            {
                return e.Diagnostics;
            }
            catch (ArgumentException e)
            {
                return [new("FluidSettings", e.Message)];
            }
        }
        if (state.Program.Version is 2 or 3)
        {
            try
            {
                _ = GpuCompiler.CompilePrivateRibbon(state.Program);
                return state.Drafts.SelectMany(d => d.Value.Diagnostics).ToArray();
            }
            catch (GpuValidationException error)
            {
                return error.Diagnostics.Concat(state.Drafts.SelectMany(d => d.Value.Diagnostics)).ToArray();
            }
        }
        return GpuCompiler.Validate(state.Program).Concat(state.Drafts.SelectMany(d => d.Value.Diagnostics)).ToArray();
    }

#if !LIBERAFX_CONVERTER
    public static void EnableRibbonDiagnostic(GraphWorkspaceViewModel graph, Guid container)
    {
        var node = graph.GetNode(container);
        if (!(graph.IsRootGraph || graph.ContainingSpawnable is not null) || !IsGpu(node.Definition.Kind) || graph.IsReadOnly || node.IsLocked ||
            node.IsParameterLocked(ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle in the root or a Spawnable.");
        ParticleTopology.RejectUnsupported(node.Parameters);
        var state = ReadState(node);
        var next = ConvertDefaultBillboardToRibbon(state);
        var value = JsonSerializer.SerializeToElement(next, Json);
        if (!IsStateValue(value)) throw new InvalidDataException("Invalid GPU diagnostic state.");
        graph.SetParameter(node, ParameterId, value);
    }

    private static GpuEditorState ConvertDefaultBillboardToRibbon(GpuEditorState state)
    {
        var p = state.Program;
        if (p.Version != 1 || p.SpawnRate is null ||
            p.Flow.Count != 3 || p.Flow[0].Kind != FlowKind.Spawn || p.Flow[1].Kind != FlowKind.Update ||
            p.Flow[2] is not { Kind: FlowKind.RenderSprite, Resource: "billboardTexture", Kernel: null } ||
            p.Resources.Count != 1 || p.Resources[0] is not { Id: "billboardTexture", Kind: ResourceKind.Texture2D } ||
            JsonSerializer.Serialize(p.Flow[2], Json) != JsonSerializer.Serialize(
                new FlowStep { Id = p.Flow[2].Id, Kind = FlowKind.RenderSprite, Resource = "billboardTexture" }, Json) ||
            JsonSerializer.Serialize(p.Resources[0], Json) != JsonSerializer.Serialize(
                new ResourceDeclaration { Id = "billboardTexture", Kind = ResourceKind.Texture2D }, Json) ||
            state.ResourceAssetPaths.Count != 1 ||
            !state.ResourceAssetPaths.TryGetValue("billboardTexture", out var texture) || texture != "builtin:white" ||
            state.RendererSettings.Count != 1 || !state.RendererSettings.TryGetValue(p.Flow[2].Id, out var settings) ||
            (settings with { Name = null }) != new GpuRendererSettings() || state.Drafts.Count != 0 ||
            state.Fluid2D is not null || state.FluidRenderer is not null || state.FluidAutomaticPlane is not null ||
            state.GeneratedResources is { Count: > 0 } || state.GeneratedConsumers is { Count: > 0 } ||
            state.ResourcePlanDraft is not null ||
            p.Flow[0].SpawnShape is { } shape && JsonSerializer.Serialize(shape, Json) != JsonSerializer.Serialize(new GpuSpawnShapeSettings(), Json))
            throw new InvalidDataException("GPU diagnostic requires an explicit rate and unmodified default billboard and emitter shape.");
        var program = p with
        {
            Version = 2,
            Resources = [],
            Flow = [p.Flow[0] with { SpawnShape = null }, p.Flow[1], NewPrivateRibbonRenderer(p.Flow[2].Id)]
        };
        _ = GpuCompiler.CompilePrivateRibbon(program);
        return state with { Program = program, ResourceAssetPaths = [], RendererSettings = [] };
    }

    public static void SetRibbonMode(GraphWorkspaceViewModel graph, Guid container, string mode)
    {
        var node = graph.GetNode(container);
        if (!(graph.IsRootGraph || graph.ContainingSpawnable is not null) || !IsGpu(node.Definition.Kind) || graph.IsReadOnly || node.IsLocked ||
            node.IsParameterLocked(ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle in the root or a Spawnable.");
        if (mode is not ("Single" or "Cross"))
            throw new ArgumentException("Unsupported GPU Ribbon mode.");
        if (ParticleTopology.Read(node.Parameters) is not null)
            throw new InvalidOperationException("Attach or delete the topology draft before changing the Ribbon mode.");
        var state = ReadState(node);
        if (state.Program.Version is not (2 or 3) || state.Program.Flow.Count != (state.Program.Version == 3 ? 4 : 3) ||
            state.Program.Flow[2].Kind != FlowKind.RenderRibbon || state.Program.Flow[2].RendererId is null)
            throw new InvalidOperationException("Enable the experimental GPU Ribbon source first.");
        var value = JsonSerializer.SerializeToElement(state with { RibbonMode = mode == "Cross" ? "Cross" : null }, Json);
        if (!IsStateValue(value)) throw new InvalidDataException("Invalid GPU Ribbon state.");
        graph.SetParameter(node, ParameterId, value);
    }

    public static void SetRibbonRendererName(GraphWorkspaceViewModel graph, Guid container, string? name)
    {
        var node = graph.GetNode(container);
        if (!(graph.IsRootGraph || graph.ContainingSpawnable is not null) || !IsGpu(node.Definition.Kind) ||
            graph.IsReadOnly || node.IsLocked || node.IsParameterLocked(ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle in the root or a Spawnable.");
        if (name is not null && (string.IsNullOrWhiteSpace(name) || name.Length > 128))
            throw new ArgumentException("Renderer name must contain 1..128 non-blank characters.");
        var state = ReadState(node);
        if (state.Program.Version is not (2 or 3) || state.Program.Flow.Count != (state.Program.Version == 3 ? 4 : 3) ||
            state.Program.Flow[2].Kind != FlowKind.RenderRibbon || state.Program.Flow[2].RendererId is null)
            throw new InvalidOperationException("Enable the experimental GPU Ribbon renderer first.");
        var value = JsonSerializer.SerializeToElement(state with { RibbonRendererName = name }, Json);
        if (!IsStateValue(value)) throw new InvalidDataException("Invalid GPU Ribbon renderer name.");
        graph.SetParameter(node, ParameterId, value);
    }

    public static void AddSharedRibbonSprite(GraphWorkspaceViewModel graph, Guid container)
    {
        var node = graph.GetNode(container);
        if (!graph.IsRibbonAuthoringScope || !IsGpu(node.Definition.Kind) || graph.IsReadOnly ||
            node.IsLocked || node.IsParameterLocked(ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle in the root or a Spawnable-only hierarchy.");
        var state = ReadState(node);
        var program = state.Program;
        var draft = ParticleTopology.Read(node.Parameters);
        if (draft is not null && (draft.Version != ParticleTopology.CurrentVersion ||
            draft.TopologyId == Guid.Empty || draft.Topology != (state.RibbonTrail is null
                ? ParticleTopologyMode.Chain : ParticleTopologyMode.Trail) ||
            draft.Ribbon != (state.RibbonMode == "Cross" ? ParticleRibbonMode.Cross : ParticleRibbonMode.Single) ||
            draft.Width != 1))
            throw new InvalidOperationException("The topology draft does not match this GPU Ribbon.");
        if (program.Version != 2 || program.Flow.Count != 3 ||
            program.Flow[2] is not { Kind: FlowKind.RenderRibbon, RendererId: { } ribbonId } ||
            ribbonId == Guid.Empty)
            throw new InvalidOperationException("A shared GPU Sprite requires an experimental Ribbon.");
        Guid NewIdentity(params Guid[] used)
        {
            Guid value;
            do { value = Guid.NewGuid(); } while (value == Guid.Empty || used.Contains(value));
            return value;
        }
        var topologyId = draft?.TopologyId ?? NewIdentity(container, ribbonId);
        if (topologyId == container || topologyId == ribbonId)
            throw new InvalidDataException("The topology draft identity conflicts with the GPU system or renderer.");
        var spriteId = NewIdentity(container, ribbonId, topologyId);
        var flowId = "sharedSprite_" + Guid.NewGuid().ToString("N");
        var topology = new GpuSharedTopology(topologyId, draft?.TopologyName ?? "Topology");
        var next = state with
        {
            Program = program with
            {
                Version = 3,
                SharedTopology = topology,
                Flow = [program.Flow[0], program.Flow[1], program.Flow[2] with { TopologyId = topologyId },
                    new FlowStep { Id = flowId, Kind = FlowKind.RenderSprite, RendererId = spriteId, TopologyId = topologyId }]
            }
        };
        _ = GpuCompiler.CompilePrivateRibbon(next.Program);
        var value = JsonSerializer.SerializeToElement(next, Json);
        if (!IsStateValue(value)) throw new InvalidDataException("Invalid shared GPU Ribbon state.");
        if (draft is null) graph.SetParameter(node, ParameterId, value);
        else graph.SetGpuStateAndTopology(node, value, null);
    }

    public static void AddSharedRibbonToBillboard(GraphWorkspaceViewModel graph, Guid container)
    {
        var node = graph.GetNode(container);
        if (!graph.IsRibbonAuthoringScope || !IsGpu(node.Definition.Kind) || graph.IsReadOnly ||
            node.IsLocked || node.IsParameterLocked(ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle in the root or a Spawnable-only hierarchy.");
        var draft = ParticleTopology.Read(node.Parameters);
        if (draft is not null && (draft.Version != ParticleTopology.CurrentVersion || draft.TopologyId == Guid.Empty ||
            draft.Topology is not (ParticleTopologyMode.Chain or ParticleTopologyMode.Trail) ||
            draft.Ribbon != ParticleRibbonMode.Single || draft.Width != 1))
            throw new InvalidOperationException("Only a default Chain or Trail topology draft can be attached to a GPU Ribbon.");
        if (CpuSpriteTopology.Read(node.Parameters) is not null)
            throw new InvalidOperationException("A CPU Sprite topology cannot be attached to a GPU system.");
        var original = ReadState(node);
        var converted = ConvertDefaultBillboardToRibbon(WithEmissionDefaults(original, node.ChildGraph));
        if (draft?.Topology == ParticleTopologyMode.Trail)
        {
            if (converted.Program.Capacity > 1_000_000)
                throw new InvalidOperationException("GPU Trail topology requires capacity 1..1,000,000.");
            converted = converted with { RibbonTrail = new((int)converted.Program.Capacity, 8, 0.1) };
        }
        var ribbon = converted.Program.Flow[2] with { Id = "sharedRibbon_" + Guid.NewGuid().ToString("N") };
        var topologyId = draft?.TopologyId ?? Guid.NewGuid();
        var spriteId = Guid.NewGuid();
        if (draft is not null && (topologyId == container || topologyId == ribbon.RendererId))
            throw new InvalidDataException("The topology draft identity conflicts with the GPU system or renderer.");
        while (topologyId == Guid.Empty || topologyId == container || topologyId == ribbon.RendererId)
            topologyId = Guid.NewGuid();
        while (spriteId == Guid.Empty || spriteId == container || spriteId == ribbon.RendererId || spriteId == topologyId)
            spriteId = Guid.NewGuid();
        var next = converted with
        {
            SharedSpriteRendererName = RendererName(original, original.Program.Flow[2]),
            Program = converted.Program with
            {
                Version = 3,
                SharedTopology = new(topologyId, draft?.TopologyName ?? "Topology"),
                Flow = [converted.Program.Flow[0], converted.Program.Flow[1], ribbon with { TopologyId = topologyId },
                    new FlowStep { Id = original.Program.Flow[2].Id, Kind = FlowKind.RenderSprite,
                        RendererId = spriteId, TopologyId = topologyId }]
            }
        };
        _ = GpuCompiler.CompilePrivateRibbon(next.Program);
        var value = JsonSerializer.SerializeToElement(next, Json);
        if (!IsStateValue(value)) throw new InvalidDataException("Invalid shared GPU Ribbon state.");
        if (draft is null) graph.SetParameter(node, ParameterId, value);
        else graph.SetGpuStateAndTopology(node, value, null);
    }

    public static void RemoveSharedRibbonSprite(GraphWorkspaceViewModel graph, Guid container)
    {
        var node = graph.GetNode(container);
        if (!graph.IsRibbonAuthoringScope || !IsGpu(node.Definition.Kind) || graph.IsReadOnly ||
            node.IsLocked || node.IsParameterLocked(ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle in the root or a Spawnable-only hierarchy.");
        var state = ReadState(node);
        var program = state.Program;
        if (program.Version != 3 || program.SharedTopology is null || program.Flow.Count != 4 ||
            program.Flow[2].Kind != FlowKind.RenderRibbon || program.Flow[3].Kind != FlowKind.RenderSprite)
            throw new InvalidOperationException("The shared GPU Ribbon and Sprite are not configured.");
        if (ParticleTopology.Read(node.Parameters) is not null)
            throw new InvalidOperationException("Remove the existing topology draft before removing the Sprite.");
        var next = state with
        {
            SharedSpriteRendererName = null,
            Program = program with
            {
                Version = 2,
                SharedTopology = null,
                Flow = [program.Flow[0], program.Flow[1], program.Flow[2] with { TopologyId = null }]
            }
        };
        var value = JsonSerializer.SerializeToElement(next, Json);
        if (!IsStateValue(value)) throw new InvalidDataException("Invalid GPU Ribbon state.");
        var draft = new ParticleTopologySettings(ParticleTopology.CurrentVersion,
            state.RibbonTrail is null ? ParticleTopologyMode.Chain : ParticleTopologyMode.Trail,
            state.RibbonMode == "Cross" ? ParticleRibbonMode.Cross : ParticleRibbonMode.Single, 1)
            { TopologyId = program.SharedTopology.Id, TopologyName = program.SharedTopology.Name };
        graph.SetGpuStateAndTopology(node, value, draft);
    }

    public static void AddRibbonRenderer(GraphWorkspaceViewModel graph, Guid container)
    {
        var node = graph.GetNode(container);
        if (!IsGpu(node.Definition.Kind) || graph.IsReadOnly || node.IsLocked || node.IsParameterLocked(ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle.");
        var state = ReadState(node);
        if (state.Program.SharedTopology is not null)
            throw new InvalidOperationException("Cannot add a standalone Ribbon while SharedTopology is active.");
        var ribbon = NewPrivateRibbonRenderer("ribbon_" + Guid.NewGuid().ToString("N"));
        var program = state.Program with
        {
            Version = state.Program.Version == 1 ? 2 : state.Program.Version,
            Flow = [.. state.Program.Flow, ribbon]
        };
        var value = JsonSerializer.SerializeToElement(state with { Program = program }, Json);
        if (!IsStateValue(value)) throw new InvalidDataException("Invalid GPU Ribbon state.");
        graph.SetParameter(node, ParameterId, value);
    }

    public static void SetSharedTopologyName(GraphWorkspaceViewModel graph, Guid container, string name)
    {
        var node = graph.GetNode(container);
        if (!graph.IsRibbonAuthoringScope || !IsGpu(node.Definition.Kind) || graph.IsReadOnly ||
            node.IsLocked || node.IsParameterLocked(ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle in the root or a Spawnable-only hierarchy.");
        if (string.IsNullOrWhiteSpace(name) || name.Length > 128 || name.Any(char.IsControl))
            throw new ArgumentException("Topology name must contain 1..128 non-control characters.");
        var state = ReadState(node);
        if (state.Program is not { Version: 3, SharedTopology: { } topology })
            throw new InvalidOperationException("Add a shared GPU Sprite first.");
        var next = state with { Program = state.Program with { SharedTopology = topology with { Name = name } } };
        var value = JsonSerializer.SerializeToElement(next, Json);
        if (!IsStateValue(value)) throw new InvalidDataException("Invalid GPU topology name.");
        graph.SetParameter(node, ParameterId, value);
    }

    public static void SetSharedSpriteRendererName(GraphWorkspaceViewModel graph, Guid container, string? name)
    {
        var node = graph.GetNode(container);
        if (!graph.IsRibbonAuthoringScope || !IsGpu(node.Definition.Kind) || graph.IsReadOnly ||
            node.IsLocked || node.IsParameterLocked(ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle in the root or a Spawnable-only hierarchy.");
        if (name is not null && (string.IsNullOrWhiteSpace(name) || name.Length > 128 || name.Any(char.IsControl)))
            throw new ArgumentException("Renderer name must contain 1..128 non-control characters.");
        var state = ReadState(node);
        if (state.Program is not { Version: 3, SharedTopology: not null })
            throw new InvalidOperationException("Add a shared GPU Sprite first.");
        var value = JsonSerializer.SerializeToElement(state with { SharedSpriteRendererName = name }, Json);
        if (!IsStateValue(value)) throw new InvalidDataException("Invalid GPU Sprite renderer name.");
        graph.SetParameter(node, ParameterId, value);
    }

    public static void SetRendererName(GraphWorkspaceViewModel graph, Guid container, string flowId, string? name)
    {
        var node = graph.GetNode(container);
        if (!IsGpu(node.Definition.Kind) || graph.IsReadOnly || node.IsLocked || node.IsParameterLocked(ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle.");
        if (name is not null && (string.IsNullOrWhiteSpace(name) || name.Length > 128 || name.Any(char.IsControl)))
            throw new ArgumentException("Renderer name must contain 1..128 non-control characters.");
        var state = ReadState(node);
        var flow = state.Program.Flow.SingleOrDefault(flow => flow.Id == flowId &&
            flow.Kind is FlowKind.RenderSprite or FlowKind.RenderRibbon)
            ?? throw new ArgumentException("Select a Sprite or Ribbon renderer.");
        if (RendererName(state, flow) == name) return;
        if (flow.Kind == FlowKind.RenderRibbon) { SetRibbonRendererName(graph, container, name); return; }
        if (state.Program.SharedTopology is not null) { SetSharedSpriteRendererName(graph, container, name); return; }
        var settings = new Dictionary<string, GpuRendererSettings>(state.RendererSettings);
        settings[flowId] = (settings.GetValueOrDefault(flowId) ?? new GpuRendererSettings()) with { Name = name };
        var value = JsonSerializer.SerializeToElement(state with { RendererSettings = settings }, Json);
        if (!IsStateValue(value)) throw new InvalidDataException("Invalid GPU renderer name.");
        graph.SetParameter(node, ParameterId, value);
    }

    public static void SetRibbonWidthProfile(GraphWorkspaceViewModel graph, Guid container,
        GpuRibbonWidthProfile? profile, GpuRibbonWidthWave? wave)
    {
        var node = graph.GetNode(container);
        if (!(graph.IsRootGraph || graph.ContainingSpawnable is not null) || !IsGpu(node.Definition.Kind) || graph.IsReadOnly || node.IsLocked ||
            node.IsParameterLocked(ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle in the root or a Spawnable.");
        var state = ReadState(node);
        if (state.Program.Version is not (2 or 3) || state.Program.Flow.Count != (state.Program.Version == 3 ? 4 : 3) ||
            state.Program.Flow[2].Kind != FlowKind.RenderRibbon || state.Program.Flow[2].RendererId is null)
            throw new InvalidOperationException("Enable the experimental GPU Ribbon source first.");
        if (profile is null && wave is not null)
            throw new InvalidDataException("A GPU width wave requires an explicit width profile.");
        if (profile is not null) GpuRibbonWidthValidation.Validate(profile, wave);
        var value = JsonSerializer.SerializeToElement(state with { RibbonWidthProfile = profile, RibbonWidthWave = wave }, Json);
        if (!IsStateValue(value)) throw new InvalidDataException("Invalid GPU Ribbon width state.");
        graph.SetParameter(node, ParameterId, value);
    }

    public static void SetRibbonTrail(GraphWorkspaceViewModel graph, Guid container, GpuRibbonTrailSettings? trail)
    {
        var node = graph.GetNode(container);
        if (!(graph.IsRootGraph || graph.ContainingSpawnable is not null) || !IsGpu(node.Definition.Kind) || graph.IsReadOnly || node.IsLocked ||
            node.IsParameterLocked(ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle in the root or a Spawnable.");
        if (ParticleTopology.Read(node.Parameters) is not null)
            throw new InvalidOperationException("Attach or delete the topology draft before changing the Ribbon Trail.");
        if (trail is not null) ParticleTopology.RejectUnsupported(node.Parameters);
        var state = ReadState(node);
        if (state.Program.Version is not (2 or 3) || state.Program.Flow.Count != (state.Program.Version == 3 ? 4 : 3) ||
            state.Program.Flow[2].Kind != FlowKind.RenderRibbon || state.Program.Flow[2].RendererId is null)
            throw new InvalidOperationException("Enable the experimental GPU Ribbon source first.");
        if (trail is not null) GpuRibbonWidthValidation.ValidateTrail(trail, state.Program.Capacity);
        var value = JsonSerializer.SerializeToElement(state with { RibbonTrail = trail }, Json);
        if (!IsStateValue(value)) throw new InvalidDataException("Invalid GPU Ribbon Trail state.");
        graph.SetParameter(node, ParameterId, value);
    }

    public static GpuEditorState Apply(GraphWorkspaceViewModel graph, Guid container, IReadOnlyList<GpuEdit> edits,
        bool requireValid = false)
    {
        var node = graph.GetNode(container);
        if (!IsGpu(node.Definition.Kind)) throw new ArgumentException("Select a GPU Particle container.");
        if (requireValid) ParticleTopology.RejectUnsupported(node.Parameters);
        if (edits.Count > 4096 || edits.Any(e => e is null)) throw new ArgumentException("GPU plan exceeds 4096 edits or contains a null edit.");
        var state = ReadState(node);
        // Deep-copy before staging: failed plans never mutate the existing workspace.
        state = JsonSerializer.Deserialize<GpuEditorState>(JsonSerializer.Serialize(state, Json), Json)!;
        foreach (var edit in edits) state = Stage(state, edit);
        if (IsFluid(node.Definition.Kind) != state.Fluid2D is not null)
            throw new ArgumentException(IsFluid(node.Definition.Kind)
                ? "A Fluid 2D node always simulates a fluid." : "Add a Fluid 2D node to simulate a fluid; GPU Particles read it as a field.");
        if (state.RibbonTrail is { } trail && trail.MaxParticles != state.Program.Capacity)
            throw new InvalidOperationException(LocalizationService.Shared.Get("Gpu.Trail.ChangeCapacityFirst"));
        var value = JsonSerializer.SerializeToElement(state, Json);
        if (!IsStateValue(value)) throw new ArgumentException("GPU state exceeds authoring limits.");
        if (requireValid && Diagnostics(state) is { Count: > 0 } errors) throw new GpuValidationException(errors);
        if (ParticleEmission.Stage(node.ChildGraph) is { ChildGraph: { } emission } stage &&
            edits.Any(e => e.Action is "spawn-rate" or "initial-burst"))
        {
            var defaultGraph = ParticleEmission.TryStaticDefaults(node.ChildGraph, out _, out _);
            var rateId = defaultGraph ? emission.Nodes.Single(n => n.Kind.Value == "EmitterRate").Id : ParticleEmission.DerivedId(node.Id, "rate");
            var burstId = defaultGraph ? emission.Nodes.Single(n => n.Kind.Value == "EmissionBurst").Id : ParticleEmission.DerivedId(node.Id, "initial");
            if (edits.Any(e => e.Action == "spawn-rate") && !emission.Nodes.Any(n => n.Id == rateId) ||
                edits.Any(e => e.Action == "initial-burst") && !emission.Nodes.Any(n => n.Id == burstId))
                throw new InvalidOperationException("The default emission module was removed. Edit the Emission graph directly.");
            var updated = stage with { ChildGraph = emission with { Nodes = emission.Nodes.Select(n =>
            {
                var parameter = n.Id == rateId && edits.Any(e => e.Action == "spawn-rate") ? "rate" :
                    n.Id == burstId && edits.Any(e => e.Action == "initial-burst") ? "value" : null;
                if (parameter is null) return n;
                var number = parameter == "rate" ? state.Program.SpawnRate ?? 0 : state.Program.InitialBurst ?? 0;
                return n with { Parameters = [.. n.Parameters?.Where(p => p.Id != parameter) ?? [],
                    new(parameter, "float", JsonSerializer.SerializeToElement(number))] };
            }).ToArray() } };
            graph.SetGpuStateAndEmission(node, value, node.ChildGraph! with
                { Nodes = node.ChildGraph.Nodes.Select(n => n.Id == stage.Id ? updated : n).ToArray() });
        }
        else graph.SetParameter(node, ParameterId, value);
        return state;
    }

#endif
    private static void RenameFieldReferences(GpuProgram program, string previous, string name)
    {
        foreach (var kernel in program.Kernels)
            for (var i = 0; i < kernel.Nodes.Count; i++)
                if (kernel.Nodes[i].Op is GpuOp.SampleField or GpuOp.FieldInside && kernel.Nodes[i].Resource == previous)
                    kernel.Nodes[i] = kernel.Nodes[i] with { Resource = name };
    }
    private static GpuEditorState Stage(GpuEditorState state, GpuEdit edit)
    {
        if (edit.Action == "spawn-rate")
        {
            if (edit.SpawnRate is not { } rate || !double.IsFinite(rate) || rate < 0 || rate > 1_000_000)
                throw new ArgumentException("Spawn rate must be between 0 and 1000000.");
            return state with { Program = state.Program with { SpawnRate = rate } };
        }
        if (edit.Action == "initial-burst")
        {
            if (edit.InitialBurst is not { } burst || burst > state.Program.Capacity)
                throw new ArgumentException("Initial burst must be between 0 and particle capacity.");
            return state with { Program = state.Program with { InitialBurst = burst } };
        }
        if (edit.Action == "resource-plan")
            return state with { ResourcePlanDraft = GpuResourcePlanCompiler.Parse(edit.Text ?? throw new ArgumentException("Resource plan JSON required.")) };
        if (edit.Action == "resource-plan-reset")
            return state with { ResourcePlanDraft = null };
        if (edit.Action == "fluid-settings" && state.Fluid2D is not null)
        {
            var fluid = edit.Fluid2D ?? throw new ArgumentException("Fluid settings are required.");
            return state with { Fluid2D = fluid,
                FluidRenderer = new(Fluid2DPresets.RendererMaterial(fluid.Model), state.FluidRenderer?.SizeScale ?? 1) };
        }
        if ((edit.Action is "fluid-force-add" or "fluid-force-update" or "fluid-force-remove") && state.Fluid2D is { } forceSettings)
        {
            var forces = forceSettings.Forces?.ToList() ?? [];
            if (edit.Action == "fluid-force-remove")
            {
                var removed = Guid.Parse(edit.NodeId!);
                forces.RemoveAll(node => node.Id == removed);
                forces = forces.Select(node => node with
                {
                    InputA = node.InputA == removed ? null : node.InputA,
                    InputB = node.InputB == removed ? null : node.InputB
                }).ToList();
            }
            else
            {
                var force = edit.FluidForce ?? throw new ArgumentException("Cell-force node required.");
                var index = forces.FindIndex(node => node.Id == force.Id);
                if (edit.Action == "fluid-force-add")
                {
                    if (force.Id == Guid.Empty) force = force with { Id = Guid.NewGuid() };
                    forces.Add(force);
                }
                else if (index >= 0) forces[index] = force;
                else throw new ArgumentException("Cell-force node not found.");
            }
            Fluid2DForceCompiler.Validate(forces);
            return state with { Fluid2D = forceSettings with { Forces = forces.Count == 0 ? null : forces } };
        }
        if (edit.Action == "fluid-output" && state.Fluid2D is not null)
            return state with { FluidAutomaticPlane = edit.AutomaticPlane };
        if ((edit.Action is "fluid-consumer-bind" or "fluid-consumer-remove") && state.Fluid2D is not null)
        {
            var consumer = edit.GeneratedConsumer ?? throw new ArgumentException("Generated texture consumer required.");
            var consumers = (state.GeneratedConsumers ?? []).Where(item =>
                item.TargetNodeId != consumer.TargetNodeId || item.ParameterId != consumer.ParameterId).ToList();
            if (edit.Action == "fluid-consumer-bind") consumers.Add(consumer);
            return state with { GeneratedConsumers = consumers.Count == 0 ? null : consumers };
        }
        if (edit.Action == "fluid-renderer" && state.Fluid2D is not null)
        {
            var renderer = state.FluidRenderer ?? new(Fluid2DPresets.RendererMaterial(state.Fluid2D.Model), 1);
            return state with
            {
                FluidRenderer = new(edit.Material ?? renderer.Material, edit.SizeScale ?? renderer.SizeScale),
                FluidAutomaticPlane = edit.AutomaticPlane ?? state.FluidAutomaticPlane
            };
        }
        if (state.Fluid2D is not null)
        {
            throw new ArgumentException("A Fluid 2D node has no particle graph.");
        }
        var p = state.Program;
        if (edit.Action == "renderer")
        {
            var flow = p.Flow.SingleOrDefault(f => f.Id == edit.NodeId && f.Kind == FlowKind.RenderSprite)
                ?? throw new ArgumentException("Select a billboard render step.");
            if (p.SharedTopology is not null)
                throw new InvalidOperationException("The shared Sprite uses builtin white and does not support renderer overrides.");
            var current = state.RendererSettings.GetValueOrDefault(flow.Id) ?? new GpuRendererSettings();
            state.RendererSettings[flow.Id] = current with {Material=edit.Material ?? current.Material,SizeScale=edit.SizeScale ?? current.SizeScale,
                Renderer=edit.SpriteRenderer ?? current.Renderer};
            return state;
        }
        if (edit.Action == "capacity")
            return state with { Program = p with { Capacity = edit.Capacity ?? throw new ArgumentException("Capacity required.") } };
        if (edit.Action == "flow-add")
        {
            var flow = edit.Flow ?? throw new ArgumentException("Flow required.");
            if (flow.Kind == FlowKind.RenderRibbon || flow.RendererId is not null)
                throw new ArgumentException("Private Ribbon renderer creation is unavailable.");
            if (p.Flow.Any(f => f.Id == flow.Id)) throw new ArgumentException("Duplicate flow ID.");
            p.Flow.Add(flow);
            if (edit.SpriteRenderer is { } spriteRenderer)
            {
                if (flow.Kind != FlowKind.RenderSprite || p.SharedTopology is not null)
                    throw new ArgumentException("A sprite renderer type applies only to a GPU sprite step.");
                state.RendererSettings[flow.Id] = new GpuRendererSettings(Renderer: spriteRenderer);
            }
            if (edit.Kernel is { } kernel) p.Kernels.Add(kernel);
            return state;
        }
        if (edit.Action == "flow-remove")
        {
            if (p.Flow.RemoveAll(f => f.Id == edit.NodeId) == 0) throw new ArgumentException("Flow not found.");
            state.RendererSettings.Remove(edit.NodeId!);
            return state;
        }
        if (edit.Action == "flow-update")
        {
            var flow = edit.Flow ?? throw new ArgumentException("Flow required.");
            var index = p.Flow.FindIndex(f => f.Id == flow.Id);
            if (index < 0) throw new ArgumentException("Flow not found.");
            if (flow.Kind == FlowKind.RenderRibbon || flow.RendererId is not null ||
                p.Flow[index].Kind == FlowKind.RenderRibbon)
                throw new ArgumentException("Private Ribbon renderer editing is unavailable.");
            p.Flow[index] = flow;
            return state;
        }
        if (edit.Action == "flow-move")
        {
            var index = p.Flow.FindIndex(f => f.Id == edit.NodeId);
            if (index < 0 || edit.Input < 0 || edit.Input >= p.Flow.Count) throw new ArgumentException("Invalid flow index.");
            var flow = p.Flow[index]; p.Flow.RemoveAt(index); p.Flow.Insert(edit.Input, flow);
            return state;
        }
        if (edit.Action == "resource")
        {
            var resource = edit.Resource ?? throw new ArgumentException("Resource required.");
            var index = p.Resources.FindIndex(r => r.Id == resource.Id);
            if (index < 0) p.Resources.Add(resource); else p.Resources[index] = resource;
            if (edit.GeneratedResource is { } generated)
            {
                if (edit.AssetPath is not null || generated.ProducerNodeId == Guid.Empty ||
                    generated.OutputId is not ("DyeOutput" or "ColorOutput" or "FieldOutput") || resource.Kind != ResourceKind.Texture2D)
                    throw new ArgumentException("Generated texture binding requires a producer, an output and Texture2D.");
                state.ResourceAssetPaths.Remove(resource.Id);
                var bindings = new Dictionary<string, GeneratedGpuResourceReference>(state.GeneratedResources ?? []);
                bindings[resource.Id] = generated;
                return state with { GeneratedResources = bindings };
            }
            if (edit.AssetPath is { } path)
            {
                if (path.Length > 4096) throw new ArgumentException("Asset path too long.");
                state.ResourceAssetPaths[resource.Id] = path;
                state.GeneratedResources?.Remove(resource.Id);
            }
            return state;
        }
        if (edit.Action is "field-add" or "field-update")
        {
            var field = edit.Field ?? throw new ArgumentException("Field required.");
            var fields = p.Fields?.ToList() ?? [];
            var index = fields.FindIndex(item => item.Id == field.Id);
            if (edit.Action == "field-add" ? index >= 0 : index < 0)
                throw new ArgumentException(edit.Action == "field-add" ? "Field id already exists." : "Field not found.");
            var errors = FieldContract.Validate(field);
            if (errors.Count > 0) throw new ArgumentException(errors[0].Message);
            if (edit.Action == "field-add") fields.Add(field);
            else
            {
                var previous = fields[index].Name;
                fields[index] = field;
                if (previous != field.Name) RenameFieldReferences(p, previous, field.Name);
            }
            return state with { Program = p with { Fields = fields } };
        }
        if (edit.Action == "field-remove")
        {
            var id = edit.Field?.Id ?? throw new ArgumentException("Field id required.");
            var fields = p.Fields?.ToList() ?? [];
            var field = fields.SingleOrDefault(item => item.Id == id) ?? throw new ArgumentException("Field not found.");
            if (p.Kernels.Any(kernel => kernel.Nodes.Any(n => n.Op is GpuOp.SampleField or GpuOp.FieldInside && n.Resource == field.Name)))
                throw new ArgumentException($"Field '{field.Name}' is still sampled; remove its Sample Field nodes first.");
            fields.Remove(field);
            return state with { Program = p with { Fields = fields.Count == 0 ? null : fields } };
        }
        if (edit.Action == "attribute-add")
        {
            var attr = edit.Attribute ?? throw new ArgumentException("Attribute declaration required.");
            var id = ValidateCustomAttributeId(attr.Id);
            if (attr.Type == GpuType.Quaternion || !Enum.IsDefined(attr.Type))
                throw new ArgumentException("Unsupported custom attribute type.");
            if (p.Attributes.Any(a => string.Equals(a.Id, id, StringComparison.Ordinal)))
                throw new ArgumentException($"Attribute '{id}' already exists.");
            if (p.Attributes.Count >= new GpuLimits().MaxAttributes)
                throw new ArgumentException("Custom attribute limit reached.");
            p.Attributes.Add(new AttributeDeclaration(id, attr.Type) { Key = Guid.NewGuid() });
            return state;
        }
        if (edit.Action == "attribute-rename")
        {
            var oldId = edit.NodeId ?? throw new ArgumentException("Attribute ID required.");
            if (ParticleAbi.IsBuiltinAttribute(oldId))
                throw new ArgumentException("Built-in ABI attributes cannot be renamed.");
            var newId = ValidateCustomAttributeId(edit.Text ?? edit.Attribute?.Id);
            var attrIndex = p.Attributes.FindIndex(a => a.Id == oldId);
            if (attrIndex < 0)
                throw new ArgumentException("Attribute not found.");
            if (string.Equals(oldId, newId, StringComparison.Ordinal))
                return state;
            if (p.Attributes.Any(a => string.Equals(a.Id, newId, StringComparison.Ordinal)))
                throw new ArgumentException($"Attribute '{newId}' already exists.");
            p.Attributes[attrIndex] = p.Attributes[attrIndex] with { Id = newId, Key = ParticleAbi.AttributeKey(p.Attributes[attrIndex]) };
            foreach (var kernel in p.Kernels)
            {
                for (var wi = 0; wi < kernel.Writes.Count; wi++)
                {
                    if (kernel.Writes[wi].Attribute == oldId)
                        kernel.Writes[wi] = kernel.Writes[wi] with { Attribute = newId };
                }
                for (var ni = 0; ni < kernel.Nodes.Count; ni++)
                {
                    var node = kernel.Nodes[ni];
                    if (node.Op == GpuOp.ReadAttribute && node.Attribute == oldId)
                        kernel.Nodes[ni] = node with { Attribute = newId };
                }
            }
            return state;
        }
        if (edit.Action == "attribute-remove")
        {
            var id = edit.NodeId ?? throw new ArgumentException("Attribute ID required.");
            if (ParticleAbi.IsBuiltinAttribute(id))
                throw new ArgumentException("Built-in ABI attributes cannot be removed.");
            if (p.Attributes.RemoveAll(a => a.Id == id) == 0)
                throw new ArgumentException("Attribute not found.");
            foreach (var kernel in p.Kernels)
            {
                kernel.Writes.RemoveAll(w => w.Attribute == id);
                var removedIds = kernel.Nodes.Where(n => n.Op == GpuOp.ReadAttribute && n.Attribute == id).Select(n => n.Id).ToHashSet();
                if (removedIds.Count > 0)
                {
                    kernel.Nodes.RemoveAll(n => removedIds.Contains(n.Id));
                    for (var ni = 0; ni < kernel.Nodes.Count; ni++)
                    {
                        var node = kernel.Nodes[ni];
                        if (node.Inputs.Any(removedIds.Contains))
                            kernel.Nodes[ni] = node with { Inputs = node.Inputs.Select(i => removedIds.Contains(i) ? "" : i).ToList() };
                    }
                }
            }
            return state;
        }
        var k = p.Kernels.SingleOrDefault(k => k.Id == edit.KernelId)
            ?? throw new ArgumentException("Kernel not found.");
        if (edit.Action == "text")
        {
            var text = edit.Text ?? "";
            try
            {
                DslLoweringOptions? maps = null;
                try
                {
                    var emitted = GpuDsl.Emit(k, resources: GpuFieldSlots.Resources(p));
                    if (emitted.Text == text)
                        maps = new() { NodeIdsBySpan = emitted.NodeIdsBySpan, WriteIdsBySpan = emitted.WriteIdsBySpan };
                }
                catch (GpuValidationException) { }
                maps = (maps ?? new()) with { AttributeDeclarations = p.Attributes };
                var replacement = GpuDsl.Compile(text, k.Id, k.Stage, options: maps, resources: GpuFieldSlots.Resources(p));
                var candidate = p with { Kernels = p.Kernels.Select(x => x.Id == k.Id ? replacement : x).ToList() };
                var errors = GpuCompiler.Validate(candidate).Where(d => d.KernelId == k.Id).ToList();
                if (errors.Count > 0) throw new GpuValidationException(errors);
                state.Drafts.Remove(k.Id);
                return state with { Program = candidate };
            }
            catch (GpuValidationException e)
            {
                state.Drafts[k.Id] = new(text, e.Diagnostics.Select(d => d with { KernelId = d.KernelId ?? k.Id }).ToList());
                return state;
            }
        }
        if (edit.Action == "draft")
        {
            state.Drafts[k.Id] = new(edit.Text ?? "", [new("UnappliedText", "Text draft has not been applied.", k.Id)]);
            return state;
        }
        if (edit.Action == "discard-draft") { state.Drafts.Remove(k.Id); return state; }
        if (edit.Action == "add")
        {
            var n = edit.Node ?? throw new ArgumentException("Node required.");
            if (k.Nodes.Any(n2 => n2.Id == n.Id)) throw new ArgumentException("Duplicate node ID.");
            k.Nodes.Add(n);
            state.Positions[Key(k.Id, n.Id)] = edit.Position ?? new(60 + k.Nodes.Count * 30, 60 + k.Nodes.Count * 40);
        }
        else if (edit.Action == "remove")
        {
            if (k.Nodes.RemoveAll(n => n.Id == edit.NodeId) == 0) throw new ArgumentException("Node not found.");
            foreach (var n in k.Nodes)
                for (var i = 0; i < n.Inputs.Count; i++) if (n.Inputs[i] == edit.NodeId) n.Inputs[i] = "";
            k.Writes.RemoveAll(w => w.Value == edit.NodeId);
            state.Positions.Remove(Key(k.Id, edit.NodeId!));
        }
        else if (edit.Action == "update")
        {
            var n = edit.Node ?? throw new ArgumentException("Node required.");
            var index = k.Nodes.FindIndex(n2 => n2.Id == n.Id);
            if (index < 0) throw new ArgumentException("Node not found.");
            k.Nodes[index] = n;
        }
        else if (edit.Action == "move")
        {
            if (!k.Nodes.Any(n => n.Id == edit.NodeId)) throw new ArgumentException("Node not found.");
            state.Positions[Key(k.Id, edit.NodeId!)] = edit.Position ?? throw new ArgumentException("Position required.");
        }
        else if (edit.Action == "connect" || edit.Action == "disconnect")
        {
            var n = k.Nodes.Single(n => n.Id == edit.NodeId);
            var descriptor = GpuOperationRegistry.Operations[n.Op];
            if (edit.Input < 0 || edit.Input >= descriptor.MaxInputs) throw new ArgumentException("Input index out of range.");
            if (edit.Action == "connect")
            {
                if (!k.Nodes.Any(s => s.Id == edit.SourceId)) throw new ArgumentException("Source not found.");
                bool Reaches(string id, HashSet<string> visited) => id == n.Id ||
                    visited.Add(id) && k.Nodes.Single(s => s.Id == id).Inputs
                        .Where(s => k.Nodes.Any(x => x.Id == s)).Any(s => Reaches(s, visited));
                if (Reaches(edit.SourceId!, [])) throw new ArgumentException("Connections must be acyclic.");
            }
            while (n.Inputs.Count <= edit.Input) n.Inputs.Add("");
            n.Inputs[edit.Input] = edit.Action == "disconnect" ? "" : edit.SourceId!;
            if (edit.Action == "connect" && n.Op == GpuOp.SampleFlowMap && edit.Input == 0)
            {
                var source = k.Nodes.Single(candidate => candidate.Id == edit.SourceId);
                if (source.Type is GpuType.Float2 or GpuType.Float3)
                {
                    var nodeIndex = k.Nodes.FindIndex(candidate => candidate.Id == n.Id);
                    k.Nodes[nodeIndex] = n with { Type = source.Type };
                }
            }
            else if (edit.Action == "connect" && n.Op == GpuOp.Reroute && edit.Input == 0)
            {
                var source = k.Nodes.Single(candidate => candidate.Id == edit.SourceId);
                var nodeIndex = k.Nodes.FindIndex(candidate => candidate.Id == n.Id);
                k.Nodes[nodeIndex] = n with { Type = source.Type };
            }
        }
        else if (edit.Action == "write")
        {
            var w = edit.Write ?? throw new ArgumentException("Attribute write required.");
            var index = k.Writes.FindIndex(w2 => w2.Id == w.Id);
            if (index < 0) k.Writes.Add(w); else k.Writes[index] = w;
        }
        else if (edit.Action == "write-remove") k.Writes.RemoveAll(w => w.Id == edit.NodeId);
        else throw new ArgumentException("Unknown GPU edit action.");
        return state;
    }

    public static string Key(string kernel, string node) => kernel + "/" + node;
    public static CompiledGpuProgram Compile(GpuEditorState state)
    {
        if (state.RibbonTrail is not null)
            throw new InvalidDataException("GPU Trail requires the private Unreal Ribbon carrier.");
        if (Diagnostics(state) is { Count: > 0 } errors) throw new GpuValidationException(errors);
        if (state.Fluid2D is not null)
        {
            throw new GpuValidationException([new("FluidProgramType", "2D fluid uses resource passes, not particle register kernels.")]);
        }
        return GpuCompiler.Compile(state.Program);
    }
    public static string Export(GpuEditorState state, string format)
    {
        if (state.RibbonTrail is not null)
            throw new InvalidDataException("GPU Trail cannot be exported as ordinary GPU source.");
        if (format == "resources") return GpuResourcePlanCompiler.Serialize(ResourcePlan(state));
        if (state.Fluid2D is { } fluid)
        {
            if (Diagnostics(state) is { Count: > 0 } errors)
            {
                throw new GpuValidationException(errors);
            }
            return format switch
            {
                "json" => Fluid2DCompiler.Serialize(fluid),
                "usf" => Fluid2DShaders.EmitHlsl(ShaderFormat.Usf),
                "hlsl" => Fluid2DShaders.EmitHlsl(ShaderFormat.HlslInclude),
                "compute" => Fluid2DShaders.EmitHlsl(ShaderFormat.UnityCompute),
                _ => throw new ArgumentException("Format must be json, usf, hlsl or compute.")
            };
        }
        var compiled = Compile(state);
        return format switch
        {
            "json" => compiled.CanonicalJson,
            "usf" => compiled.EmitUsf().Text,
            "hlsl" => compiled.EmitHlslInclude().Text,
            "compute" => compiled.EmitUnityCompute().Text,
            _ => throw new ArgumentException("Format must be json, usf, hlsl or compute.")
        };
    }
    public static string SafeFileName(string id) =>
        new string(id.Take(80).Select(c => char.IsAsciiLetterOrDigit(c) || c is '_' or '-' ? c : '_').ToArray());
    public static object ExportMetadata(GpuEditorState state, string format)
    {
        if (state.RibbonTrail is not null)
            throw new InvalidDataException("GPU Trail cannot be exported as ordinary GPU metadata.");
        if (format == "resources") return new
        {
            purpose = "ResourcePlanSource", runtimeExecuted = false,
            runtimeSupported = state.Fluid2D is not null && ResourcePlanRuntimeSupported(state),
            compiled = GpuResourcePlanCompiler.Compile(ResourcePlan(state))
        };
        var shaderFormat = format switch
        {
            "usf" => ShaderFormat.Usf, "hlsl" => ShaderFormat.HlslInclude, "compute" => ShaderFormat.UnityCompute,
            _ => throw new ArgumentException("Shader format must be usf, hlsl or compute.")
        };
        if (Diagnostics(state) is { Count: > 0 } errors)
        {
            throw new GpuValidationException(errors);
        }
        return state.Fluid2D is { } fluid ? Fluid2DCompiler.Metadata(fluid, shaderFormat)
            : Compile(state).GetExportMetadata(shaderFormat);
    }
    public static GpuResourcePlan ResourcePlan(GpuEditorState state) => state.ResourcePlanDraft ??
        (state.Fluid2D is { } fluid ? Fluid2DCompiler.ResourcePlan(fluid) : new GpuResourcePlan());

    public static bool ResourcePlanRuntimeSupported(GpuEditorState state) => state.ResourcePlanDraft is null ||
        state.Fluid2D is { } fluid && GpuResourcePlanCompiler.Serialize(state.ResourcePlanDraft) ==
            GpuResourcePlanCompiler.Serialize(Fluid2DCompiler.ResourcePlan(fluid));

    private static string ValidateCustomAttributeId(string? raw)
    {
        var id = raw?.Trim() ?? "";
        if (string.IsNullOrEmpty(id) || id.Length > 64 || id.Any(char.IsControl) || char.IsDigit(id[0]) ||
            id.Any(c => !char.IsLetterOrDigit(c) && c != '_'))
            throw new ArgumentException("Attribute name must be a valid identifier (letters, digits, underscore, not starting with a digit).");
        return id;
    }

    public static async Task WriteAtomicAsync(string destination, string source)
    {
        var full = Path.GetFullPath(destination);
        var directory = Path.GetDirectoryName(full)!;
        var staged = Path.Combine(directory, "." + Path.GetFileName(full) + "." + Guid.NewGuid().ToString("N") + ".writing");
        try
        {
            await File.WriteAllTextAsync(staged, source, new UTF8Encoding(false));
            File.Move(staged, full, overwrite: true);
        }
        finally { if (File.Exists(staged)) File.Delete(staged); }
    }
}
