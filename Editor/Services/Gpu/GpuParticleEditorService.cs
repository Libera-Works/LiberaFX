using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Gpu.Fields;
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
/// <summary>
/// GPU renderer types of a render step, matching the CPU Sprite and Model renderers.
/// A Sprite step draws a quad with its material (the flipbook of its sprite data plays in the material);
/// a Model step draws the engine model of its GPU Model Renderer with engine instancing.
/// </summary>
public enum GpuSpriteRenderer { Sprite, Model, Metaball, Decal }
/// <summary>
/// Per sprite step settings. Material is the built-in material without a wired one: always default-sprite-alpha on a
/// sprite step (#342, only a wired material adds), a fluid material on a fluid. Sprite data animates the quad through the material.
/// </summary>
public sealed record GpuRendererSettings(string Material = "builtin:default-sprite-alpha", double SizeScale = 1,
    SpriteAnimationData? SpriteAnimation = null, SpriteCompositionData? SpriteComposition = null,
    GpuSpriteRenderer Renderer = GpuSpriteRenderer.Sprite)
{
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Name { get; init; }
    /// <summary>#227: the Sprite Animation library asset this renderer links; SpriteAnimation / SpriteComposition hold its copy.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public LiberaFx.Services.Sprite.SpriteLibraryLink? SpriteLibrary { get; init; }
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
    /// <summary>Fluid 3D node (docs/design/fluid-3d.md): smoke, combustion or grid water in a box.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Fluid3DSettings? Fluid3D { get; init; }
    /// <summary>A fluid simulation (2D or 3D), not a particle system.</summary>
    [JsonIgnore]
    public bool IsFluid => Fluid2D is not null || Fluid3D is not null;
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Dictionary<string, GeneratedGpuResourceReference>? GeneratedResources { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public bool? FluidAutomaticPlane { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuGeneratedTextureConsumer>? GeneratedConsumers { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuResourcePlan? ResourcePlanDraft { get; init; }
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
    /// <summary>group-add (#360): the group of the library that the card uses; without it the group is empty.</summary>
    public Guid? GroupAsset { get; init; }
    /// <summary>group-add from the editor: the Graph Group node itself. Not part of a plan's JSON.</summary>
    [JsonIgnore]
    public GraphNodeSnapshot? Group { get; init; }
    public AttributeDeclaration? Attribute { get; init; }
    public AttributeWrite? Write { get; init; }
    public FlowStep? Flow { get; init; }
    public KernelGraph? Kernel { get; init; }
    public string? Text { get; init; }
    public uint? Capacity { get; init; }
    /// <summary>seed (#213): the system Seed, as a CPU Particle's Seed.</summary>
    public uint? Seed { get; init; }
    public uint? InitialBurst { get; init; }
    public double? SpawnRate { get; init; }
    public ResourceDeclaration? Resource { get; init; }
    public string? AssetPath { get; init; }
    public string? Material { get; init; }
    public double? SizeScale { get; init; }
    public GpuSpriteRenderer? SpriteRenderer { get; init; }
    public Fluid2DSettings? Fluid2D { get; init; }
    public Fluid3DSettings? Fluid3D { get; init; }
    public GeneratedGpuResourceReference? GeneratedResource { get; init; }
    public bool? AutomaticPlane { get; init; }
    public Fluid2DForceNode? FluidForce { get; init; }
    public GpuGeneratedTextureConsumer? GeneratedConsumer { get; init; }
    /// <summary>field-add / field-update (matched by id) / field-remove (by id).</summary>
    public FieldDescriptor? Field { get; init; }
    /// <summary>constraints (set the whole Constraints section, #108) / constraints-remove.</summary>
    public GpuConstraintSettings? Constraints { get; init; }
}

/// <summary>Portable program plus non-portable authoring state, committed as one CPU undo command.</summary>
public static class GpuParticleEditorService
{
    public static readonly GraphNodeKind Kind = new("GpuParticle");
    /// <summary>Fluid 2D node (#82): a field provider sharing the GPU workspace storage.</summary>
    public static readonly GraphNodeKind FluidKind = new("Fluid2D");
    /// <summary>Fluid 3D node: the same storage, a 3D grid placed by its Draw Matrix.</summary>
    public static readonly GraphNodeKind Fluid3DKind = new("Fluid3D");
    public const string ParameterId = "gpuState";
    public const int MaxStateBytes = 8 * 1024 * 1024;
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
        var mapped = state with
        {
            Program = GpuKernelGroups.MapGroups(MapFieldProviders(state.Program, ids), ids),
            GeneratedResources = state.GeneratedResources?.ToDictionary(pair => pair.Key,
                pair => ids.TryGetValue(pair.Value.ProducerNodeId, out var replacement)
                    ? pair.Value with { ProducerNodeId = replacement } : pair.Value),
            GeneratedConsumers = state.GeneratedConsumers?.Where(consumer => ids.ContainsKey(consumer.TargetNodeId))
                .Select(consumer => consumer with { TargetNodeId = ids[consumer.TargetNodeId] }).ToArray()
        };
        return (node.Parameters ?? []).Where(parameter => parameter.Id != ParameterId)
            .Append(new NodeParameterSnapshot(ParameterId, "gpuState", JsonSerializer.SerializeToElement(mapped, Json))).ToArray();
    }

    public static bool IsGpu(GraphNodeKind kind) => kind == Kind || kind == FluidKind || kind == Fluid3DKind;
    public static bool IsFluid(GraphNodeKind kind) => kind == FluidKind || kind == Fluid3DKind;
    public static bool IsFluid3D(GraphNodeKind kind) => kind == Fluid3DKind;
    // Field providers keep their references when copied or pasted with their consumers.
    private static GpuProgram MapFieldProviders(GpuProgram program, IReadOnlyDictionary<Guid, Guid> ids) =>
        program.Fields is not { Count: > 0 } fields ? program : program with
        {
            Fields = fields.Select(field => field.Provider is { } provider && ids.TryGetValue(provider.ProducerNodeId, out var replacement)
                ? field with { Provider = provider with { ProducerNodeId = replacement } } : field).ToList()
        };
    public static string RendererTypeName(GpuEditorState state, FlowStep flow) =>
        flow.Kind != FlowKind.RenderSprite ? RendererTypeName(flow.Kind) :
        state.RendererSettings.GetValueOrDefault(flow.Id)?.Renderer switch
        {
            GpuSpriteRenderer.Model => "GPU Model Renderer",
            GpuSpriteRenderer.Metaball => "GPU Metaball Renderer",
            GpuSpriteRenderer.Decal => "GPU Decal Renderer",
            _ => RendererTypeName(flow.Kind)
        };
    public static string RendererTypeName(FlowKind kind) => kind switch
    {
        FlowKind.RenderSprite => "GPU Sprite Renderer",
        _ => kind.ToString()
    };
    public static string? RendererName(GpuEditorState state, FlowStep flow) => flow.Kind switch
    {
        FlowKind.RenderSprite => state.RendererSettings.GetValueOrDefault(flow.Id)?.Name,
        _ => null
    };
    public static string RendererDisplayName(GpuEditorState state, FlowStep flow) =>
        RendererName(state, flow) is { } name && name != flow.Id
            ? $"{RendererTypeName(state, flow)} · {name}" : RendererTypeName(state, flow);
#if !LIBERAFX_CONVERTER
    public static GpuEditorState ReadState(GraphNodeViewModel node) => IsGpu(node.Definition.Kind)
        ? ReadState(node.Parameters, node.Id, node.Definition.Kind) : throw new ArgumentException("Node is not a GPU Particle.");
#endif
    public static GpuEditorState ReadState(GraphNodeSnapshot node) => IsGpu(node.Kind)
        ? ReadState(node.Parameters, node.Id, node.Kind) : throw new ArgumentException("Node is not a GPU Particle.");
    internal static GraphNodeSnapshot WithState(GraphNodeSnapshot node, GpuEditorState state) => node with
    {
        Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != ParameterId), new(ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, Json))]
    };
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
    private static GpuEditorState InitialState(Guid id, GraphNodeKind kind) => IsFluid3D(kind)
        ? new() { Fluid3D = Fluid3DPresets.Create(Fluid3DModel.Smoke) } : IsFluid(kind) ? new()
    {
        Fluid2D = new() { FieldDepth = 0 },
        FluidRenderer = new(Fluid2DPresets.RendererMaterial(Fluid2DModel.Smoke), 1)
    } : new()
    {
        Program = GpuSamples.CreateEmitter() with { Id = "gpu_" + id.ToString("N") },
        RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) }
    };
    internal static GpuEditorState ReadState(IReadOnlyList<NodeParameterSnapshot>? parameters, Guid id, GraphNodeKind? kind = null)
    {
        var value = parameters?.FirstOrDefault(p => p.Id == ParameterId)?.Value;
        if (value is null || value.Value.GetRawText() == "{}")
            return InitialState(id, kind ?? Kind);
        if (!IsStateValue(value.Value))
            throw new InvalidDataException(OperatorProblem(value.Value) is { } problem
                ? $"GPU Particle {id:D}: {problem}" : "Invalid GPU workspace state.");
        return value.Value.Deserialize<GpuEditorState>(Json)!;
    }
#if !LIBERAFX_CONVERTER
    public static GpuProgram ReadProgram(GraphNodeViewModel node) => ReadState(node).Program;
#endif
    public static GpuProgram ReadProgram(GraphNodeSnapshot node) => ReadState(node).Program;

    /// <summary>#294: the first GPU node of a saved state whose operator name cannot be read; null when all can.</summary>
    public static string? OperatorProblem(JsonElement state) =>
        state.ValueKind == JsonValueKind.Object && state.TryGetProperty("program", out var program)
            ? GpuOperatorNames.Problem(program) : null;

    /// <summary>#320: the GPU nodes anywhere in a graph whose operator no installed node pack has (they are kept, as UnknownNodes are).</summary>
    public static IEnumerable<(GraphNodeSnapshot Particle, GpuNode Node)> MissingOperators(GraphSnapshot graph)
    {
        // Reading the project read every operator's name, so without a missing one no state is read again.
        if (!GpuOperatorNames.AnyFromPacks) yield break;
        foreach (var particle in graph.Nodes)
        {
            if (IsGpu(particle.Kind))
                foreach (var node in ReadState(particle).Program.Kernels.SelectMany(kernel => kernel.Nodes))
                    if (GpuOperatorNames.IsMissing(node.Op)) yield return (particle, node);
            if (particle.ChildGraph is { } child)
                foreach (var inner in MissingOperators(child)) yield return inner;
        }
    }

    public static bool IsStateValue(JsonElement value)
    {
        if (value.ValueKind != JsonValueKind.Object || Encoding.UTF8.GetByteCount(value.GetRawText()) > MaxStateBytes)
            return false;
        if (value.GetRawText() == "{}") return true;
        try
        {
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
            if (state.Fluid3D is { } volume)
            {
                if (state.Fluid2D is not null || state.FluidRenderer is not null) return false;
                Fluid3DCompiler.Validate(volume);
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
            if (p.Id is not { Length: > 0 and <= 128 } || p.Capacity == 0 ||
                p.Version != 1 ||
                (ulong)p.Capacity * ParticleAbi.Stride > new GpuLimits().MaxParticleBytes ||
                p.Kernels.Count > 64 || p.Flow.Count > 128 || p.Resources.Count > 64 || p.Attributes.Count > 64 ||
                p.Attributes.Any(a => a is null || a.Id is not { Length: > 0 and <= 128 } || !Enum.IsDefined(a.Type)) ||
                p.Flow.Any(f => f is null || f.Id is not { Length: > 0 and <= 128 } || !Enum.IsDefined(f.Kind) ||
                    f.Kernel is { Length: > 128 } || f.Resource is { Length: > 128 } ||
                    f.SpawnShape is { } shape && (!Enum.IsDefined(shape.Kind) || shape.PointSet is { Length: > 128 } ||
                        shape.Picked is not null && !LiberaFx.Converter.Cpu.EmitShapes.Picks.Contains(shape.Picked) || shape.HalfExtents is null ||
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
                        n.Inputs is null || n.Value is null || n.Inputs.Count > (GpuOperatorNames.IsFromPack(n.Op) ? 64 : GpuOperationRegistry.Operations.TryGetValue(n.Op, out var descriptor) ? Math.Max(4, descriptor.MaxInputs) : 4) ||
                        n.Value.Count > (GpuOperatorNames.IsFromPack(n.Op) ? 64 : GpuOperationRegistry.MaxValues(n.Op)) ||
                        !Enum.IsDefined(n.Op) && !GpuOperatorNames.IsFromPack(n.Op) || !Enum.IsDefined(n.Type) ||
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
                    r.Value.Material != "builtin:default-sprite-alpha" ||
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

    /// <summary>Adds a Fluid 2D to the Local Field graph of the scope <paramref name="graph"/> shows (#183). Outside a Local
    /// Field graph the document opens that scope's Local Field graph first (adding it when the scope has none) and the node
    /// is created there: the returned node belongs to <c>graph.Document</c>.</summary>
    public static GraphNodeViewModel CreateFluid(GraphWorkspaceViewModel graph, double x = 80, double y = 80) =>
        CreateLocalFieldProvider(graph, FluidKind, x, y);

    /// <summary>Adds a Fluid 3D the same way as <see cref="CreateFluid"/>.</summary>
    public static GraphNodeViewModel CreateFluid3D(GraphWorkspaceViewModel graph, double x = 80, double y = 80) =>
        CreateLocalFieldProvider(graph, Fluid3DKind, x, y);

    private static GraphNodeViewModel CreateLocalFieldProvider(GraphWorkspaceViewModel graph, GraphNodeKind kind, double x, double y)
    {
        if (!double.IsFinite(x) || !double.IsFinite(y)) throw new ArgumentException("Fluid node coordinates must be finite.");
        if (graph.IsLocalFieldLayer) return graph.CreateNode(kind, x, y);
        var document = graph.Document;
        var scope = LocalFieldScopes.ScopeOfPath(document.LocalFieldScopeTree(), graph.GraphPath);
        if (!document.EnterLocalFieldGraph(scope.GraphPath))
            throw new InvalidOperationException("A fluid belongs in a Local Field graph; this scope's Local Field graph could not be opened.");
        return document.CreateNode(kind, x, y);
    }
#endif

    public static IEnumerable<ResourceDeclaration> TextureResources(GpuEditorState state) =>
        !state.IsFluid ? state.Program.Resources.Where(resource =>
            resource.Kind is ResourceKind.Texture2D or ResourceKind.FlowMap2D) : [];

#if !LIBERAFX_CONVERTER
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
    /// <param name="child">The graph of the GPU Particle, for the Graph Groups in its kernels.</param>
    public static IReadOnlyList<GpuDiagnostic> Diagnostics(GpuEditorState state, GraphSnapshot? child)
    {
        var problems = Diagnostics(state);
        return GpuKernelGroups.Problems(state, child) is { Count: > 0 } groups ? [.. problems, .. groups] : problems;
    }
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
        if (state.Fluid3D is { } volume)
        {
            try
            {
                Fluid3DCompiler.Validate(volume);
                if (Fluid3DCompiler.OwnedBytes(volume) > 256UL * 1024 * 1024)
                    return [new("FluidBudget", "A 3D fluid owns at most 256 MiB of GPU buffers (144 bytes per cell).")];
                return [];
            }
            catch (ArgumentException e)
            {
                return [new("FluidSettings", e.Message)];
            }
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
        return GpuCompiler.Validate(state.Program).Concat(state.Drafts.SelectMany(d => d.Value.Diagnostics)).ToArray();
    }

#if !LIBERAFX_CONVERTER
    public static void SetRendererName(GraphWorkspaceViewModel graph, Guid container, string flowId, string? name)
    {
        var node = graph.GetNode(container);
        if (!IsGpu(node.Definition.Kind) || graph.IsReadOnly || node.IsLocked || node.IsParameterLocked(ParameterId))
            throw new InvalidOperationException("Select an unlocked GPU Particle.");
        if (name is not null && (string.IsNullOrWhiteSpace(name) || name.Length > 128 || name.Any(char.IsControl)))
            throw new ArgumentException("Renderer name must contain 1..128 non-control characters.");
        var state = ReadState(node);
        var flow = state.Program.Flow.SingleOrDefault(flow => flow.Id == flowId &&
            flow.Kind == FlowKind.RenderSprite)
            ?? throw new ArgumentException("Select a Sprite renderer.");
        if (RendererName(state, flow) == name) return;
        var settings = new Dictionary<string, GpuRendererSettings>(state.RendererSettings);
        settings[flowId] = (settings.GetValueOrDefault(flowId) ?? new GpuRendererSettings()) with { Name = name };
        var value = JsonSerializer.SerializeToElement(state with { RendererSettings = settings }, Json);
        if (!IsStateValue(value)) throw new InvalidDataException("Invalid GPU renderer name.");
        graph.SetParameter(node, ParameterId, value);
    }

    public static GpuEditorState Apply(GraphWorkspaceViewModel graph, Guid container, IReadOnlyList<GpuEdit> edits,
        bool requireValid = false)
    {
        var node = graph.GetNode(container);
        if (!IsGpu(node.Definition.Kind)) throw new ArgumentException("Select a GPU Particle container.");
        if (requireValid) ParticleTopology.RejectUnsupported(node.Parameters);
        if (edits.Count > 4096 || edits.Any(e => e is null)) throw new ArgumentException("GPU plan exceeds 4096 edits or contains a null edit.");
        var state = GpuKernelGroups.WithPins(ReadState(node), node.ChildGraph);
        // Deep-copy before staging: failed plans never mutate the existing workspace.
        state = JsonSerializer.Deserialize<GpuEditorState>(JsonSerializer.Serialize(state, Json), Json)!;
        var child = node.ChildGraph;
        foreach (var edit in edits)
        {
            if (edit.Action != "group-add") { state = Stage(state, edit); continue; }
            (state, child) = GpuKernelGroups.Add(graph, node, state, child!, edit);
        }
        if (IsFluid3D(node.Definition.Kind) != state.Fluid3D is not null ||
            (IsFluid(node.Definition.Kind) && !IsFluid3D(node.Definition.Kind)) != state.Fluid2D is not null)
            throw new ArgumentException(IsFluid3D(node.Definition.Kind) ? "A Fluid 3D node always simulates a 3D fluid."
                : IsFluid(node.Definition.Kind) ? "A Fluid 2D node always simulates a fluid."
                : "Add a Fluid 2D or Fluid 3D node to simulate a fluid; GPU Particles read it as a field.");
        var value = JsonSerializer.SerializeToElement(state, Json);
        if (!IsStateValue(value)) throw new ArgumentException("GPU state exceeds authoring limits.");
        if (requireValid && Diagnostics(state, child) is { Count: > 0 } errors) throw new GpuValidationException(errors);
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
            graph.SetGpuStateAndEmission(node, value, child! with
                { Nodes = child.Nodes.Select(n => n.Id == stage.Id ? updated : n).ToArray() });
        }
        else if (!ReferenceEquals(child, node.ChildGraph)) graph.SetGpuStateAndEmission(node, value, child!);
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
        if (edit.Action == "fluid3d-settings" && state.Fluid3D is not null)
        {
            var volume = edit.Fluid3D ?? throw new ArgumentException("3D fluid settings are required.");
            Fluid3DCompiler.Validate(volume);
            return state with { Fluid3D = volume };
        }
        if (state.Fluid3D is not null && edit.Action is "fluid-consumer-bind" or "fluid-consumer-remove" or "fluid-output" or "fluid-renderer")
            throw new ArgumentException("A Fluid 3D node draws its own volume; it has no texture outputs.");
        if (state.Fluid3D is not null)
            throw new ArgumentException("A Fluid 3D node is edited with fluid3d-settings.");
        if (edit.Action == "fluid-settings" && state.Fluid2D is not null)
        {
            var fluid = edit.Fluid2D ?? throw new ArgumentException("Fluid settings are required.");
            return state with { Fluid2D = fluid with { FieldDepth = fluid.FieldDepth ?? state.Fluid2D.FieldDepth ?? 0 },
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
            var current = state.RendererSettings.GetValueOrDefault(flow.Id) ?? new GpuRendererSettings();
            state.RendererSettings[flow.Id] = current with {Material=edit.Material ?? current.Material,SizeScale=edit.SizeScale ?? current.SizeScale,
                Renderer=edit.SpriteRenderer ?? current.Renderer};
            // Renderers take textures only through their materials: a render step keeps no texture of its own.
            if (flow.Resource is not null)
                p.Flow[p.Flow.IndexOf(flow)] = flow with { Resource = null };
            return state;
        }
        if (edit.Action == "constraints")
        {
            // InvMass is declared so Spawn can write it (pins); Spawn writes 1 when it does not.
            if (!p.Attributes.Any(a => a.Id == GpuConstraints.InvMassAttribute))
                p.Attributes.Add(new AttributeDeclaration(GpuConstraints.InvMassAttribute, GpuType.Float));
            return state with { Program = p with { Constraints = edit.Constraints ?? throw new ArgumentException("Constraint settings required.") } };
        }
        if (edit.Action == "constraints-remove")
            return state with { Program = p with { Constraints = null } };
        if (edit.Action == "capacity")
            return state with { Program = p with { Capacity = edit.Capacity ?? throw new ArgumentException("Capacity required.") } };
        if (edit.Action == "seed")
        {
            // Whole numbers below 2^24, as a CPU Particle's Seed (a float setting).
            var seed = edit.Seed ?? throw new ArgumentException("Seed required.");
            if (seed >= 1u << 24) throw new ArgumentException("Seed must be between 0 and 16777215.");
            return state with { Program = p with { Seed = seed == 1 ? null : seed } };
        }
        if (edit.Action == "flow-add")
        {
            var flow = edit.Flow ?? throw new ArgumentException("Flow required.");
            if (p.Flow.Any(f => f.Id == flow.Id)) throw new ArgumentException("Duplicate flow ID.");
            p.Flow.Add(flow);
            if (edit.SpriteRenderer is { } spriteRenderer)
            {
                if (flow.Kind != FlowKind.RenderSprite)
                    throw new ArgumentException("A sprite renderer type applies only to a GPU sprite step.");
                state.RendererSettings[flow.Id] = new GpuRendererSettings(Renderer: spriteRenderer);
            }
            if (flow.Kind == FlowKind.RenderSprite && flow.Resource is not null)
                throw new ArgumentException("A GPU render step has no texture of its own; its material supplies textures.");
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
                // #320: the text has no word for such a node, so applying it would delete what is being kept.
                if (GpuGroupCards.HasAny(k)) throw new GpuValidationException([new("GroupText", "The text is not applied: a kernel with a Graph Group is edited as a graph, and its text only shows what runs.", k.Id)]);
                if (k.Nodes.FirstOrDefault(item => GpuOperatorNames.IsFromPack(item.Op)) is { } kept)
                    throw new GpuValidationException([new("MissingOperator", $"The text is not applied: it would delete node '{kept.Id}', for which it has no word. {(GpuOperatorNames.IsMissing(kept.Op) ? GpuOperatorNames.MissingProblem(kept.Op) : GpuOperatorNames.FullName(kept.Op))}", k.Id, kept.Id)]);
                DslLoweringOptions? maps = null;
                try
                {
                    var emitted = GpuDsl.Emit(k, resources: GpuFieldSlots.Resources(p));
                    if (emitted.Text == text)
                        maps = new() { NodeIdsBySpan = emitted.NodeIdsBySpan, WriteIdsBySpan = emitted.WriteIdsBySpan };
                }
                catch (GpuValidationException) { } // without span maps the source still shows, only without node highlighting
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
            if (GpuGroupCards.Is(n.Op)) throw new ArgumentException("A Graph Group is added with group-add.");
            if (k.Nodes.Any(n2 => n2.Id == n.Id)) throw new ArgumentException("Duplicate node ID.");
            k.Nodes.Add(n);
            state.Positions[Key(k.Id, n.Id)] = edit.Position ?? new(60 + k.Nodes.Count * 30, 60 + k.Nodes.Count * 40);
        }
        else if (edit.Action == "remove")
        {
            // The outputs of a Graph Group go with its card.
            var gone = k.Nodes.Where(n => n.Id == edit.NodeId || n.Op == GpuOp.GroupOutput && n.Inputs.Contains(edit.NodeId!)).Select(n => n.Id).ToHashSet(StringComparer.Ordinal);
            if (!gone.Contains(edit.NodeId!)) throw new ArgumentException("Node not found.");
            k.Nodes.RemoveAll(n => gone.Contains(n.Id));
            foreach (var n in k.Nodes)
                for (var i = 0; i < n.Inputs.Count; i++) if (gone.Contains(n.Inputs[i])) n.Inputs[i] = "";
            k.Writes.RemoveAll(w => gone.Contains(w.Value));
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
            var descriptor = GpuOperationRegistry.Describe(n.Op);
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
            if (n.Op == GpuOp.Choose && GpuSelect.TypeOf(k, n, edit.Input, edit.Action == "connect"
                    ? k.Nodes.Single(candidate => candidate.Id == edit.SourceId).Type : null) is var chosen && chosen != n.Type)
                k.Nodes[k.Nodes.FindIndex(candidate => candidate.Id == n.Id)] = GpuSelect.WithType(n, chosen);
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
        if (Diagnostics(state) is { Count: > 0 } errors) throw new GpuValidationException(errors);
        if (state.IsFluid)
        {
            throw new GpuValidationException([new("FluidProgramType", "Fluids use resource passes, not particle register kernels.")]);
        }
        return GpuCompiler.Compile(state.Program);
    }
    public static string Export(GpuEditorState state, string format)
    {
        if (state.Fluid3D is { } volume)
        {
            if (Diagnostics(state) is { Count: > 0 } errors) throw new GpuValidationException(errors);
            // The kernels are the shader SDK module Core/Shared/Shaders/Fluid3D (fixed, not per effect).
            return format == "json" ? Fluid3DCompiler.Serialize(volume)
                : throw new ArgumentException("A 3D fluid exports its settings as json; its shaders come from the shader SDK module Fluid3D.");
        }
        if (format == "resources") return GpuResourcePlanCompiler.Serialize(ResourcePlan(state));
        if (state.Fluid2D is { } fluid)
        {
            if (Diagnostics(state) is { Count: > 0 } errors)
            {
                throw new GpuValidationException(errors);
            }
            // The kernels are the shader SDK module Core/Shared/Shaders/Fluid2D (fixed, not per effect).
            return format == "json" ? Fluid2DCompiler.Serialize(fluid)
                : throw new ArgumentException("A 2D fluid exports its settings as json; its shaders come from the shader SDK module Fluid2D.");
        }
        var compiled = Compile(state);
        return format switch
        {
            "json" => compiled.CanonicalJson,
            // The register packets the shared interpreter runs (shader SDK module GpuParticle); there is no per-effect shader.
            "packets" => System.Text.Json.JsonSerializer.Serialize(new
            {
                kernels = compiled.RegisterKernels.Select(kernel =>
                {
                    var base64 = Convert.ToBase64String(kernel.SerializeLittleEndian());
                    return new
                    {
                        id = kernel.KernelId, stage = kernel.Stage.ToString(), base64,
                        operators = GpuOperatorNames.Used(base64, kernel.ProjectOperators).Select(item => new { op = item.Op, name = item.Name }),
                        operatorPacks = kernel.Packs
                    };
                })
            }, new System.Text.Json.JsonSerializerOptions { WriteIndented = true }),
            _ => throw new ArgumentException("Format must be json or packets.")
        };
    }
    public static string SafeFileName(string id) =>
        new string(id.Take(80).Select(c => char.IsAsciiLetterOrDigit(c) || c is '_' or '-' ? c : '_').ToArray());
    public static object ExportMetadata(GpuEditorState state, string format)
    {
        if (state.Fluid3D is { } volume)
            return new { purpose = "Fluid3D", module = "fluid-3d", passes = Fluid3DCompiler.Step(volume).Count,
                ownedBytes = Fluid3DCompiler.OwnedBytes(volume), resources = Fluid3DCompiler.Resources(volume) };
        if (format == "resources") return new
        {
            purpose = "ResourcePlanSource", runtimeExecuted = false,
            runtimeSupported = state.Fluid2D is not null && ResourcePlanRuntimeSupported(state),
            compiled = GpuResourcePlanCompiler.Compile(ResourcePlan(state))
        };
        if (format is not ("json" or "packets")) throw new ArgumentException("Format must be json, packets or resources.");
        if (Diagnostics(state) is { Count: > 0 } errors)
        {
            throw new GpuValidationException(errors);
        }
        return state.Fluid2D is { } fluid ? Fluid2DCompiler.Metadata(fluid)
            : Compile(state).GetExportMetadata();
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
