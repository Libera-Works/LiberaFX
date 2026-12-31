using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Converter.Cpu;

// CPU particle draws: render configuration descriptors and scene draws.
public static partial class CpuParticleCompilation
{
    public static object[] Draws(GraphSnapshot graph, IRenderResourceBindingContext? resources, VfxCompileOptions? options = null)
    {
        ParticleTopology.RejectUnsupported(graph);
        return CollectDraws(graph, resources, options);
    }

    private static object[] CollectDraws(GraphSnapshot graph, IRenderResourceBindingContext? resources, VfxCompileOptions? options)
    {
        var flat = GroupBoundaryLowering.Lower(ProceduralLowering.Lower(graph));
        var systems = new List<(GraphNodeSnapshot Node, IReadOnlyList<Guid> Scope)>();
        void Visit(GraphSnapshot current, IReadOnlyList<Guid> scope)
        {
            foreach (var node in current.Nodes)
            {
                if (node.Kind == GraphNodeKind.SpawnableGroup)
                {
                    continue;
                }
                if (CpuParticleSchema.IsContainer(node.Kind))
                {
                    systems.Add((node, ResourceIdentityScope.Child(scope, node.Id)));
                }
                else if (node.ChildGraph is { } child && !GpuParticleEditorService.IsGpu(node.Kind))
                {
                    Visit(child, ResourceIdentityScope.Child(scope, node.Id));
                }
            }
        }
        Visit(graph, []);
        foreach (var item in systems)
        {
            foreach (var draw in item.Node.ChildGraph!.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)))
            {
                var renderer = GraphNodeDefinition.Find(draw.Kind);
                if (renderer is not null && ProjectRenderers.Is(renderer))
                {
                    if (ProjectRenderers.Problem(renderer, Gpu.ProjectNodePacks.Owner) is { } problem) throw ProjectError(draw, renderer, problem);
                    continue;
                }
                if (renderer is null || (renderer.TypeId != SpriteDrawTypeId && renderer.TypeId != ModelDrawTypeId && renderer.TypeId != MetaballDrawTypeId &&
                                         renderer.TypeId != DecalDrawTypeId && renderer.TypeId != LightDrawTypeId && renderer.TypeId != RadialBlurDrawTypeId))
                {
                    var type = renderer?.QualifiedName ?? draw.Kind.Value;
                    throw new InvalidDataException(
                        $"CPU renderer '{type}' (node {draw.Id:D}) is not supported by this compiler. " +
                        "Replace it with a CPU Sprite Renderer, CPU Model Renderer, CPU Metaball Renderer, CPU Decal Renderer, CPU Light Renderer or CPU Radial Blur Renderer.");
                }
            }
        }
        // #420: a draw goes by its renderer's card (nodeId), so one card cannot be in two systems. The editor gives every copy new ids.
        var owners = new Dictionary<Guid, GraphNodeSnapshot>();
        foreach (var system in systems.Select(item => item.Node))
            foreach (var draw in system.ChildGraph!.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)))
                if (!owners.TryAdd(draw.Id, system))
                    throw new InvalidDataException($"'{owners[draw.Id].Name}' and '{system.Name}' have the same renderer '{draw.Name}' ({draw.Id:D}). " +
                        "Every renderer needs an id of its own: delete one of the two systems, copy the other one in the editor and paste it.");
        var flatNodes = flat.Nodes.ToDictionary(n => n.Id);
        var flatIncoming = flat.Connections.ToLookup(e => e.TargetNodeId);
        var emptyScopes = new Dictionary<Guid, IReadOnlyList<Guid>>();
        var hidden = options?.HiddenPreviewNodeIds;
        return systems
            .Where(item => hidden is not { Count: > 0 } || !hidden.Contains(item.Node.Id))
            .SelectMany(item => item.Node.ChildGraph!.Nodes
                .Where(node => CpuParticleSchema.IsRenderer(node.Kind) &&
                               (hidden is not { Count: > 0 } || !hidden.Contains(node.Id)))
                .Select(draw =>
        {
            var system = item.Node;
            if (GraphNodeDefinition.Find(draw.Kind)!.TypeId == MetaballDrawTypeId)
            {
                JsonElement? MetaballParam(string id) => draw.Parameters?.FirstOrDefault(p => p.Id == id)?.Value;
                var isoLevel = MetaballParam("isoLevel") is { ValueKind: JsonValueKind.Number } iso ? iso.GetDouble() : 0.5;
                var voxelSize = MetaballParam("voxelSize") is { ValueKind: JsonValueKind.Number } vs ? vs.GetDouble() : 0.1;
                var maxGridResolution = MetaballParam("maxGridResolution") is { ValueKind: JsonValueKind.Number } mgr ? mgr.GetInt32() : 48;
                if (!double.IsFinite(isoLevel) || isoLevel <= 0 || isoLevel > 100 ||
                    !double.IsFinite(voxelSize) || voxelSize <= 0 || voxelSize > 100 ||
                    maxGridResolution < 8 || maxGridResolution > 96)
                {
                    throw new InvalidDataException("CPU Metaball Renderer requires positive isoLevel/voxelSize and maxGridResolution in 8..96.");
                }
                var metaballRows = flat.Connections.Any(e => e.TargetNodeId == system.Id && e.TargetPortId == "drawMatrix")
                    ? CpuEmitterMatrixLowering.RowIds(system.Id, "draw") : null;
                var metaballMaterial = RendererMaterial(system, draw, flatNodes, flatIncoming, resources, item.Scope);
                var metaballGraph = RenderGraphCompilation.Compile(draw, resources, options);
                return (object)new CpuParticleMetaballDescriptor(draw.Id, system.Id, "metaball",
                    Convert.ToBase64String(metaballGraph.Binary), metaballRows,
                    isoLevel, voxelSize, maxGridResolution)
                {
                    ViewDependent = (uint)ViewDependenceRules.Of(metaballGraph.Results),
                    RendererId = draw.Id,
                    Target = RenderTargets.Resolve(draw),
                    Bounds = RendererBounds.Resolve(draw, gpu: false),
                    MaterialNodeId = metaballMaterial.Engine?.Id,
                    ProceduralMaterial = metaballMaterial.Procedural,
                    Materials = metaballMaterial.Materials.Length > 0 ? metaballMaterial.Materials : null,
                    Textures = metaballMaterial.Textures.Length > 0 ? metaballMaterial.Textures : null,
                    Inputs = metaballMaterial.Inputs.Length > 0 ? metaballMaterial.Inputs : null,
                    AttributeBindings = ParticleMaterialBindings.Read(draw.Parameters)
                };
            }
            if (GraphNodeDefinition.Find(draw.Kind)!.TypeId == DecalDrawTypeId)
            {
                // #171 a decal box at each particle, placed by the Render Graph and drawn by the engine's decals.
                var maxAngle = draw.Parameters?.FirstOrDefault(p => p.Id == "maxAngle")?.Value is { ValueKind: JsonValueKind.Number } angle
                    ? angle.GetDouble() : DecalRenderer.DefaultMaxAngle;
                if (!double.IsFinite(maxAngle) || maxAngle <= 0 || maxAngle > 180)
                    throw new InvalidDataException($"Decal renderer '{draw.Name}' needs a Max angle in (0, 180] degrees.");
                var decalRows = flat.Connections.Any(e => e.TargetNodeId == system.Id && e.TargetPortId == "drawMatrix")
                    ? CpuEmitterMatrixLowering.RowIds(system.Id, "draw") : null;
                var decalMaterial = RendererMaterial(system, draw, flatNodes, flatIncoming, resources, item.Scope);
                if (decalMaterial.Procedural is not null)
                    throw new InvalidDataException(DecalRenderer.ProceduralMaterialUnsupported(draw.Name));
                if (ParticleMaterialBindings.Read(draw.Parameters).Count > 0)
                    throw new InvalidDataException(DecalRenderer.MaterialLinksUnsupported);
                var decalGraph = RenderGraphCompilation.Compile(draw, resources, options);
                return (object)new CpuParticleDecalDescriptor(draw.Id, system.Id, "decal",
                    Convert.ToBase64String(decalGraph.Binary), decalRows, maxAngle)
                {
                    ViewDependent = (uint)ViewDependenceRules.Of(decalGraph.Results),
                    RendererId = draw.Id,
                    Target = RenderTargets.Resolve(draw),
                    Bounds = RendererBounds.Resolve(draw, gpu: false),
                    MaterialNodeId = decalMaterial.Engine?.Id,
                    Materials = decalMaterial.Materials.Length > 0 ? decalMaterial.Materials : null,
                    Textures = decalMaterial.Textures.Length > 0 ? decalMaterial.Textures : null,
                    Inputs = decalMaterial.Inputs.Length > 0 ? decalMaterial.Inputs : null
                };
            }
            if (GraphNodeDefinition.Find(draw.Kind) is { } own && ProjectRenderers.Is(own))
                return ProjectDraw(system, draw, own, flat.Connections.Any(e => e.TargetNodeId == system.Id && e.TargetPortId == "drawMatrix"),
                    RendererMaterial(system, draw, flatNodes, flatIncoming, resources, item.Scope), resources, options);
            if (GraphNodeDefinition.Find(draw.Kind)!.TypeId == LightDrawTypeId)
            {
                // #150 a light at each particle; which of them are lights is Core's choice (LbLights.h).
                var (lightType, maxLights) = LightRenderer.Read(draw);
                var lightRows = flat.Connections.Any(e => e.TargetNodeId == system.Id && e.TargetPortId == "drawMatrix")
                    ? CpuEmitterMatrixLowering.RowIds(system.Id, "draw") : null;
                var lightGraph = RenderGraphCompilation.Compile(draw, resources, options);
                return (object)new CpuParticleLightDescriptor(draw.Id, system.Id, "light",
                    Convert.ToBase64String(lightGraph.Binary), lightRows, lightType, maxLights)
                {
                    ViewDependent = (uint)ViewDependenceRules.Of(lightGraph.Results),
                    Target = RenderTargets.Resolve(draw),
                    Bounds = RendererBounds.Resolve(draw, gpu: false)
                };
            }
            if (GraphNodeDefinition.Find(draw.Kind)!.TypeId == RadialBlurDrawTypeId)
            {
                // #556 a place of the radial blur at each particle; Core works them out for each camera (LbRadialBlurCards.h).
                var blurRows = flat.Connections.Any(e => e.TargetNodeId == system.Id && e.TargetPortId == "drawMatrix")
                    ? CpuEmitterMatrixLowering.RowIds(system.Id, "draw") : null;
                var blurGraph = RenderGraphCompilation.Compile(draw, resources, options);
                return (object)new CpuParticleRadialBlurDescriptor(draw.Id, system.Id, "radialBlur",
                    Convert.ToBase64String(blurGraph.Binary), blurRows, RadialBlurRenderer.DepthTest(draw))
                {
                    ViewDependent = (uint)ViewDependenceRules.Of(blurGraph.Inputs),
                    Target = RenderTargets.Resolve(draw),
                    Bounds = RendererBounds.Resolve(draw, gpu: false)
                };
            }
            if (GraphNodeDefinition.Find(draw.Kind)!.TypeId == ModelDrawTypeId)
            {
                // A model at each particle: the model description of a model draw, placed by the Render Graph.
                var modelScope = resources?.GetInstancePath(draw.Id, item.Scope) ?? item.Scope;
                var modelRows = flat.Connections.Any(e => e.TargetNodeId == system.Id && e.TargetPortId == "drawMatrix")
                    ? CpuEmitterMatrixLowering.RowIds(system.Id, "draw") : null;
                // Its Material pin (an Engine Material or a Procedural Material) replaces the model's own slots;
                // its Procedural Model pin replaces the model asset.
                var material = RendererMaterial(system, draw, flatNodes, flatIncoming, resources, item.Scope);
                var modelPort = InputPort(system, draw.Id, "model");
                var modelEdge = modelPort is null ? null : flatIncoming[system.Id].FirstOrDefault(e => e.TargetPortId == modelPort);
                var modelSource = modelEdge is not null && flatNodes.TryGetValue(modelEdge.SourceNodeId, out var source) ? source : null;
                var proceduralModel = modelPort is null ? null : ProceduralProgramBindings.Source(system, modelPort,
                    "ProceduralModel", flatNodes, flatIncoming, emptyScopes);
                // #380: an Engine Material on a Procedural Model draws it; the generated mesh has one slot.
                var moving = proceduralModel is { } movingId && VertexAnimationPins.Is(flatNodes[movingId].Kind) ? flatNodes[movingId] : null; // #351
                if (moving is not null && material.Engine is not null)
                    throw new InvalidDataException($"Model renderer '{draw.Name}': an Engine Material cannot move a Vertex Animation yet. Connect a Procedural Material, or none.");
                if (proceduralModel is not null && material.Engine is { } engine && ParticleModelPayload.NamesOtherSlots(engine))
                    throw new InvalidDataException($"Model renderer '{draw.Name}': a Procedural Model has one material slot (0), and its Engine Material names another one.");
                object payload = proceduralModel is not null ? ParticleModelPayload.Procedural(draw.Id)
                    : modelSource is not null && GraphNodeDefinition.Find(modelSource.Kind)?.TypeName == "EngineModel"
                        ? ParticleModelPayload.Create(modelSource, resources,
                            // The Engine Model sits beside the particle node, in its parent graph's scope.
                            resources?.GetInstancePath(modelSource.Id, item.Scope.Take(item.Scope.Count - 1).ToArray())
                                ?? item.Scope.Take(item.Scope.Count - 1).ToArray(), draw.Id, flatIncoming,
                            ownMaterials: material.Procedural is null) // #380: a Procedural Material is on every slot
                        : throw new InvalidDataException($"Model renderer '{draw.Name}' needs an Engine Model or a Procedural Model on its Model pin.");
                // #337: the particle values its Procedural Material reads, as material parameters of each instance.
                var links = ParticleMaterialBindings.Read(draw.Parameters);
                var passed = material.Procedural is { } pixels && flatNodes.TryGetValue(pixels, out var recipe)
                    ? ModelParticleValues.Prepare(draw, ProceduralResourceSchema.ReadEffective(recipe), links)
                    : new ModelParticleValues.Passed(draw, []);
                draw = VertexAnimationPins.Prepare(passed.Renderer, moving);
                var modelGraph = RenderGraphCompilation.Compile(draw, resources, options);
                var (modelGpuGraph, modelGpuFallback) = moving is null ? CpuRendererGpuPayload(draw) : (null, "a Vertex Animation is placed on the CPU");
                ViewDependenceRules.RequireGpu("Model Renderer", draw.Name, ViewDependenceRules.Of(modelGraph.Results, ParticleSort.Resolve(draw)),
                    proceduralModel is not null ? "Unity and Godot place a Procedural Model on the CPU"
                        : modelGpuGraph is null ? modelGpuFallback ?? NoGpuForm : null);
                return (object)new CpuParticleModelDescriptor(draw.Id, system.Id, "model",
                    Convert.ToBase64String(modelGraph.Binary), modelRows, payload)
                {
                    ViewDependent = (uint)ViewDependenceRules.Of(modelGraph.Results, ParticleSort.Resolve(draw)),
                    RendererId = draw.Id,
                    Target = RenderTargets.Resolve(draw),
                    Bounds = RendererBounds.Resolve(draw, gpu: false),
                    SortMode = ParticleSort.Resolve(draw),
                    SortMethod = ParticleSort.Method(draw),
                    SortResolution = ParticleSort.Resolution(draw),
                    MaterialNodeId = material.Engine?.Id,
                    ProceduralModel = proceduralModel,
                    ProceduralMaterial = material.Procedural,
                    AttributeBindings = links,
                    CustomSlots = passed.Slots,
                    Materials = material.Materials.Length > 0 ? material.Materials : null,
                    Textures = material.Textures.Length > 0 ? material.Textures : null,
                    Inputs = material.Inputs.Length > 0 ? material.Inputs : null,
                    MaterialParameters = MaterialParameterPins.Payload(draw, modelGraph.Outputs.Select(output => (output.Id, output.Offset)),
                        engineMaterial: material.Procedural is null && (proceduralModel is null || material.Engine is not null)),
                    AnimationOffset = moving is null ? null : modelGraph.Outputs.Single(output => output.Id == VertexAnimationPins.PinId).Offset,
                    GpuRenderGraph = modelGpuGraph,
                    GpuRenderFallback = modelGpuFallback
                };
            }
            JsonElement? OptionalParam(string id) => draw.Parameters?.FirstOrDefault(p => p.Id == id)?.Value;
            var scope = resources?.GetInstancePath(draw.Id, item.Scope) ?? item.Scope;

            var (engineMaterialNode, proceduralMaterial, materials, textures, inputs) =
                RendererMaterial(system, draw, flatNodes, flatIncoming, resources, item.Scope);
            Guid? proceduralTexture = null;

            var scale = OptionalParam("drawScale") is { ValueKind: JsonValueKind.Number } ds ? ds.GetDouble() : 1.0;
            if (scale <= 0)
            {
                throw new InvalidDataException("CPU Sprite Renderer needs a positive draw scale.");
            }
            // The quad's look is its material only (sprite-materials.md): a Procedural Material, an Engine
            // Material, or the built-in plain square, blended as alpha. The flipbook plays in the material.
            var path = SpriteMaterial.Resolve(proceduralMaterial is not null, engineMaterialNode is not null);
            var spriteAnimation = ParticleSpriteAnimation.Compile(
                SpriteAnimationData.Deserialize(OptionalParam("spriteData") ?? default),
                SpriteCompositionData.Deserialize(OptionalParam("compositionData") ?? default));
            var frameBlend = OptionalParam("frameBlend") is { ValueKind: JsonValueKind.True };
            var rows = flat.Connections.Any(e => e.TargetNodeId == system.Id && e.TargetPortId == "drawMatrix")
                ? CpuEmitterMatrixLowering.RowIds(system.Id, "draw") : null;
            var renderGraph = RenderGraphCompilation.Compile(draw, resources, options);
            var (gpuRenderGraph, gpuRenderFallback) = CpuRendererGpuPayload(draw);
            ViewDependenceRules.RequireGpu("Sprite Renderer", draw.Name, ViewDependenceRules.Of(renderGraph.Results, ParticleSort.Resolve(draw)),
                gpuRenderGraph is null ? gpuRenderFallback ?? NoGpuForm : null);
            return (object)new CpuParticleDrawDescriptor(
                draw.Id, system.Id, path, scale, Convert.ToBase64String(renderGraph.Binary), rows,
                spriteAnimation,
                proceduralTexture,
                proceduralMaterial,
                materials.Length > 0 ? materials : null,
                textures.Length > 0 ? textures : null,
                inputs.Length > 0 ? inputs : null)
            {
                FrameBlend = frameBlend,
                ViewDependent = (uint)ViewDependenceRules.Of(renderGraph.Results, ParticleSort.Resolve(draw)),
                SoftParticles = SpriteSoftParticles.Resolve(draw.Parameters, path, draw.Name),
                RendererId = draw.Id,
                Target = RenderTargets.Resolve(draw),
                Bounds = RendererBounds.Resolve(draw, gpu: false),
                SortMode = ParticleSort.Resolve(draw),
                SortMethod = ParticleSort.Method(draw),
                SortResolution = ParticleSort.Resolution(draw),
                AttributeBindings = ParticleMaterialBindings.Read(draw.Parameters),
                MaterialParameters = MaterialParameterPins.Payload(draw, renderGraph.Outputs.Select(output => (output.Id, output.Offset)), engineMaterialNode is not null),
                GpuRenderGraph = gpuRenderGraph,
                GpuRenderFallback = gpuRenderFallback
            };
        })).ToArray();
    }

    private sealed record CpuParticleModelDescriptor(
        [property: JsonPropertyName("nodeId")] Guid NodeId,
        [property: JsonPropertyName("systemNodeId")] Guid SystemNodeId,
        [property: JsonPropertyName("kind")] string Kind,
        [property: JsonPropertyName("renderGraph")] string RenderGraph,
        [property: JsonPropertyName("drawMatrixRowNodeIds")] Guid[]? DrawMatrixRowNodeIds,
        [property: JsonPropertyName("model")] object Model)
    {
        [JsonIgnore] public IReadOnlyList<ParticleMaterialBinding> AttributeBindings { get; init; } = [];
        /// <summary>#337 the custom slot in each lane the material reads (ModelParticleValues).</summary>
        [JsonIgnore] public IReadOnlyList<int> CustomSlots { get; init; } = [];
        /// <summary>The Target this renderer sits under (post-process.md §2.1): framebuffer, or a render target slot.</summary>
        [JsonPropertyName("target")] public RenderTargetPayload Target { get; init; } = RenderTargets.Payload(null);
        /// <summary>Bounds (bounds.md §4): Auto + padding, or a Fixed box in the scope owner's space.</summary>
        [JsonPropertyName("bounds")] public RendererBoundsPayload Bounds { get; init; } = RendererBoundsPayload.CpuDefault;
        /// <summary>#168 the per-particle draw order (particle-sort.md); null = simulation order.</summary>
        [JsonPropertyName("sortMode"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? SortMode { get; init; }
        /// <summary>#226 cells / buckets (particle-sort-methods.md); null = exact.</summary>
        [JsonPropertyName("sortMethod"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? SortMethod { get; init; }
        [JsonPropertyName("sortResolution"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public uint? SortResolution { get; init; }
        /// <summary>#285 why the draw depends on the camera (ViewDependence bits); 0 = evaluated once and shared.</summary>
        [JsonPropertyName("viewDependent"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public uint ViewDependent { get; init; }
        [JsonIgnore] public Guid RendererId { get; init; }
        /// <summary>The Engine Material on the Material pin, the target of Fluid 2D generated texture bindings.</summary>
        [JsonIgnore] public Guid? MaterialNodeId { get; init; }
        /// <summary>A Procedural Model wired to the card's Procedural Model pin: drawn instead of the model asset.</summary>
        [JsonPropertyName("proceduralModel"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public Guid? ProceduralModel { get; init; }
        /// <summary>The card's Material pin: a Procedural Material, or an Engine Material's slots, textures and inputs, replacing the model's.</summary>
        [JsonPropertyName("proceduralMaterial"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public Guid? ProceduralMaterial { get; init; }
        [JsonPropertyName("materials"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Materials { get; init; }
        [JsonPropertyName("textures"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Textures { get; init; }
        [JsonPropertyName("inputs"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Inputs { get; init; }
        /// <summary>#300 the material parameters each instance holds (docs/design/shared-materials.md); null = none.</summary>
        [JsonPropertyName("materialParameters"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public IReadOnlyList<MaterialParameterPayload>? MaterialParameters { get; init; }
        /// <summary>#351 where the output row has the place in the Vertex Animation, 0 to 1; null = the model is none.</summary>
        [JsonPropertyName("animationOffset"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public int? AnimationOffset { get; init; }
        /// <summary>
        /// #285 stage 2: the same Render Graph for the GPU model chain (as a CPU sprite's gpuRenderGraph); null when it
        /// cannot keep the CPU semantics (gpuRenderFallback says why), and the draw stays on the CPU path.
        /// </summary>
        [JsonPropertyName("gpuRenderGraph"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object? GpuRenderGraph { get; init; }
        [JsonPropertyName("gpuRenderFallback"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? GpuRenderFallback { get; init; }
    }

    /// <summary>#171 a Decal Renderer (docs/site/decal-renderer.md): its Render Graph places a box per particle.</summary>
    private sealed record CpuParticleDecalDescriptor(
        [property: JsonPropertyName("nodeId")] Guid NodeId,
        [property: JsonPropertyName("systemNodeId")] Guid SystemNodeId,
        [property: JsonPropertyName("kind")] string Kind,
        [property: JsonPropertyName("renderGraph")] string RenderGraph,
        [property: JsonPropertyName("drawMatrixRowNodeIds")] Guid[]? DrawMatrixRowNodeIds,
        [property: JsonPropertyName("maxAngle")] double MaxAngle)
    {
        [JsonPropertyName("target")] public RenderTargetPayload Target { get; init; } = RenderTargets.Payload(null);
        [JsonPropertyName("bounds")] public RendererBoundsPayload Bounds { get; init; } = RendererBoundsPayload.CpuDefault;
        /// <summary>#285 why the draw depends on the camera (ViewDependence bits); 0 = evaluated once and shared.</summary>
        [JsonPropertyName("viewDependent"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public uint ViewDependent { get; init; }
        [JsonIgnore] public Guid RendererId { get; init; }
        /// <summary>The Engine Material on the Material pin (the engine's decal material).</summary>
        [JsonIgnore] public Guid? MaterialNodeId { get; init; }
        [JsonPropertyName("materials"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Materials { get; init; }
        [JsonPropertyName("textures"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Textures { get; init; }
        [JsonPropertyName("inputs"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Inputs { get; init; }
    }

    /// <summary>#556 a Radial Blur Renderer (docs/design/post-process.md §10.2): its Render Graph gives each particle's place.</summary>
    private sealed record CpuParticleRadialBlurDescriptor(
        [property: JsonPropertyName("nodeId")] Guid NodeId,
        [property: JsonPropertyName("systemNodeId")] Guid SystemNodeId,
        [property: JsonPropertyName("kind")] string Kind,
        [property: JsonPropertyName("renderGraph")] string RenderGraph,
        [property: JsonPropertyName("drawMatrixRowNodeIds")] Guid[]? DrawMatrixRowNodeIds,
        [property: JsonPropertyName("depthTest")] bool DepthTest)
    {
        [JsonPropertyName("target")] public RenderTargetPayload Target { get; init; } = RenderTargets.Payload(null);
        [JsonPropertyName("bounds")] public RendererBoundsPayload Bounds { get; init; } = RendererBoundsPayload.CpuDefault;
        [JsonPropertyName("viewDependent"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public uint ViewDependent { get; init; }
    }

    /// <summary>#150 a Light Renderer (docs/site/light-renderer.md): its Render Graph gives each particle's light.</summary>
    private sealed record CpuParticleLightDescriptor(
        [property: JsonPropertyName("nodeId")] Guid NodeId,
        [property: JsonPropertyName("systemNodeId")] Guid SystemNodeId,
        [property: JsonPropertyName("kind")] string Kind,
        [property: JsonPropertyName("renderGraph")] string RenderGraph,
        [property: JsonPropertyName("drawMatrixRowNodeIds")] Guid[]? DrawMatrixRowNodeIds,
        [property: JsonPropertyName("lightType")] string LightType,
        [property: JsonPropertyName("maxLights")] int MaxLights)
    {
        [JsonPropertyName("target")] public RenderTargetPayload Target { get; init; } = RenderTargets.Payload(null);
        [JsonPropertyName("bounds")] public RendererBoundsPayload Bounds { get; init; } = RendererBoundsPayload.CpuDefault;
        [JsonPropertyName("viewDependent"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public uint ViewDependent { get; init; }
    }

    private sealed record CpuParticleMetaballDescriptor(
        [property: JsonPropertyName("nodeId")] Guid NodeId,
        [property: JsonPropertyName("systemNodeId")] Guid SystemNodeId,
        [property: JsonPropertyName("kind")] string Kind,
        [property: JsonPropertyName("renderGraph")] string RenderGraph,
        [property: JsonPropertyName("drawMatrixRowNodeIds")] Guid[]? DrawMatrixRowNodeIds,
        [property: JsonPropertyName("isoLevel")] double IsoLevel,
        [property: JsonPropertyName("voxelSize")] double VoxelSize,
        [property: JsonPropertyName("maxGridResolution")] int MaxGridResolution)
    {
        /// <summary>The Target this renderer sits under (post-process.md §2.1): framebuffer, or a render target slot.</summary>
        [JsonPropertyName("target")] public RenderTargetPayload Target { get; init; } = RenderTargets.Payload(null);
        /// <summary>Bounds (bounds.md §4): Auto + padding, or a Fixed box in the scope owner's space.</summary>
        [JsonPropertyName("bounds")] public RendererBoundsPayload Bounds { get; init; } = RendererBoundsPayload.CpuDefault;
        /// <summary>#285 why the draw depends on the camera (ViewDependence bits); 0 = evaluated once and shared.</summary>
        [JsonPropertyName("viewDependent"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public uint ViewDependent { get; init; }
        [JsonIgnore] public Guid RendererId { get; init; }
        /// <summary>The Engine Material on the Material pin, the target of Fluid 2D generated texture bindings.</summary>
        [JsonIgnore] public Guid? MaterialNodeId { get; init; }
        [JsonPropertyName("proceduralMaterial"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public Guid? ProceduralMaterial { get; init; }
        [JsonPropertyName("materials"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Materials { get; init; }
        [JsonPropertyName("textures"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Textures { get; init; }
        [JsonPropertyName("inputs"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object[]? Inputs { get; init; }
        /// <summary>The card's particle material links: rejected in <see cref="AddDraws"/> (the surface fuses many particles).</summary>
        [JsonIgnore] public IReadOnlyList<ParticleMaterialBinding> AttributeBindings { get; init; } = [];
    }

    /// <summary>A Metaball Renderer's surface fuses many particles, so it has no particle whose values a material
    /// link could read; the Render Graph's Color output is what blends across the surface.</summary>
    internal const string MetaballMaterialLinksUnsupported =
        "Particle material links are not available on a Metaball Renderer: its surface fuses many particles. " +
        "Clear the links and drive the surface through the Render Graph's Color output.";

    // The outer pin of a renderer input: the boundary node (Input Material / Input Model) wired to the port.
    private static string? InputPort(GraphNodeSnapshot system, Guid drawId, string port) =>
        RendererInputs.OuterPin(system.ChildGraph, drawId, port);

    /// <summary>
    /// A renderer's Material pin: the Engine Material (slots, textures, inputs with their graph sources) or the
    /// Procedural Material wired to the particle's pin for it. Sprite and Model renderers read it the same way.
    /// </summary>
    private static (GraphNodeSnapshot? Engine, Guid? Procedural, object[] Materials, object[] Textures, object[] Inputs) RendererMaterial(
        GraphNodeSnapshot system, GraphNodeSnapshot draw, IReadOnlyDictionary<Guid, GraphNodeSnapshot> flatNodes,
        ILookup<Guid, GraphConnectionSnapshot> flatIncoming, IRenderResourceBindingContext? resources, IReadOnlyList<Guid> systemScope)
    {
        if (InputPort(system, draw.Id, RendererInputs.MaterialPort) is not { } outerPortId) return (null, null, [], [], []);
        var outerMatEdge = flatIncoming[system.Id].FirstOrDefault(e => e.TargetPortId == outerPortId);
        var engineMaterialNode = outerMatEdge is not null &&
            flatNodes.TryGetValue(outerMatEdge.SourceNodeId, out var outerSrc) &&
            GraphNodeDefinition.Find(outerSrc.Kind)?.TypeName == "EngineMaterial"
            ? outerSrc
            : null;
        var proceduralMaterial = ProceduralProgramBindings.Source(system, outerPortId, "ProceduralMaterial",
            flatNodes, flatIncoming, new Dictionary<Guid, IReadOnlyList<Guid>>());
        if (engineMaterialNode is null) return (null, proceduralMaterial, [], [], []);
        var matSourceNode = engineMaterialNode;
        // The Engine Material sits beside the particle node, in its parent graph's scope.
        var parentScope = systemScope.Take(systemScope.Count - 1).ToArray();
        var matScope = resources?.GetInstancePath(engineMaterialNode.Id, parentScope) ?? parentScope;
        var drawDef = RenderNodeSchema.Effective(GraphNodeDefinition.All.Single(d => d.Kind == matSourceNode.Kind), matSourceNode.Parameters);
        var materialEntries = RenderNodeSchema.Read(drawDef, matSourceNode.Parameters);
        var materialSlots = RenderNodeSchema.ReadMaterials(drawDef, matSourceNode.Parameters);
        var materials = materialSlots
            .Where(slot => !string.IsNullOrEmpty(slot.Path) ||
                resources?.HasResourceUse(matSourceNode.Id, $"material:{slot.Slot}", matScope) == true)
            .Select(object (slot) => new
            {
                slot = slot.Slot,
                path = resources?.ResolvePath(matSourceNode.Id, $"material:{slot.Slot}", "material",
                    slot.Path, matScope) ?? slot.Path
            }).ToArray();
        var textures = materialEntries.Where(entry => entry.Kind == "texture")
            .Select(object (entry) =>
            {
                var rawTex = matSourceNode.Parameters?.FirstOrDefault(p => p.Id == entry.Id)?.Value.GetString()
                    ?? drawDef.Parameters.Single(p => p.Id == entry.Id).DefaultValue.GetString() ?? "";
                return new
                {
                    name = entry.Name,
                    slot = entry.Slot,
                    path = resources?.ResolvePath(matSourceNode.Id, "texture:" + entry.Id, "texture", rawTex, matScope) ?? rawTex,
                    association = RenderNodeSchema.MaterialAssociation(entry),
                    index = entry.Index
                };
            }).ToArray();
        var inputs = materialEntries.Where(entry => entry.Kind != "texture")
            .Select(object (entry) =>
            {
                var declared = drawDef.Parameters.Single(p => p.Id == entry.Id);
                var val = matSourceNode.Parameters?.FirstOrDefault(p => p.Id == entry.Id)?.Value ?? declared.DefaultValue;
                var defaults = entry.Kind == "scalar"
                    ? new[] { val.GetDouble() }
                    : val.EnumerateArray().Select(v => v.GetDouble()).ToArray();
                var source = flatIncoming[matSourceNode.Id].SingleOrDefault(e => e.TargetPortId == entry.Id);
                return new
                {
                    id = entry.Id,
                    width = defaults.Length,
                    sourceNodeId = source is null ? (Guid?)null : source.SourceNodeId,
                    sourceComponent = 0,
                    defaults,
                    materialParameter = new
                    {
                        name = entry.Name,
                        slot = entry.Slot,
                        association = RenderNodeSchema.MaterialAssociation(entry),
                        index = entry.Index
                    }
                };
            }).ToArray();
        return (engineMaterialNode, proceduralMaterial, materials, textures, inputs);
    }

    private sealed record CpuParticleDrawDescriptor(
        [property: JsonPropertyName("nodeId")] Guid NodeId,
        [property: JsonPropertyName("systemNodeId")] Guid SystemNodeId,
        [property: JsonPropertyName("material")] string Material,
        [property: JsonPropertyName("drawScale")] double DrawScale,
        [property: JsonPropertyName("renderGraph")] string RenderGraph,
        [property: JsonPropertyName("drawMatrixRowNodeIds")] Guid[]? DrawMatrixRowNodeIds,
        [property: JsonPropertyName("spriteAnimation")] ParticleSpriteAnimation? SpriteAnimation,
        [property: JsonPropertyName("proceduralTexture"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] Guid? ProceduralTexture,
        [property: JsonPropertyName("proceduralMaterial"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] Guid? ProceduralMaterial,
        [property: JsonPropertyName("materials"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] object[]? Materials,
        [property: JsonPropertyName("textures"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] object[]? Textures,
        [property: JsonPropertyName("inputs"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] object[]? Inputs)
    {
        /// <summary>Crossfade between frames (the flipbook blend channel follows the fractional frame).</summary>
        [JsonPropertyName("frameBlend"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public bool FrameBlend { get; init; }
        /// <summary>#219 the built-in sprite material's soft particles and camera fade; null = off.</summary>
        [JsonPropertyName("softParticles"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public SoftParticlesPayload? SoftParticles { get; init; }
        /// <summary>The Target this renderer sits under (post-process.md §2.1): framebuffer, or a render target slot.</summary>
        [JsonPropertyName("target")] public RenderTargetPayload Target { get; init; } = RenderTargets.Payload(null);
        /// <summary>Bounds (bounds.md §4): Auto + padding, or a Fixed box in the scope owner's space.</summary>
        [JsonPropertyName("bounds")] public RendererBoundsPayload Bounds { get; init; } = RendererBoundsPayload.CpuDefault;
        /// <summary>#168 the per-particle draw order (particle-sort.md); null = simulation order.</summary>
        [JsonPropertyName("sortMode"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? SortMode { get; init; }
        /// <summary>#226 cells / buckets (particle-sort-methods.md); null = exact.</summary>
        [JsonPropertyName("sortMethod"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? SortMethod { get; init; }
        [JsonPropertyName("sortResolution"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public uint? SortResolution { get; init; }
        /// <summary>#285 why the draw depends on the camera (ViewDependence bits); 0 = evaluated once and shared.</summary>
        [JsonPropertyName("viewDependent"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public uint ViewDependent { get; init; }
        [JsonIgnore] public Guid RendererId { get; init; }
        [JsonIgnore] public IReadOnlyList<ParticleMaterialBinding> AttributeBindings { get; init; } = [];
        /// <summary>#300 the material parameters each instance holds (docs/design/shared-materials.md); null = none.</summary>
        [JsonPropertyName("materialParameters"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public IReadOnlyList<MaterialParameterPayload>? MaterialParameters { get; init; }
        /// <summary>
        /// #151 2b: the same Render Graph for the GPU sprite path (docs/design/cpu-particle-speed.md, "Fix 2b"): the
        /// Render-stage packet, its output row, and the CPU values it reads as named attributes; null when it cannot keep
        /// the CPU semantics (gpuRenderFallback says why), and the draw stays on the CPU path.
        /// </summary>
        [JsonPropertyName("gpuRenderGraph"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public object? GpuRenderGraph { get; init; }
        [JsonPropertyName("gpuRenderFallback"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? GpuRenderFallback { get; init; }
    }

    /// <summary>
    /// #151 2b, #285 stage 2: the gpuRenderGraph payload of a CPU sprite or model (the GPU renderer's renderGraph object
    /// plus cpuInputs).
    /// </summary>
    private static (object? Graph, string? Fallback) CpuRendererGpuPayload(GraphNodeSnapshot draw)
    {
        var (compiled, fallback) = GpuRenderGraph.CompileCpuRenderer(draw);
        if (compiled is null) return (null, fallback);
        return (new
        {
            base64 = compiled.Program.Base64,
            operators = compiled.Program.Operators,
            operatorPacks = compiled.Program.OperatorPacks,
            stride = compiled.Program.Stride,
            outputs = compiled.Program.Outputs.Select(output => new { id = output.Id, offset = output.Offset, width = output.Width, space = output.Space }),
            cpuInputs = compiled.Inputs.Select(input => new { source = input.Source, index = input.Index, offset = input.Offset, width = input.Width }),
            positionSource = compiled.PositionSource,
            boundsFallback = compiled.BoundsFallback,
            sizeSource = compiled.SizeSource,
            sizeConstant = compiled.SizeConstant
        }, null);
    }

    public static byte[] AddDraws(byte[] scene, GraphSnapshot graph, IRenderResourceBindingContext? resources, VfxCompileOptions? options = null)
    {
        ParticleTopology.RejectUnsupported(graph);
        if (!Contains(graph))
        {
            return scene;
        }
        var root = System.Text.Json.Nodes.JsonNode.Parse(scene)!.AsObject();
        var descriptors = CollectDraws(graph, resources, options);
        var draws = JsonSerializer.SerializeToNode(descriptors);
        if (draws!.AsArray().Any(d => d?["proceduralMaterial"] is not null || d?["proceduralTexture"] is not null ||
                d?["proceduralModel"] is not null))
        {
            var flat = GroupBoundaryLowering.Lower(ProceduralLowering.Lower(graph));
            var flatNodes = flat.Nodes.Where(n => n.Kind != GraphNodeKind.SpawnableGroup).ToDictionary(n => n.Id);
            var flatIncoming = flat.Connections.ToLookup(e => e.TargetNodeId);
            var compiledProc = ProceduralProgramBindings.Resources(flatNodes, flatIncoming,
                new Dictionary<Guid, IReadOnlyList<Guid>>());
            if (compiledProc.Length > 0)
            {
                var procArray = root["proceduralResources"] as System.Text.Json.Nodes.JsonArray;
                if (procArray is null)
                {
                    procArray = new System.Text.Json.Nodes.JsonArray();
                    root["proceduralResources"] = procArray;
                }
                var existingIds = procArray
                    .Select(item => item?["nodeId"]?.GetValue<Guid>())
                    .Where(id => id.HasValue)
                    .Select(id => id!.Value)
                    .ToHashSet();
                var serializedProc = JsonSerializer.SerializeToNode(compiledProc, new JsonSerializerOptions(JsonSerializerDefaults.Web))!.AsArray();
                foreach (var entry in serializedProc)
                {
                    if (entry?["nodeId"] is { } idNode && existingIds.Add(idNode.GetValue<Guid>()))
                    {
                        procArray.Add(entry.DeepClone());
                    }
                }
            }
        }
        if (descriptors.Any(d => d is CpuParticleMetaballDescriptor { AttributeBindings.Count: > 0 }))
            throw new InvalidDataException(MetaballMaterialLinksUnsupported);
        for (var index = 0; index < descriptors.Length; ++index)
        {
            if (descriptors[index] is CpuParticleModelDescriptor { AttributeBindings.Count: > 0, ProceduralMaterial: { } pixels } model) // #337
            {
                draws![index]!["proceduralMaterial"] = JsonValue.Create(ParticleMaterialRenderCompilation.Specialize(
                    root, pixels, model.RendererId, null, model.AttributeBindings,
                    declaredParameters: ParticleMaterialRenderCompilation.DeclaredParameters(graph, pixels), modelSlots: model.CustomSlots));
                continue;
            }
            if (descriptors[index] is not CpuParticleDrawDescriptor descriptor || descriptor.AttributeBindings.Count == 0) continue;
            if (descriptor.ProceduralMaterial is not { } material)
                throw new InvalidDataException("Particle material links require a Procedural Material.");
            var customSlots = new List<int>();
            draws![index]!["proceduralMaterial"] = JsonValue.Create(ParticleMaterialRenderCompilation.Specialize(
                root, material, descriptor.RendererId, null, descriptor.AttributeBindings, customSlots: customSlots,
                declaredParameters: ParticleMaterialRenderCompilation.DeclaredParameters(graph, material)));
            if (customSlots.Count > 0) draws[index]!["materialCustomSlots"] = JsonSerializer.SerializeToNode(customSlots);
        }
        for (var index = 0; index < descriptors.Length; ++index)
        {
            var renderer = descriptors[index] switch
            {
                CpuParticleDrawDescriptor sprite => sprite.RendererId,
                CpuParticleModelDescriptor model => model.RendererId,
                CpuParticleMetaballDescriptor metaball => metaball.RendererId,
                _ => Guid.Empty
            };
            if (renderer != Guid.Empty && draws![index]!["proceduralMaterial"]?.GetValue<Guid>() is { } drawn)
                ParticleMaterialRenderCompilation.RequireValues(root, drawn, graph, renderer);
        }
        // Fluid 2D generated textures bound to a Model or Metaball card's Engine Material: the runtime binds
        // them to this renderer's material slots (the GPU payload gathers them as generatedDrawBindings).
        static (Guid NodeId, Guid MaterialId)? EngineMaterialCard(object descriptor) => descriptor switch
        {
            CpuParticleModelDescriptor { MaterialNodeId: { } model } item => (item.NodeId, model),
            CpuParticleMetaballDescriptor { MaterialNodeId: { } metaball } item => (item.NodeId, metaball),
            CpuParticleDecalDescriptor { MaterialNodeId: { } decal } item => (item.NodeId, decal),
            CpuParticleProjectDescriptor { MaterialNodeId: { } own } item => (item.NodeId, own),
            _ => null
        };
        var generated = descriptors.Any(d => EngineMaterialCard(d) is not null)
            ? GpuProgramDeliveryService.GeneratedDrawBindings(graph) : [];
        for (var index = 0; index < descriptors.Length && generated.Count != 0; ++index)
        {
            if (EngineMaterialCard(descriptors[index]) is not { } card) continue;
            var bindings = generated.Where(binding => binding.NodeId == card.MaterialId)
                .Select(binding => binding with { NodeId = card.NodeId }).ToArray();
            if (bindings.Length != 0)
                draws![index]!["generatedTextures"] = JsonSerializer.SerializeToNode(bindings, new JsonSerializerOptions(JsonSerializerDefaults.Web));
        }
        // Ribbon renderers are already in cpuParticles[] (RenderProgramBindings); the particle renderers follow them.
        if (root["cpuParticles"] is System.Text.Json.Nodes.JsonArray ribbons)
        {
            foreach (var draw in draws!.AsArray().ToArray())
            {
                draws.AsArray().Remove(draw);
                ribbons.Add(draw);
            }
            if (ribbons.Count > 128)
                throw new InvalidDataException("A render scope supports at most 128 draws." + LimitRegistry.Cite("render-scope-draws"));
        }
        else
        {
            root["cpuParticles"] = draws;
        }
        var result=JsonSerializer.SerializeToUtf8Bytes(root);
        if (result.Length>4*1024*1024) throw new InvalidDataException("CPU particle render configuration exceeds 4 MiB." + LimitRegistry.Cite("render-config-size"));
        return result;
    }
}
