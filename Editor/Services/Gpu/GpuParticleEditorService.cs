using System.Text.Json.Serialization.Metadata;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Services.Gpu;

/// <summary>
/// GPU renderer types of a render step, matching the CPU Sprite and Model renderers.
/// A Sprite step draws a quad with its material (the flipbook of its sprite data plays in the material);
/// a Model step draws the engine model of its GPU Model Renderer with engine instancing.
/// </summary>
public enum GpuSpriteRenderer { Sprite, Model, Metaball, Decal, Light }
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
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
        TypeInfoResolver = new DefaultJsonTypeInfoResolver { Modifiers = { WithoutProgramOfFluid } }
    };

    /// <summary>A fluid has no program of its own: nothing reads one, so none is saved.</summary>
    private static void WithoutProgramOfFluid(JsonTypeInfo type)
    {
        if (type.Type != typeof(GpuEditorState)) return;
        type.Properties.Single(property => property.Name == "program").ShouldSerialize = (state, _) => !((GpuEditorState)state).IsFluid;
    }

    public static IReadOnlyList<NodeParameterSnapshot>? RemapReferences(GraphNodeSnapshot node,
        IReadOnlyDictionary<Guid, Guid> ids, bool cloneRendererIdentity = false)
    {
        if (!IsGpu(node.Kind)) return node.Parameters;
        var state = ReadState(node);
        var mapped = state with
        {
            Program = GpuKernelGroups.MapGroups(state.Program, ids),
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
    public static string RendererTypeName(GpuEditorState state, FlowStep flow) =>
        flow.Kind != FlowKind.RenderSprite ? RendererTypeName(flow.Kind) :
        state.RendererSettings.GetValueOrDefault(flow.Id)?.Renderer switch
        {
            GpuSpriteRenderer.Model => "GPU Model Renderer",
            GpuSpriteRenderer.Metaball => "GPU Metaball Renderer",
            GpuSpriteRenderer.Decal => "GPU Decal Renderer",
            GpuSpriteRenderer.Light => "GPU Light Renderer",
            _ => RendererTypeName(flow.Kind)
        };
    public static string RendererTypeName(FlowKind kind) => kind switch
    {
        FlowKind.RenderSprite => "GPU Sprite Renderer",
        _ => kind.ToString()
    };
    public static GpuEditorState ReadState(GraphNodeSnapshot node) => IsGpu(node.Kind)
        ? ReadState(node.Parameters, node.Id, node.Kind, node.Name) : throw new ArgumentException("Node is not a GPU Particle.");
    internal static GraphNodeSnapshot WithState(GraphNodeSnapshot node, GpuEditorState state) => node with
    {
        Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != ParameterId), new(ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, Json))]
    };
    internal static GpuEditorState WithEmissionDefaults(GpuEditorState state, GraphSnapshot? child) =>
        ParticleEmission.TryStaticDefaults(child, out var rate, out var burst)
            ? state with { Program = state.Program with { SpawnRate = rate, InitialBurst = burst == 0 ? null : burst } } : state;
    internal static GpuEditorState InitialState(Guid id, GraphNodeKind kind) => IsFluid3D(kind)
        ? new() { Fluid3D = Fluid3DPresets.Create(Fluid3DModel.Smoke) } : IsFluid(kind) ? new()
    {
        Fluid2D = new(),
        FluidRenderer = new(Fluid2DPresets.RendererMaterial(Fluid2DModel.Smoke), 1)
    } : new()
    {
        Program = GpuSamples.CreateEmitter() with { Id = "gpu_" + id.ToString("N") },
        RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) }
    };
    /// <summary>The node for a message about its state.</summary>
    internal static string Title(GraphNodeKind kind, string? name, Guid id) =>
        (IsFluid3D(kind) ? "Fluid 3D" : IsFluid(kind) ? "Fluid 2D" : "GPU Particle") + (name is null ? $" {id:D}" : $" \"{name}\" ({id:D})");
    internal static GpuEditorState ReadState(IReadOnlyList<NodeParameterSnapshot>? parameters, Guid id, GraphNodeKind? kind = null, string? name = null)
    {
        var value = parameters?.FirstOrDefault(p => p.Id == ParameterId)?.Value;
        if (value is null || value.Value.GetRawText() == "{}")
            return InitialState(id, kind ?? Kind);
        if (!IsStateValue(value.Value))
            throw new InvalidDataException(OperatorProblem(value.Value) is { } problem
                ? $"{Title(kind ?? Kind, name, id)}: {problem}" : "Invalid GPU workspace state.");
        return value.Value.Deserialize<GpuEditorState>(Json)!;
    }
    public static GpuProgram ReadProgram(GraphNodeSnapshot node) => ReadState(node).Program;

    /// <summary>What a saved state has that cannot be read: the first GPU node with an unknown operator name (#294). Null when there is none.</summary>
    public static string? OperatorProblem(JsonElement state) => state.ValueKind != JsonValueKind.Object || !state.TryGetProperty("program", out var program) ? null : GpuOperatorNames.Problem(program);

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
                state.ResourceAssetPaths is null ||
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
            if (state.FluidRenderer is { } renderer &&
                (renderer.Material != Fluid2DPresets.RendererMaterial(state.Fluid2D?.Model ?? Fluid2DModel.Smoke) || !double.IsFinite(renderer.SizeScale) ||
                    renderer.SizeScale <= 0 || renderer.SizeScale > 10000))
            {
                return false;
            }
            var p = state.Program;
            if (p.Id is not { Length: > 0 and <= 128 } || p.Capacity == 0 ||
                p.Version != 1 ||
                (ulong)p.Capacity * GpuParticleLayout.FullBytes > new GpuLimits().MaxParticleBytes ||
                p.Kernels.Count > 64 || p.Flow.Count > 128 || p.Resources.Count > 64 || p.Attributes.Count > 64 ||
                p.Attributes.Any(a => a is null || a.Id is not { Length: > 0 and <= 128 } || !Enum.IsDefined(a.Type)) ||
                p.Flow.Any(f => f is null || f.Id is not { Length: > 0 and <= 128 } || !Enum.IsDefined(f.Kind) ||
                    f.Kernel is { Length: > 128 } || f.Resource is { Length: > 128 } ||
                    f.SpawnShape is { } shape && (!Enum.IsDefined(shape.Kind) || shape.PointSet is { Length: > 128 } ||
                        shape.Picked is not null && !LiberaFx.Converter.Cpu.EmitShapes.Picks.Contains(shape.Picked) || shape.HalfExtents is null ||
                        shape.HalfExtents.Count != 3 || shape.HalfExtents.Any(value => !double.IsFinite(value)) ||
                        !double.IsFinite(shape.Radius))) ||
                p.Resources.Any(r => r is null || r.Id is not { Length: > 0 and <= 128 } || !Enum.IsDefined(r.Kind)) ||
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

    public static IEnumerable<ResourceDeclaration> TextureResources(GpuEditorState state) =>
        !state.IsFluid ? state.Program.Resources.Where(resource =>
            resource.Kind == ResourceKind.Texture2D) : [];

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
                    return [new("ResourcePlanRuntimeUnsupported", HostTexts.Get("Fluid.ResourcePlanRuntimeUnsupported", "This resource plan is not supported by the current engine adapters. Restore the built-in plan before playback."))];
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
        return GpuCompiler.Validate(state.Program);
    }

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
    // A saved copy of the built-in plan, also of an older one, shows and plays today's.
    public static GpuResourcePlan ResourcePlan(GpuEditorState state) =>
        state.Fluid2D is { } fluid && ResourcePlanRuntimeSupported(state) ? Fluid2DCompiler.ResourcePlan(fluid) : state.ResourcePlanDraft ?? new GpuResourcePlan();

    public static bool ResourcePlanRuntimeSupported(GpuEditorState state) => state.ResourcePlanDraft is null ||
        state.Fluid2D is { } fluid && Fluid2DCompiler.IsBuiltInPlan(state.ResourcePlanDraft, fluid);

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
