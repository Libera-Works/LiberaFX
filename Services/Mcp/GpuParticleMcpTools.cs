using System.ComponentModel;
using System.Text.Json;
using Avalonia.Threading;
using LibraGpu.Core;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol.Server;
using ModelContextProtocol;

namespace LiberaFx.Services.Mcp;

[McpServerToolType]
public sealed class GpuParticleMcpTools
{
    private static string Json(object value) => JsonSerializer.Serialize(value, GpuParticleEditorService.Json);
    private static async Task<string> OnUi(Func<string> action) =>
        await Dispatcher.UIThread.InvokeAsync(() =>
        {
            try { return action(); }
            catch (GpuValidationException e) { throw new McpException(Json(new { diagnostics = e.Diagnostics })); }
            catch (Exception e) when (e is ArgumentException or FormatException or JsonException or InvalidDataException or KeyNotFoundException or InvalidOperationException)
            { throw new McpException(e.Message); }
        });
    [McpServerTool(Name = "gpu_describe"), Description("Discover GPU-only operation arities/type policies, fixed attributes/uniforms, limits and source-export capability. No CPU Signal/host nodes.")]
    public static string Describe() => Json(new
    {
        domain = "GpuParticle", purpose = "SourceExport", runtimeExecuted = false,
        operations = GpuOperationRegistry.Operations.Values,
        attributes = ParticleAbi.Attributes, uniforms = ParticleAbi.Uniforms, limits = new GpuLimits(),
        flowKinds = new[] { "Spawn", "Update", "RenderSprite" },
        trailChain = ParticleAuthoringCapabilities.TrailChain,
        sequentialRibbonDiagnostic = new
        {
            experimental = true, verified = false, target = "Unreal PIE vertex RGBA diagnostic or separately approved cooked-only material experiment",
            capacityMax = 256, staticSpawnRateRequired = true, materialDisplayed = false,
            modes = new[] { "Single", "Cross" }, widthProfile = "1..32 normalized-distance keys; UE-only, float precision",
            widthWave = "optional amplitude/distanceCycles/cyclesPerSecond/phaseCycles",
            trail = "optional per-particle actual history; PIE diagnostic and cooked material require root identity placement including exact origin; non-origin rejected pending precision-safe support; origin alone does not guarantee large-world or sub-ULP precision; maxParticles equals capacity 1..64, maxPoints 2..8, minDistance 0.0001..10000; seek unsupported; unverified",
            normalExport = false
        },
        sharedRibbonSprite = new
        {
            experimental = true, verified = false, exportAvailable = GpuParticleEditorService.SharedRibbonExportAvailable,
            add = "gpu_add_shared_ribbon_sprite", removeSprite = "gpu_remove_shared_ribbon_sprite",
            topologyName = "gpu_set_shared_topology_name", spriteName = "gpu_set_shared_sprite_name",
            limitations = "Unverified Unreal cooked-only Chain/Trail experiment. Sprite is builtin white with particle color, size and rotation; no Sprite material, texture or overrides. PIE and Local space are unavailable; World float/LWC precision and actual rendering are not guaranteed."
        },
        futureUnsupported = new[] { "RenderStartTexture", "ComputePass", "Quaternion" },
        resourceKinds = Enum.GetNames<ResourceKind>(),
        resourcePlanKinds = Enum.GetNames<GpuFlowResourceKind>(),
        resourcePlanActions = "resource-plan uses text: version-1 resource plan JSON; resource-plan-reset restores the built-in plan. Arbitrary plans are source contracts and are rejected for engine playback.",
        backendCapabilities = new[] { GpuBackendCapabilities.Unreal, GpuBackendCapabilities.Unity },
        textGrammar = "Restricted original typed DSL: let, @Attribute assignment, param(\"deltaTime\"), float2/3/4 constructors, registered math. Not VEX/HLSL.",
        editActions = new[] { "add", "remove", "update", "move", "connect", "disconnect", "write", "write-remove",
            "text", "draft", "discard-draft", "capacity", "flow-add", "flow-remove", "flow-move", "flow-update", "resource", "renderer",
            "fluid-settings", "fluid-renderer", "fluid-output", "field-add", "field-update", "field-remove",
            "fluid-force-add", "fluid-force-update", "fluid-force-remove", "fluid-consumer-bind", "fluid-consumer-remove",
            "resource-plan", "resource-plan-reset" },
        billboardMaterials = new[] { "builtin:unlit-alpha", "builtin:unlit-additive" },
        builtinTextures = new[] { "builtin:white" },
        editSchema = new
        {
            action = "required string", kernelId = "kernel ID for node/text/write actions",
            node = "{id,op,type,inputs:string[],value:number[],attribute?,uniform?,componentIndex?}",
            nodeId = "node / write / flow ID", sourceId = "connection source node ID", input = "zero-based input / flow index",
            position = "{x,y}", write = "{id,attribute,value}", text = "DSL, or version-1 resource plan JSON for resource-plan",
            flow = "{id,kind,kernel?,resource?}", capacity = "uint",
            resource = "{id,kind,width,height,flowMap?}", assetPath = "Engine asset reference or builtin:white for billboards. For FlowMap2D select a Texture2D; linear RG data is recommended.",
            material = "Billboard preset for renderer, or builtin:fluid-alpha for fluid-renderer", sizeScale = "Finite draw-size multiplier in (0,10000]",
            spriteRenderer = "Sprite or SpriteAnimation, for flow-add of a RenderSprite step or renderer; SpriteAnimation draws the Sprite editor animation (same renderer types as CPU)",
            fluid2D = "Replacement Fluid2DSettings for fluid-settings on a Fluid2D node.",
            field = "FieldDescriptor {id,name,semantic,valueType,unit,sampling?,outOfBounds?,defaultValue?,backend,provider:{producerNodeId,outputId}} for field-add/field-update; field-remove needs only id. Build one from fields.fluid2DOutputs.",
            generatedResource = "{producerNodeId,outputId}; replaces assetPath for a same-scope generated source",
            automaticPlane = "null=automatic, true=on, false=off",
            generatedConsumer = "{targetNodeId,parameterId,outputId} for fluid-consumer-bind/remove",
            fluidForce = "{id,kind,x,y,strength,frequency,seed,octaves,roughness,animationSpeed,inputA?,inputB?}; inputs refer to earlier node IDs"
        },
        fields = new
        {
            summary = "Fields (#82) are spatial data with a semantic, unit and out-of-bounds policy. A GPU Particle declares the fields it reads (field-add) and samples them with sampleField(\"name\", position) or fieldInside(\"name\", position); no Flow Map is involved.",
            fluid2DOutputs = LibraGpu.Core.Fields.FieldProviders.Fluid2D,
            semantics = Enum.GetNames<LibraGpu.Core.Fields.FieldSemantic>(), units = Enum.GetNames<LibraGpu.Core.Fields.FieldUnit>(),
            outOfBounds = Enum.GetNames<LibraGpu.Core.Fields.FieldOutOfBounds>(),
            engines = "Unreal first. Unity and Godot reject packages with fields until they gain support.",
            cpuReadback = false
        },
        fluid2D = new
        {
            kind = "Fluid2D", node = "Create a Fluid2D graph node; it always simulates a fluid and provides fields.", settings = new Fluid2DSettings(),
            models = Enum.GetNames<Fluid2DModel>(), forceKinds = Enum.GetNames<Fluid2DForceKind>(),
            presets = Enum.GetValues<Fluid2DModel>().Select(model => new
            {
                model, settings = Fluid2DPresets.Create(model), material = Fluid2DPresets.RendererMaterial(model)
            }),
            resources = Fluid2DCompiler.Resources(new()), passes = Fluid2DCompiler.Step(new()),
            packageVersion = 2, generatedPackageVersion = 3, material = "builtin:fluid-alpha",
            limits = "Grid8-1024, pressure1-128, substeps1-64, force nodes0-8. Smoke, side-view free surface, flat-bed shallow water and fuel/temperature combustion. No 3D execution, arbitrary runtime passes or writable main-framebuffer binding."
        }
    });

    [McpServerTool(Name = "gpu_enable_ribbon_diagnostic", Destructive = false, OpenWorld = false)]
    [Description("Replace the unmodified default Billboard with an unverified experimental GPU Ribbon renderer in the current root or Spawnable as one undoable edit. Requires capacity <=256, explicit rate and unmodified default billboard and emitter shape. This does not add a simultaneous Sprite consumer. Spawnable material export is Unreal cooked-only with separate authority; no normal export or shared independent topology.")]
    public static Task<string> EnableRibbonDiagnostic(ActiveGraphProvider activeGraph,
        [Description("GPU Particle GUID in the current root or Spawnable graph.")] string nodeId) =>
        OnUi(() =>
        {
            var id = Guid.Parse(nodeId);
            GpuParticleEditorService.EnableRibbonDiagnostic(activeGraph.Graph, id);
            var state = GpuParticleEditorService.ReadState(activeGraph.Graph.GetNode(id));
            return Json(new
            {
                nodeId, rendererId = state.Program.Flow[2].RendererId,
                displayName = activeGraph.Graph.GetNode(id).Name,
                verified = false, materialDisplayed = false, normalExport = false,
                spawnableExport = "libera_graph_export_spawnable_gpu_ribbon"
            });
        });

    [McpServerTool(Name = "gpu_set_ribbon_mode", Destructive = false, OpenWorld = false)]
    [Description("Set an enabled root or Spawnable GPU experimental Ribbon source to Single or Cross as one undoable edit, preserving Chain or Trail. Spawnable is Unreal cooked-only; unverified, no normal export.")]
    public static Task<string> SetRibbonMode(ActiveGraphProvider activeGraph,
            [Description("GPU Particle GUID in the current root or Spawnable graph.")] string nodeId,
            [Description("Exact mode: Single or Cross.")] string mode) =>
            OnUi(() =>
            {
                var id = Guid.Parse(nodeId);
                GpuParticleEditorService.SetRibbonMode(activeGraph.Graph, id, mode);
                return Json(new { nodeId, mode, verified = false, normalExport = false });
            });

    [McpServerTool(Name = "gpu_set_ribbon_renderer_name", Destructive = false, OpenWorld = false)]
    [Description("Set or clear the display name of the existing experimental GPU Ribbon renderer in the current root or Spawnable. This is an undoable editor label and never changes its renderer UUID or runtime binding.")]
    public static Task<string> SetRibbonRendererName(ActiveGraphProvider activeGraph,
        [Description("GPU Particle GUID in the current graph.")] string nodeId,
        [Description("Display name (1..128 characters), or null to use the particle name.")] string? name) =>
        OnUi(() =>
        {
            var id = Guid.Parse(nodeId);
            GpuParticleEditorService.SetRibbonRendererName(activeGraph.Graph, id, name);
            var state = GpuParticleEditorService.ReadState(activeGraph.Graph.GetNode(id));
            return Json(new { nodeId, rendererId = state.Program.Flow[2].RendererId, displayName = state.RibbonRendererName });
        });

    [McpServerTool(Name = "gpu_add_shared_ribbon_sprite", Destructive = false, OpenWorld = false)]
    [Description("Add an experimental shared GPU Ribbon/Sprite as one undoable edit, preserving an existing private Ribbon or unmodified default Billboard. Unreal cooked-only, unverified; Chain/Trail, builtin-white Sprite, no PIE or Local.")]
    public static Task<string> AddSharedRibbonSprite(ActiveGraphProvider activeGraph,
        [Description("GPU Particle GUID in the current root or Spawnable-only graph.")] string nodeId) =>
        OnUi(() =>
        {
            var id = Guid.Parse(nodeId);
            var graph = activeGraph.Graph;
            var state = GpuParticleEditorService.ReadState(graph.GetNode(id));
            if (state.Program.Version == 1) GpuParticleEditorService.AddSharedRibbonToBillboard(graph, id);
            else GpuParticleEditorService.AddSharedRibbonSprite(graph, id);
            state = GpuParticleEditorService.ReadState(graph.GetNode(id));
            return Json(new
            {
                nodeId, topology = state.Program.SharedTopology,
                ribbonRendererId = state.Program.Flow[2].RendererId,
                spriteRendererId = state.Program.Flow[3].RendererId,
                spriteFlowId = state.Program.Flow[3].Id,
                verified = false, exportAvailable = GpuParticleEditorService.SharedRibbonExportAvailable
            });
        });

    [McpServerTool(Name = "gpu_remove_shared_ribbon_sprite", Destructive = true, OpenWorld = false)]
    [Description("Remove the experimental shared GPU Sprite, keeping the Ribbon and a topology draft with the same UUID. The draft must be attached or explicitly deleted before export. One undoable edit.")]
    public static Task<string> RemoveSharedRibbonSprite(ActiveGraphProvider activeGraph,
        [Description("GPU Particle GUID in the current root or Spawnable-only graph.")] string nodeId) =>
        OnUi(() =>
        {
            var id = Guid.Parse(nodeId);
            GpuParticleEditorService.RemoveSharedRibbonSprite(activeGraph.Graph, id);
            return Json(new { nodeId, verified = false, exportAvailable = false,
                topology = ParticleTopology.Read(activeGraph.Graph.GetNode(id).Parameters) });
        });

    [McpServerTool(Name = "gpu_set_shared_topology_name", Destructive = false, OpenWorld = false)]
    [Description("Rename a GPU shared topology without changing its UUID. One undoable edit; not runtime approval.")]
    public static Task<string> SetSharedTopologyName(ActiveGraphProvider activeGraph,
        [Description("GPU Particle GUID in the current graph.")] string nodeId,
        [Description("Display name, 1..128 non-control characters.")] string name) =>
        OnUi(() =>
        {
            var id = Guid.Parse(nodeId);
            GpuParticleEditorService.SetSharedTopologyName(activeGraph.Graph, id, name);
            var state = GpuParticleEditorService.ReadState(activeGraph.Graph.GetNode(id));
            return Json(new { nodeId, topology = state.Program.SharedTopology, verified = false });
        });

    [McpServerTool(Name = "gpu_set_shared_sprite_name", Destructive = false, OpenWorld = false)]
    [Description("Rename or clear the GPU shared Sprite display name without changing its UUID. One undoable edit; not runtime approval.")]
    public static Task<string> SetSharedSpriteName(ActiveGraphProvider activeGraph,
        [Description("GPU Particle GUID in the current graph.")] string nodeId,
        [Description("Display name, or null for the default.")] string? name) =>
        OnUi(() =>
        {
            var id = Guid.Parse(nodeId);
            GpuParticleEditorService.SetSharedSpriteRendererName(activeGraph.Graph, id, name);
            var state = GpuParticleEditorService.ReadState(activeGraph.Graph.GetNode(id));
            return Json(new { nodeId, rendererId = state.Program.Flow[3].RendererId, displayName = state.SharedSpriteRendererName, verified = false });
        });

    [McpServerTool(Name = "gpu_set_ribbon_trail", Destructive = false, OpenWorld = false)]
    [Description("Select per-particle GPU Trail or sequential Chain, or edit Trail limits as one undoable edit. Spawnable material export is Unreal cooked-only and uses absolute World positions on native axes. Its unconnected Emitter Position defaults to Actor world translation; rotation and scale are not automatically applied. The separate root diagnostic retains its origin and identity restriction. Float precision and playback are unverified. No normal export or seek. GPU maxParticles must equal capacity, unlike CPU.")]
    public static Task<string> SetRibbonTrail(ActiveGraphProvider activeGraph,
        [Description("GPU Particle GUID in the current root or Spawnable graph.")] string nodeId,
        [Description("True enables or updates Trail; false selects Chain.")] bool enabled,
        [Description("Trail maximum, exactly the current GPU capacity, 1..64.")] int maxParticles,
        [Description("Points per particle, 2..8.")] int maxPoints = 8,
        [Description("Minimum movement, finite 0.0001..10000.")] double minDistance = 0.1) =>
        OnUi(() =>
        {
            var id = Guid.Parse(nodeId);
            GpuParticleEditorService.SetRibbonTrail(activeGraph.Graph, id,
                enabled ? new(maxParticles, maxPoints, minDistance) : null);
            var state = GpuParticleEditorService.ReadState(activeGraph.Graph.GetNode(id));
            return Json(new { nodeId, state.RibbonTrail, state.Program.Capacity, verified = false, seekSupported = false, normalExport = false });
        });

    [McpServerTool(Name = "gpu_set_ribbon_width_profile", Destructive = false, OpenWorld = false)]
    [Description("Set or remove the experimental UE GPU Ribbon width profile and optional wave in one undoable edit. Null profile with a wave explicitly uses an identity profile; both null disable the feature. GPU float conversion and distance ordering are validated; normal export and other engines are unsupported.")]
    public static Task<string> SetRibbonWidthProfile(ActiveGraphProvider activeGraph,
        [Description("GPU Particle GUID in the current root or Spawnable graph.")] string nodeId,
        [Description("Null or {widthScale,keys:[{distance,value,inSlope,outSlope,inWeight,outWeight,interpolation}]} with interpolation integer 0..2.")] JsonElement? profile = null,
        [Description("Null or {amplitude,distanceCycles,cyclesPerSecond,phaseCycles}.")] JsonElement? wave = null) =>
        OnUi(() =>
        {
            var profileValue = profile is { ValueKind: JsonValueKind.Null } ? null : profile;
            var waveValue = wave is { ValueKind: JsonValueKind.Null } ? null : wave;
            var actualProfile = profileValue is null && waveValue is not null
                ? JsonSerializer.SerializeToElement(GpuRibbonWidthProfile.Identity(), GpuParticleEditorService.Json)
                : profileValue;
            var shape = JsonSerializer.SerializeToElement(new
            {
                ribbonWidthProfile = actualProfile,
                ribbonWidthWave = waveValue
            });
            if (!GpuRibbonWidthValidation.ValidShape(shape))
                throw new InvalidDataException("Invalid GPU Ribbon width profile or wave fields.");
            var parsedProfile = actualProfile?.Deserialize<GpuRibbonWidthProfile>(GpuParticleEditorService.Json);
            var parsedWave = waveValue?.Deserialize<GpuRibbonWidthWave>(GpuParticleEditorService.Json);
            var id = Guid.Parse(nodeId);
            GpuParticleEditorService.SetRibbonWidthProfile(activeGraph.Graph, id, parsedProfile, parsedWave);
            var state = GpuParticleEditorService.ReadState(activeGraph.Graph.GetNode(id));
            return Json(new { nodeId, state.RibbonWidthProfile, state.RibbonWidthWave, verified = false, normalExport = false });
        });

    [McpServerTool(Name = "gpu_create_particle"), Description("Create a persistent GPU Particle CPU container with valid Spawn/Update/Billboard starter IR. Returns stable node ID; no GPU execution.")]
    public static async Task<string> Create(ActiveGraphProvider activeGraph,
        [Description("Horizontal graph coordinate.")] double x = 80,
        [Description("Vertical graph coordinate.")] double y = 80) =>
        await OnUi(() =>
        {
            var node = GpuParticleEditorService.Create(activeGraph.Graph, x, y);
            return Json(new { nodeId = node.Id, state = GpuParticleEditorService.ReadState(node), runtimeExecuted = false });
        });

    [McpServerTool(Name = "gpu_read_program"), Description("Read one GPU Particle's portable IR, authoring positions/text drafts and node/kernel/span diagnostics in the active graph.")]
    public static async Task<string> Read(ActiveGraphProvider activeGraph,
        [Description("GUID of a GPU container node in the active graph.")] string nodeId) =>
        await OnUi(() =>
        {
            var node = activeGraph.Graph.GetNode(Guid.Parse(nodeId));
            var state = GpuParticleEditorService.ReadState(node);
            var draft = ParticleTopology.Read(node.Parameters);
            return Json(new { nodeId, state, diagnostics = GpuParticleEditorService.Diagnostics(state),
                trailChainDraft = draft, warning = draft is null ? null : ParticleTopology.UnsupportedMessage });
        });

    [McpServerTool(Name = "gpu_apply_plan"), Description("Apply a bounded JSON array of GPU edits as one undo operation. Read editSchema from gpu_describe before constructing the plan. Invalid typed visual graphs may be retained; requireValid rejects the entire plan. Failed text replacement preserves original IR plus draft diagnostics.")]
    public static async Task<string> ApplyPlan(ActiveGraphProvider activeGraph,
        [Description("GUID of a GPU container node in the active graph.")] string nodeId,
        [Description("JSON string containing an array of edit objects matching gpu_describe's editSchema.")] string editsJson,
        [Description("Reject the whole plan if its typed visual graph cannot compile.")] bool requireValid = false) =>
        await OnUi(() =>
        {
            if (System.Text.Encoding.UTF8.GetByteCount(editsJson) > GpuParticleEditorService.MaxStateBytes)
                throw new ArgumentException("Plan exceeds byte limit.");
            var edits = JsonSerializer.Deserialize<List<GpuEdit>>(editsJson, GpuParticleEditorService.Json)
                ?? throw new ArgumentException("An edit array is required.");
            if (requireValid) ParticleTopology.RejectUnsupported(activeGraph.Graph.GetNode(Guid.Parse(nodeId)).Parameters);
            var state = GpuParticleEditorService.Apply(activeGraph.Graph, Guid.Parse(nodeId), edits, requireValid);
            var draft = ParticleTopology.Read(activeGraph.Graph.GetNode(Guid.Parse(nodeId)).Parameters);
            return Json(new { nodeId, diagnostics = GpuParticleEditorService.Diagnostics(state),
                warning = draft is null ? null : ParticleTopology.UnsupportedMessage, runtimeExecuted = false });
        });

    [McpServerTool(Name = "gpu_compile"), Description("Validate/compile one GPU Particle for SourceExport only. Returns node-specific errors, hashes and export metadata; source included only if requested. Does not execute GPU or send unknown engine commands.")]
    public static async Task<string> Compile(ActiveGraphProvider activeGraph,
        [Description("GUID of a GPU container node in the active graph.")] string nodeId,
        [Description("Shader format: usf, hlsl, or compute.")] string format = "usf",
        [Description("Include generated shader text in addition to metadata.")] bool includeSource = false) =>
        await OnUi(() =>
        {
            var node = activeGraph.Graph.GetNode(Guid.Parse(nodeId));
            ParticleTopology.RejectUnsupported(node.Parameters);
            var state = GpuParticleEditorService.ReadState(node);
            var errors = GpuParticleEditorService.Diagnostics(state);
            if (errors.Count != 0) return Json(new { nodeId, success = false, diagnostics = errors, runtimeExecuted = false });
            var shaderFormat = format switch
            {
                "usf" => ShaderFormat.Usf, "hlsl" => ShaderFormat.HlslInclude, "compute" => ShaderFormat.UnityCompute,
                _ => throw new ArgumentException("Shader format must be usf, hlsl or compute.")
            };
            if (state.Fluid2D is not null)
            {
                return Json(new
                {
                    nodeId, success = true, kind = "Fluid2D", purpose = "SourceExport", runtimeExecuted = false,
                    metadata = GpuParticleEditorService.ExportMetadata(state, format),
                    source = includeSource ? GpuParticleEditorService.Export(state, format) : null
                });
            }
            var compiled = GpuParticleEditorService.Compile(state);
            return Json(new
            {
                nodeId, success = true, purpose = "SourceExport", runtimeExecuted = false,
                compiled.ContentHash, compiled.Capacity, metadata = compiled.GetExportMetadata(shaderFormat),
                source = includeSource ? GpuParticleEditorService.Export(state, format) : null
            });
        });

    [McpServerTool(Name = "gpu_export_source"), Description("Return explicitly requested IR/shader source and matching metadata for caller-chosen export. Does not write unsolicited files, execute GPU, or publish anything.")]
    public static async Task<string> Export(ActiveGraphProvider activeGraph,
        [Description("GUID of a GPU container node in the active graph.")] string nodeId,
        [Description("Output format: json for IR; usf, hlsl or compute for shader source; resources for the resource-plan source contract.")] string format = "json") =>
        await OnUi(() =>
        {
            var node = activeGraph.Graph.GetNode(Guid.Parse(nodeId));
            ParticleTopology.RejectUnsupported(node.Parameters);
            var state = GpuParticleEditorService.ReadState(node);
            var source = GpuParticleEditorService.Export(state, format);
            return Json(new { nodeId, format, source,
                suggestedFileName = GpuParticleEditorService.SafeFileName(state.Program.Id) + "." + format,
                metadata = format == "json" ? null : GpuParticleEditorService.ExportMetadata(state, format),
                purpose = "SourceExport", runtimeExecuted = false });
        });

    [McpServerTool(Name = "gpu_export_bundle"), Description("Request one particle source-delivery bundle, or a version2 executable fluid scope for a Fluid2D container. Particle mode includes canonical IR/USF/metadata/LGPK; fluid mode includes validated settings and renderer. Does not execute GPU.")]
    public static async Task<string> ExportBundle(ActiveGraphProvider activeGraph,
        [Description("GUID of a GPU container node in the active graph.")] string nodeId,
        [Description("Caller-provided sequence number for delivery metadata.")] long programSequence = 0) =>
        await OnUi(() =>
        {
            var node = activeGraph.Graph.CreateCurrentSnapshot().Nodes.Single(n => n.Id == Guid.Parse(nodeId));
            if (node.KindDomain != "GpuParticle") throw new ArgumentException("Node is not a GPU Particle.");
            if (GpuParticleEditorService.ReadState(node).Fluid2D is not null)
            {
                return System.Text.Encoding.UTF8.GetString(GpuProgramDeliveryService.CreateExecutablePayload(
                    new Models.Graph.GraphSnapshot([node], []), programSequence));
            }
            return Json(GpuProgramDeliveryService.Create(new Models.Graph.GraphSnapshot([node], []), programSequence).Single());
        });

    [McpServerTool(Name = "gpu_open_workspace"), Description("Open the dedicated GPU workspace overlay for one active-graph GPU Particle, preserving CPU document and dock layout. This authoring mode does not execute GPU.")]
    public static async Task<string> Open(ActiveGraphProvider activeGraph,
        [Description("GUID of a GPU container node in the active graph.")] string nodeId) =>
        await OnUi(() =>
        {
            var node = activeGraph.Graph.GetNode(Guid.Parse(nodeId));
            if (!node.IsGpuParticle) throw new ArgumentException("Node is not a GPU Particle.");
            activeGraph.Graph.OpenGpuEditor(node);
            return Json(new { nodeId, requestedMode = "GpuParticleFlow" });
        });
}
