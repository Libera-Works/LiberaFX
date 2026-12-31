using System.ComponentModel;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol.Server;
using ModelContextProtocol;

namespace LiberaFx.Services.Mcp;

[McpServerToolType]
public sealed class GpuParticleMcpTools
{
    // The features of a renderer (Editor/Assets/Engines/EngineFeatures.json) that decide about a GPU Particle.
    private const string PushedByHelp = "parameter pushedBy: the name of a Field that the fluid can see; its Force pushes the fluid at each cell. A wire into the pin pushedBy counts before the name. Several Fields go through a Composite Field.";
    private static readonly string[] GpuFeatures = ["gpuParticles", "gpuSurfaceMaterials", "sceneDepth", "decals", "lights"];
    private static string Json(object value) => JsonSerializer.Serialize(value, GpuParticleEditorService.Json);
    private static async Task<string> OnUi(Func<string> action) =>
        await Dispatcher.UIThread.InvokeAsync(() =>
        {
            try { return action(); }
            catch (GpuValidationException e) { throw new McpException(Json(new { diagnostics = e.Diagnostics })); }
            catch (Exception e) when (e is ArgumentException or FormatException or JsonException or InvalidDataException or KeyNotFoundException or InvalidOperationException)
            { throw new McpException(e.Message); }
        });

    /// <summary>A node as the compiler sees it: a Particle card on the GPU with the kernels that are made of it (#562).</summary>
    private static GraphNodeSnapshot Seen(ActiveGraphProvider active, string nodeId)
    {
        var id = Guid.Parse(nodeId);
        var node = active.Graph.GetNode(id);
        if (!CpuParticleSchema.IsContainer(node.Definition.Kind)) return active.Graph.CreateCurrentSnapshot().Nodes.Single(item => item.Id == id);
        if (!RunsOnSetting.OnGpu(node.Parameters, node.Name)) throw new ArgumentException($"'{node.Name}' runs on the CPU and has no GPU program. Set its parameter {RunsOnSetting.ParameterId} to {RunsOnSetting.Gpu} first.");
        var document = active.Graph.DocumentSnapshot();
        if (LiberaFx.Converter.Cpu.RunsOnLowering.Refused(document).FirstOrDefault(item => item.Card.Id == id).Error is { } error) throw error;
        return Find(LiberaFx.Converter.Cpu.RunsOnLowering.InEditor(document), id) is { } made && GpuParticleEditorService.IsGpu(made.Kind) ? made
            : throw new InvalidDataException($"'{node.Name}' has no GPU program while the effect does not compile; libera_graph_compile says why.");
    }

    private static GraphNodeSnapshot? Find(GraphSnapshot graph, Guid id) =>
        graph.Nodes.FirstOrDefault(node => node.Id == id) ?? graph.Nodes.Select(node => node.ChildGraph is { } child ? Find(child, id) : null).FirstOrDefault(found => found is not null);

    private static void Kernels(GraphNodeViewModel node)
    {
        if (CpuParticleSchema.IsContainer(node.Definition.Kind))
            throw new ArgumentException($"'{node.Name}' is a Particle card: its kernels are made of its Spawn and Update graphs. Open one with libera_graph_enter and edit it with the libera_graph tools; gpu_read_program shows the kernels.");
    }

    [McpServerTool(Name = "gpu_describe"), Description("Discover GPU-only operation arities/type policies, fixed attributes/uniforms, limits, Particle Goal (Spring/Arrive/Arrive Color, Home/Target/SourceColor attributes) Constraints (XPBD ropes/cloth) conventions, Scalability (value per quality tier) and source-export capability. Also the operators of the project's node packs, by full name (studio.nodes.fx/Pulse); the guide page node-packs (libera_docs_read) says how to write one. No CPU Signal/host nodes.")]
    public static string Describe() => Json(new
    {
        domain = "GpuParticle", purpose = "SourceExport", runtimeExecuted = false,
        operations = GpuOperationRegistry.Operations.Values.Where(item => GpuOperationRegistry.HasShaderCode(item.Op)).Concat(ProjectNodePacks.Usable.Select(item => item.Descriptor)),
        attributes = ParticleAbi.Attributes, uniforms = ParticleAbi.Uniforms, limits = new GpuLimits(),
        flowKinds = new[] { "Spawn", "Update", "RenderSprite" },
        trailChain = ParticleAuthoringCapabilities.TrailChain,
        gpuRibbons = "Draw a GPU Particle's particles as a ribbon from a Topology: put its Source name in a Trail, Chain or Radial and draw it with a GPU Ribbon Renderer card (" + LiberaFx.Models.Graph.RibbonRendererSchema.GpuKindName + ") in the GPU Particle. Trail maxLength caps a trail's length; the card's uvMode 4 (Tile (World)) pins the texture to the world. Its Material pin on the GPU Particle ('<renderer>: Material'): nothing draws the built-in white strip (blended as alpha), a Procedural Material puts its texture on the strip and decides the blend (additive for a glow), an Engine Material (exactly one material) draws the strips as a camera-facing surface with that material (in Godot it must include libera_metaball.gdshaderinc, as for a GPU Metaball).",
        futureUnsupported = new[] { "RenderStartTexture", "ComputePass", "Quaternion" },
        multiplyAdd = "mad(a, b, c) -> a * b + c as one instruction, on scalars and vectors. It is never made of a multiply and an add by itself: write it where you mean it.",
        goal = new
        {
            summary = "Particle Goal (#99): per-particle targets with Spring and Arrive. Declare custom attributes with attribute-add: " +
                $"{GpuGoalLowering.TargetAttribute} (Float3) and {GpuGoalLowering.TargetColorAttribute} (Float4) are written by your Spawn kernel from any value; " +
                $"a declared {GpuGoalLowering.HomeAttribute} (Float3) records the Spawn position automatically unless Spawn writes it (Update may move it, e.g. @Home += curlnoise(@Home, 7u, 2i, 0.5) * 0.6 * dt; for a Home that drifts with the flow, #197), and (#102) a declared " +
                $"{GpuGoalLowering.SourceColorAttribute} (Float4) records the colour Spawn leaves (its Color write, else white) unless Spawn writes it.",
            spring = "spring(position, velocity, target, stiffness, dampingRatio) -> Float3 acceleration (implicit damped spring; ratio 1 = critical). " +
                "Add acceleration * deltaTime to Velocity with other forces (World Field, Local Field), then integrate Position.",
            arrive = "arrive(start, target, time, arrivalTime, ease) -> Float3 position reaching target exactly at arrivalTime; writing it to Position overrides forces. " +
                "arriveProgress(time, arrivalTime, ease) -> eased 0..1. ease is an EasingType value (0 Linear .. 30 InOutBounce; 31 Speeds starts and ends at rest here). " +
                "easespeeds(t, startSpeed, endSpeed) -> 0..1 with chosen speeds at both ends, 1 = as fast as a straight line (#448).",
            arriveColor = "#102 arriveColor(startColor, targetColor, time, arrivalTime, ease) -> Float4 lerp(start, target, saturate(eased progress)): the morph colour " +
                "(SourceColor -> TargetColor); progress is clamped so overshooting easings keep colours in range. Morph colours from textures: a Point Texture node " +
                "inside a Point Attributes card writes the texture colour at each point's UV into the set's Color, which pointSetRead(\"Color\", location) reads.",
            unconnectedInputs = "Inputs left unconnected are their inline constants; the editor wires Position, Velocity, Age and Home/Target/SourceColor/TargetColor reads when a node is placed.",
            lowering = "Compile-time: lowered to existing math, so engines run them on the shared interpreter without a new opcode."
        },
        scalability = "#109: the Scalability op (no inputs, value = five numbers Low, Medium, High, Ultra, Cinematic; Float) gives the value for the live quality tier; " +
            "DSL scalability(0.25, 0.5, 1, 1, 1). The qualityTier uniform reads the tier as a Float 0..4 (High when the game provides none). " +
            "Spawn and Update kernels of the program; a GPU renderer's Render Graph takes the Scalability and Quality Tier nodes instead (same live tier, render uniform 22; not Custom Topology rules). Engines pass the tier every frame, so changing quality applies at once without reallocating; capacity stays the authored maximum.",
        ownerDiscontinuity = "#128: Spawn/Update read the GPU Particle's Discontinuity inputs as uniforms discontinuity (Happened 0/1), discontinuityKind, " +
            "discontinuityDistance, discontinuityOffset (Float3) and discontinuityDeltaMatrix (Matrix, identity when unwired); " +
            "unconnected inputs auto-wire to an Owner Discontinuity node when read, connected ones (e.g. a far-jump gate) win. Effect-package playback only. " +
            "Update ages particles before the program, so spare this step's newborns with select(greaterthan(@Age, dt), 1.0, 0.0). " +
            "Kill: @Lifetime = lerp(@Lifetime, 0.0, discontinuity * older); relocate: transformPoint(discontinuityDeltaMatrix, @Position). " +
            "Spawn/Update also read emitterDeltaMatrix (Matrix) and emitterDeltaPosition (Float3): the Emitter Matrix change since the previous step, identity / zero on the first step, as the CPU Emitter Input. " +
            "Matrix values (emitterMatrix, emitterDeltaMatrix, discontinuityDeltaMatrix, matrix(16 numbers row by row)) feed only decompose(\"position|rotation|scale|valid|quaternion\", m), transformPoint(m, p) and transformDirection(m, d). " +
            "The Discontinuity Delta Matrix is what you wire (e.g. Camera Anchor of New x inverse of Camera Anchor of Previous).",
        finishState = "#290: after the game calls Finish (the soft end; an automatic end counts too) Spawn/Update read isFinishing (0/1), timeSinceFinish (effect seconds) and " +
            "finishProgress (0..1 over the game's time, or over the longest lifetime left) as Float uniforms, the same for every particle and equal to the CPU's Finish State node, " +
            "e.g. fade with @Color.a = @Color.a * (1 - finishProgress) or shorten life with @Lifetime = min(@Lifetime, @Age + 0.5) under isFinishing. " +
            "A GPU renderer's Render Graph takes the Finish State node (not Custom Topology rules). " +
            "Finish without a time waits for the longest lifetime the converter finds; libera_graph_compile_spawnable reports rootGpuLifetime and the programs without one.",
        resourceKinds = Enum.GetNames<ResourceKind>(),
        resourcePlanKinds = Enum.GetNames<GpuFlowResourceKind>(),
        resourcePlanActions = "resource-plan uses text: version-1 resource plan JSON; resource-plan-reset restores the built-in plan. Arbitrary plans are source contracts and are rejected for engine playback.",
        // #392: from the engine definitions; every engine runs the same operations and resource kinds.
        engines = "Every engine runs all operations and resource kinds listed here. renderers says what each renderer of an engine does with GPU Particles (yes, limited, no, unknown; leftOut: the rest of the effect plays).",
        renderers = EngineTargets.Definitions.SelectMany(engine => (engine.Renderers ?? []).Select(renderer => (Id: engine.Id + "/" + renderer.Id, renderer)))
            .ToDictionary(item => item.Id, item => GpuFeatures.ToDictionary(id => id, id => item.renderer.Support(id) is var support && support.Then is { } then
                ? $"{support.Is}: {then}" : support.Is)),
        textGrammar = "Restricted original typed DSL: let, @Attribute assignment, param(\"deltaTime\"), float2/3/4 constructors, registered math. Not VEX/HLSL.",
        editActions = new[] { "add", "remove", "update", "move", "connect", "disconnect", "write", "write-remove",
            "text", "draft", "discard-draft", "capacity", "seed", "flow-add", "flow-remove", "flow-move", "flow-update", "resource", "renderer",
            "fluid-settings", "fluid-renderer", "fluid-output",
            "fluid-force-add", "fluid-force-update", "fluid-force-remove", "fluid-consumer-bind", "fluid-consumer-remove",
            "fluid3d-settings", "resource-plan", "resource-plan-reset", "attribute-add", "attribute-rename", "attribute-remove",
            "group-add" },
        billboardMaterials = new[] { "builtin:default-sprite-alpha" },
        builtinTextures = new[] { "builtin:white" },
        editSchema = new
        {
            action = "required string", kernelId = "kernel ID for node/text/write actions",
            node = "{id,op (full name as in operations, e.g. libera.nodes.gpu/Add),type,inputs:string[],value:number[],attribute?,uniform?,componentIndex?}",
            groupAsset = "group-add (#360): the id of a group of the library that can be used in gpuSpawn or gpuUpdate (libera_graph_list_modules); without it the group is empty. nodeId = the id of the new card. " +
                "The group is a Graph Group node in the GPU Particle's graph (the card's attribute): open it there to edit it. Its output pins are the kernel nodes '<card>.<pin>' (op GroupOutput); wire from those, and into the card by input index (groupPins). remove takes the card and its group away.",
            nodeId = "node / write / flow ID", sourceId = "connection source node ID", input = "zero-based input / flow index",
            position = "{x,y}", write = "{id,attribute,value}", text = "DSL, or version-1 resource plan JSON for resource-plan",
            flow = "{id,kind,kernel?,resource?}", capacity = "uint", seed = "uint below 2^24: the system Seed (#213; particle Seeds and random values match a CPU Particle of the same Seed and seedFrom, a parameter of the node: see libera_seed; its parameter spreadBirths, default true, spreads the births of an Emitter Rate along the way of a moving Emitter Matrix)",
            attribute = "{id,type} for attribute-add (custom per-particle attribute, e.g. Home Float3); attribute-rename: nodeId = old id, text = new id; attribute-remove: nodeId",
            resource = "{id,kind,width,height}", assetPath = "Engine asset reference or builtin:white for billboards.",
            material = "builtin:default-sprite-alpha for renderer (a plain square, blended as alpha; for a glow wire a Procedural Material with blend additive to the GPU Particle), or builtin:fluid-alpha for fluid-renderer", sizeScale = "Finite draw-size multiplier in (0,10000]",
            spriteRenderer = "Sprite or Model, for flow-add of a RenderSprite step or renderer. A Sprite draws a quad with the material on its renderer's own Material pin on the GPU Particle (named '<renderer>: Material'; an Engine or Procedural Material; its Sprite editor animation plays in the material); a Model renderer also has a '<renderer>: Model' pin for an Engine Model (own materials, or an Engine Material replaces them) or a Procedural Model (with a Procedural Material or none; mismatched pairs fail the build); a Metaball renderer's Material pin takes either kind too; render steps take no texture resource and renderers no texture settings (textures go into the material). A renderer's Target (Framebuffer or a Render Texture slot) is its node's hidden 'renderTarget' parameter in the GPU Particle's child graph, set with libera_graph_set_parameter",
            fluid2D = "Replacement Fluid2DSettings for fluid-settings on a Fluid2D node.",
            fluid3D = "Replacement Fluid3DSettings (forces included) for fluid3d-settings on a Fluid3D node.",
            generatedResource = "{producerNodeId,outputId}; replaces assetPath for a same-scope generated source",
            automaticPlane = "null=automatic, true=on, false=off",
            generatedConsumer = "{targetNodeId,parameterId,outputId} for fluid-consumer-bind/remove. The target is a draw, or a Procedural Material with parameterId texture0 to texture3: a Displace step there with readMapAs velocity bends its picture with FieldOutput (m/s, red to the right, green up)",
            fluidForce = "{id,kind,x,y,strength,frequency,seed,octaves,roughness,animationSpeed,inputA?,inputB?}; inputs refer to earlier node IDs"
        },
        constraints = new
        {
            summary = "Ropes and cloth (#108, #469): a Constraint card in the particle's stage Connect (libera_graph_particle_connect add kind constraint, then libera_graph_enter with the cardId), " +
                "the same card, nodes and rules as on a CPU Particle: Constraint Shapes above one Constraint Solver, which links with a ◆ of a Topology card above it. gpu_edit has no action for it.",
            pins = $"The first Constraint declares {GpuConstraints.InvMassAttribute} (Float). Write it in Spawn: 0 (or negative / non-finite) = pinned, 1 = free (default). Scale forces by it to keep pins still.",
            attributes = $"Optional Float attributes, one each a particle: {GpuConstraints.RestScaleAttribute} (read; a link's rest length × the mean of its ends' RestScale) and " +
                $"{GpuConstraints.TensionAttribute} (written after each step: the largest |length / rest - 1| over the live links of all Constraints, 0 without one). Attributes starting with {GpuConstraints.ReservedPrefix} are reserved.",
            limits = $"At most 8 links a particle and Constraint (more are dropped, the lowest partner ids kept), and at most 8 topologies a system: Ribbon renderers, Topology Points and the link topologies of its Constraints (one a merged branch). Not together with GPU Event Spawn.",
            cost = "For each Constraint particles × 8 links × iterations × substeps a step, plus the builds of its link topologies; gpu_compile metadata.constraints lists them with the lowered offsets."
        },
        fields = new
        {
            summary = "A kernel reads every Field of the effect, a fluid and a Flow Map included, by its name: worldField(\"Smoke:velocity\", position). There is nothing to declare. Outside a fluid or a Flow Map velocity, density and temperature are 0; the output inside tells the two apart.",
            outputs = GpuWorldFields.Outputs.Keys, fluidOutputs = GpuWorldFields.Fluid,
            engines = "Unreal, Unity and Godot."
        },
        fluid2D = new
        {
            kind = "Fluid2D", node = "Create a Fluid2D node in the scope's Local Field graph (libera_graph_enter nodeId \"localField\" first; fluids are not usable in the Effect Graph); it always simulates a fluid and provides fields to GPU Particles of that scope and the scopes below.", settings = new Fluid2DSettings(),
            models = Fluid2DPresets.Models, forceKinds = Enum.GetNames<Fluid2DForceKind>(),
            pushedBy = PushedByHelp,
            presets = Fluid2DPresets.Models.Select(model => new
            {
                model, settings = Fluid2DPresets.Create(model), material = Fluid2DPresets.RendererMaterial(model)
            }),
            resources = Fluid2DCompiler.Resources(new()), passes = Fluid2DCompiler.Step(new()),
            packageVersion = LiberaFx.Models.FormatVersions.GpuExecutablePayload, material = "builtin:fluid-alpha",
            limits = "Grid8-1024, pressure1-128, substeps1-64, force nodes0-8. Smoke, side-view free surface, flat-bed shallow water and fuel/temperature combustion. 3D fluids are the Fluid3D node; no arbitrary runtime passes or writable main-framebuffer binding."
        },
        fluid3D = new
        {
            kind = "Fluid3D",
            node = "Create a Fluid3D node in the scope's Local Field graph (libera_graph_enter nodeId \"localField\" first); wire Owner Matrix or Transform there into its Draw Matrix, which places the box [0, domain] in metres, Y up. It simulates smoke, fire or grid water, draws its own ray-marched volume and provides volume fields.",
            pushedBy = PushedByHelp, settings = new Fluid3DSettings(), models = Enum.GetNames<Fluid3DModel>(), forceKinds = Enum.GetNames<Fluid2DForceKind>(),
            presets = Enum.GetValues<Fluid3DModel>().Select(model => new { model, settings = Fluid3DPresets.Create(model) }),
            resources = Fluid3DCompiler.Resources(new()), passes = Fluid3DCompiler.Step(new()).Select(pass => pass.Kernel).Distinct(),
            shaderModules = new[] { "fluid-3d", "fluid-3d-volume" },
            worldFields = "Tags on the node publish dense cells to World Fields through GPU readback (fieldCell parameter, publishThreshold setting).",
            engines = "Unreal, Unity and Godot.",
            limits = "Cells per axis 8-256, at most 1864135 cells (144 bytes each, the 256 MiB budget; e.g. 128x128x112), pressure 1-128 (water rounds up to even), substeps 1-64, force nodes 0-8, march steps 8-512."
        }
    });

    [McpServerTool(Name = "gpu_create_particle"), Description("Create a Particle card that runs on the GPU (runsOn = 1). Its Spawn and Update are ordinary graphs: libera_graph_enter opens them and every libera_graph tool edits them. Set runsOn with libera_graph_set_parameter to move it to the CPU and back. No GPU execution.")]
    public static async Task<string> Create(ActiveGraphProvider activeGraph,
        [Description("Horizontal graph coordinate.")] double x = 80,
        [Description("Vertical graph coordinate.")] double y = 80) =>
        await OnUi(() =>
        {
            var node = activeGraph.Graph.CreateParticle(onGpu: true, x, y);
            return Json(new { nodeId = node.Id, stages = (node.ChildGraph?.Nodes ?? []).Where(item => CpuParticleSchema.IsStage(item.Kind)).Select(item => new { nodeId = item.Id, name = item.Name }), runtimeExecuted = false });
        });

    [McpServerTool(Name = "gpu_read_program"), Description("Read the kernels that the compiler makes of a Particle card on the GPU, or the program of a Fluid2D / Fluid3D node, with diagnostics. The kernels of a card are only to read: edit its Spawn and Update graphs.")]
    public static async Task<string> Read(ActiveGraphProvider activeGraph,
        [Description("GUID of a GPU container node in the active graph.")] string nodeId) =>
        await OnUi(() =>
        {
            var node = Seen(activeGraph, nodeId);
            var state = GpuKernelGroups.WithPins(GpuParticleEditorService.ReadState(node), node.ChildGraph);
            var draft = ParticleTopology.Read(node.Parameters);
            return Json(new { nodeId, state, diagnostics = GpuParticleEditorService.Diagnostics(state, node.ChildGraph),
                trailChainDraft = draft, warning = draft is null ? null : ParticleTopology.UnsupportedMessage });
        });

    [McpServerTool(Name = "gpu_apply_plan"), Description("Apply a bounded JSON array of GPU edits to a Fluid2D / Fluid3D node as one undo operation (a Particle card is edited with the libera_graph tools). Read editSchema from gpu_describe before constructing the plan. Invalid typed visual graphs may be retained; requireValid rejects the entire plan. Failed text replacement preserves original IR plus draft diagnostics.")]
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
            Kernels(activeGraph.Graph.GetNode(Guid.Parse(nodeId)));
            if (requireValid) ParticleTopology.RejectUnsupported(activeGraph.Graph.GetNode(Guid.Parse(nodeId)).Parameters);
            var state = GpuParticleEditorService.Apply(activeGraph.Graph, Guid.Parse(nodeId), edits, requireValid);
            var draft = ParticleTopology.Read(activeGraph.Graph.GetNode(Guid.Parse(nodeId)).Parameters);
            return Json(new { nodeId, diagnostics = GpuParticleEditorService.Diagnostics(state, activeGraph.Graph.GetNode(Guid.Parse(nodeId)).ChildGraph),
                warning = draft is null ? null : ParticleTopology.UnsupportedMessage, runtimeExecuted = false });
        });

    [McpServerTool(Name = "gpu_compile"), Description("Validate/compile one GPU Particle for SourceExport only. Returns node-specific errors, hashes and export metadata; source included only if requested. Does not execute GPU or send unknown engine commands.")]
    public static async Task<string> Compile(ActiveGraphProvider activeGraph,
        [Description("GUID of a GPU container node in the active graph.")] string nodeId,
        [Description("Export format: json (IR) or packets (register packets for the shared interpreter).")] string format = "packets",
        [Description("Include the exported source in addition to metadata.")] bool includeSource = false) =>
        await OnUi(() =>
        {
            var node = Seen(activeGraph, nodeId);
            ParticleTopology.RejectUnsupported(node.Parameters);
            var state = GpuParticleEditorService.ReadState(node);
            var errors = GpuParticleEditorService.Diagnostics(state, node.ChildGraph);
            if (errors.Count != 0) return Json(new { nodeId, success = false, diagnostics = errors, runtimeExecuted = false });
            state = GpuKernelGroups.Expand(state, node.ChildGraph);
            if (format is not ("json" or "packets")) throw new ArgumentException("Format must be json or packets.");
            if (state.Fluid3D is not null)
            {
                // The kernels are the fixed shader SDK modules fluid-3d / fluid-3d-volume; the settings drive them.
                return Json(new
                {
                    nodeId, success = true, kind = "Fluid3D", purpose = "SourceExport", runtimeExecuted = false,
                    metadata = GpuParticleEditorService.ExportMetadata(state, format),
                    source = includeSource ? GpuParticleEditorService.Export(state, "json") : null
                });
            }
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
                compiled.ContentHash, compiled.Capacity, metadata = compiled.GetExportMetadata(),
                source = includeSource ? GpuParticleEditorService.Export(state, format) : null
            });
        });

    [McpServerTool(Name = "gpu_export_source"), Description("Return explicitly requested IR/shader source and matching metadata for caller-chosen export. Does not write unsolicited files, execute GPU, or publish anything.")]
    public static async Task<string> Export(ActiveGraphProvider activeGraph,
        [Description("GUID of a GPU container node in the active graph.")] string nodeId,
        [Description("Output format: json for IR; packets for the register packets the shared interpreter runs; resources for the resource-plan source contract.")] string format = "json") =>
        await OnUi(() =>
        {
            var node = Seen(activeGraph, nodeId);
            ParticleTopology.RejectUnsupported(node.Parameters);
            var state = GpuParticleEditorService.ReadState(node);
            var source = GpuParticleEditorService.Export(state, format);
            return Json(new { nodeId, format, source,
                suggestedFileName = GpuParticleEditorService.SafeFileName(state.Program.Id) + "." + (format == "packets" ? "packets.json" : format),
                metadata = format == "json" ? null : GpuParticleEditorService.ExportMetadata(state, format),
                purpose = "SourceExport", runtimeExecuted = false });
        });

    [McpServerTool(Name = "gpu_export_bundle"), Description("Request one particle program delivery, or an executable fluid scope for a Fluid2D container. Particle mode returns metadata/LGPK/resource paths/renderer bindings; lfxgpuPath also writes the .lfxgpu file that the Unreal GPU effect asset imports. Fluid mode includes validated settings and renderer. Does not execute GPU.")]
    public static async Task<string> ExportBundle(ActiveGraphProvider activeGraph,
        [Description("GUID of a GPU container node in the active graph.")] string nodeId,
        [Description("Caller-provided sequence number for delivery metadata.")] long programSequence = 0,
        [Description("Absolute local .lfxgpu file to write (replaced if there), for a particle. Empty: none.")] string lfxgpuPath = "") =>
        await OnUi(() =>
        {
            if (lfxgpuPath.Length != 0 && (!Path.IsPathFullyQualified(lfxgpuPath) || new Uri(Path.GetFullPath(lfxgpuPath)).IsUnc ||
                !lfxgpuPath.EndsWith(".lfxgpu", StringComparison.OrdinalIgnoreCase)))
                throw new ArgumentException("lfxgpuPath must be an absolute local path that ends in .lfxgpu.");
            var node = Seen(activeGraph, nodeId);
            if (node.KindDomain != "GpuParticle") throw new ArgumentException("Node is not a GPU Particle.");
            if (GpuParticleEditorService.ReadState(node).IsFluid)
            {
                if (lfxgpuPath.Length != 0) throw new ArgumentException("A .lfxgpu file holds a GPU Particle, not a fluid.");
                return System.Text.Encoding.UTF8.GetString(GpuProgramDeliveryService.CreateExecutablePayload(
                    new Models.Graph.GraphSnapshot([node], []), programSequence));
            }
            var delivery = Json(GpuProgramDeliveryService.Create(new Models.Graph.GraphSnapshot([node], []), programSequence).Single());
            if (lfxgpuPath.Length != 0) File.WriteAllBytes(lfxgpuPath, PackageBlock.WriteProgram(System.Text.Encoding.UTF8.GetBytes(delivery)));
            return delivery;
        });

    [McpServerTool(Name = "gpu_open_workspace"), Description("Open the dedicated GPU workspace overlay for one active-graph GPU Particle, preserving CPU document and dock layout. This authoring mode does not execute GPU.")]
    public static async Task<string> Open(ActiveGraphProvider activeGraph,
        [Description("GUID of a GPU container node in the active graph.")] string nodeId) =>
        await OnUi(() =>
        {
            var node = activeGraph.Graph.GetNode(Guid.Parse(nodeId));
            Kernels(node);
            if (!node.IsGpuParticle) throw new ArgumentException("Node is not a GPU Particle.");
            activeGraph.Graph.OpenGpuEditor(node);
            return Json(new { nodeId, requestedMode = "GpuParticleFlow" });
        });
}
