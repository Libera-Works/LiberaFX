using LiberaFx.Converter.Gpu;
using LiberaFx.Models;
using LiberaFx.Models.Graph;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Services.Gpu;

public sealed record GpuKernelPacket(string Id, KernelStage Stage, string Base64)
{
    /// <summary>#294: the operators the packet uses by full name, and the packs (with their table hash) they come from.</summary>
    public IReadOnlyList<GpuPacketOperator> Operators => GpuOperatorNames.Used(Base64, ProjectOperators);
    public IReadOnlyList<GpuPacketPack> OperatorPacks { get; init; } = GpuOperatorNames.Packs;
    /// <summary>#326: the operators of the project's shaders.</summary>
    [JsonIgnore] public IReadOnlyList<string> ProjectOperators { get; init; } = [];
    internal static GpuKernelPacket Of(CompiledRegisterKernel kernel, bool recordsEvents = false) =>
        new(kernel.KernelId, kernel.Stage, Convert.ToBase64String(kernel.SerializeLittleEndian(recordsEvents))) { OperatorPacks = kernel.Packs, ProjectOperators = kernel.ProjectOperators };
}
public sealed record GpuMetaballSettings(double IsoLevel, double VoxelSize, int MaxGridResolution);
/// <summary>#175 "builtin:decal": the GPU Decal Renderer's Max angle (degrees, (0, 180]).</summary>
public sealed record GpuDecalSettings(double MaxAngle);
/// <summary>#150 "builtin:light": the GPU Light Renderer's settings, as on the CPU card.</summary>
public sealed record GpuLightSettings(string LightType, int MaxLights);
public sealed record GpuRendererBinding(string FlowId, string Renderer, string Material, double SizeScale,
    [property:JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] ParticleSpriteAnimation? SpriteAnimation = null,
    [property:JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] Guid? ProceduralTexture = null,
    [property:JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] Guid? ProceduralMaterial = null,
    [property:JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] IReadOnlyList<object>? Materials = null,
    [property:JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] IReadOnlyList<object>? Textures = null,
    [property:JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] IReadOnlyList<object>? Inputs = null,
    [property:JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] GpuRenderProgram? RenderGraph = null)
{
    /// <summary>
    /// "builtin:model": the model of the GPU Model Renderer (ParticleModelPayload), drawn with engine
    /// instancing; its Render Graph places each live particle and colours it through custom data.
    /// </summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public object? Model { get; init; }
    /// <summary>#181 "builtin:model": the scope's Procedural Model on the Model pin (Model then has no asset path).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Guid? ProceduralModel { get; init; }
    /// <summary>"builtin:metaball": GPU Marching Cubes metaball surface settings.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuMetaballSettings? Metaball { get; init; }
    /// <summary>#175 "builtin:decal": an engine decal per live particle, placed by the read-back Render Graph rows.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuDecalSettings? Decal { get; init; }
    /// <summary>#150 "builtin:light": a fake light is drawn from the Render Graph rows, an engine light is placed by the read-back rows.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuLightSettings? Light { get; init; }
    /// <summary>Crossfade between flipbook frames (sprite renderers with sprite data).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool FrameBlend { get; init; }
    /// <summary>#219 "builtin:sprite" with the built-in default material: soft particles and camera fade; null = off.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public SoftParticlesPayload? SoftParticles { get; init; }
    /// <summary>The Target this renderer sits under (post-process.md §2.1): framebuffer, or a render target slot.</summary>
    public RenderTargetPayload Target { get; init; } = RenderTargets.Payload(null);
    /// <summary>Bounds (bounds.md §4): GPU renderers are Fixed only, a box in the scope owner's space.</summary>
    public RendererBoundsPayload Bounds { get; init; } = RendererBoundsPayload.GpuDefault;
    /// <summary>#168 Sprite / Model: the per-particle draw order (particle-sort.md); null = simulation order.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? SortMode { get; init; }
    /// <summary>#226 cells / buckets over the Fixed bounds box (particle-sort-methods.md); null = exact.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? SortMethod { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public uint? SortResolution { get; init; }
    /// <summary>#285 why the renderer depends on the camera (ViewDependence bits); 0 = evaluated once and shared.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public uint ViewDependent { get; init; }
    /// <summary>#300 the material parameters each instance holds (docs/design/shared-materials.md); null = none.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<MaterialParameterPayload>? MaterialParameters { get; init; }
    /// <summary>#351 the place in the Vertex Animation that is the Procedural Model, in the output row; null = none.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public int? AnimationOffset { get; init; }
}
/// <summary>
/// A Ribbon renderer of this program's particles (world-layers.md W6-2): the program builds the
/// Trail / Chain / Radial strips from its particle buffer on the GPU and draws them with its fixed
/// shader. Width is the particle's Size.x × Width; SizeScale converts it like the sprite renderer.
/// UvMode is LIBERA_RIBBON_UV_* (0 stretch, 1 tile, 2 3-Slice Length, 3 3-Slice Ratio, 4 tile world) and UvParams the
/// shader's Uv constant (RibbonRendererCompiler.UvSettings.GpuParams).
/// </summary>
public sealed record GpuTopologyDraw(Guid NodeId, string Rule, int TrailPoints, double MaxAge, double MaxSegment,
    double TailWidth, double TailAlpha, double MinDistance, int Subdivisions, double[] Center,
    double Width, double[] Tint, bool CameraFacing, bool CrossRibbon, double[] Up, int UvMode, double[] UvParams,
    double SizeScale)
{
    /// <summary>
    /// #181: the look on the card's Material pin. "builtin:default-ribbon" (nothing wired) draws with the fixed strip shader
    /// (white, blended as alpha); "builtin:engine-material" (one Engine Material: Materials, Textures, Inputs)
    /// and "builtin:procedural-material" (ProceduralMaterial) draw the built strips as a surface with that material.
    /// </summary>
    public string Material { get; init; } = RibbonRendererCompiler.DefaultMaterial;
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Guid? ProceduralMaterial { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<object>? Materials { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<object>? Textures { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<object>? Inputs { get; init; }
    // Neighbour rules (spatial, shortestPath, propagation) and the Filter length; zero elsewhere.
    // Passes: Propagation's passes, or Shortest Path's relaxation passes per step on the GPU.
    public double Radius { get; init; }
    /// <summary>#479 Surface Edges: the Point Set (its index in the scope) whose edges join the particles.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public int? Surface { get; init; }
    public int MaxNeighbors { get; init; }
    public double MaxDistance { get; init; }
    public int Metric { get; init; }
    public int Falloff { get; init; }
    public int Aggregate { get; init; }
    public int Passes { get; init; }
    public double BlendWeight { get; init; }
    public bool IncludeSelf { get; init; }
    public double FilterLength { get; init; }
    /// <summary>#149 Trail: the tail is cut (interpolated) to this length; 0 off.</summary>
    public double MaxLength { get; init; }
    /// <summary>
    /// Of a ribbon without a material: how much of the camera's exposure is taken out again, 0 follows it, 1 looks the
    /// same at every exposure (docs/design/fluid-3d.md §5.3). With a material the material decides.
    /// </summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public double ExposureCompensation { get; init; }
    /// <summary>Custom Topology: the rule graph's register packet and inputs (GpuTopologyCustom); null for the built-in rules.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public LiberaFx.Converter.Cpu.CustomTopologyCompilation.GpuProgram? Custom { get; init; }
    /// <summary>
    /// #92: a Direct Draw card's Draw Matrix rows (RibbonRendererCompiler.BindDrawMatrices) when connected; with
    /// <see cref="Direct"/> the topology is built with them alone (#286). Null: identity.
    /// </summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Guid[]? DrawMatrixRowNodeIds { get; init; }
    /// <summary>#562: the nodes that have the Width (a Float) and the Tint (a FloatX4) of the frame, when one of the two pins has a wire.</summary>
    public Guid[]? LookNodeIds { get; init; }
    /// <summary>
    /// #286: drawn by a Direct Draw's card: the topology is built with the card's own Draw Matrix alone (one Draw Matrix
    /// per point, the drawer's), in place of the system's Draw Matrix.
    /// </summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool Direct { get; init; }
    /// <summary>The Target this Ribbon renderer sits under (post-process.md §2.1).</summary>
    public RenderTargetPayload Target { get; init; } = RenderTargets.Payload(null);
    /// <summary>
    /// #128: the Ribbon renderer's Render Graph (Ribbon contract, stride 12: position 0, size 3, color 5, normal 9) as a
    /// Render-stage packet GpuTopologyRender runs per built point after the topology build; null for the default graph
    /// (nothing to evaluate).
    /// </summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuRenderProgram? RenderGraph { get; init; }
    /// <summary>#225: the attributes of the particles that the points carry for the material and the Render Graph (GpuRibbonValues).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuPointValue>? PointValues { get; init; }
    /// <summary>Bounds (bounds.md §4): GPU renderers are Fixed only, a box in the scope owner's space.</summary>
    public RendererBoundsPayload Bounds { get; init; } = RendererBoundsPayload.GpuDefault;
    /// <summary>#140: built only for GPU Topology Points (a pointSetPublishes entry names it); never drawn.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool PublishOnly { get; init; }
    /// <summary>#193: a Constraint Solver link topology (publish-only, no Point Set entry): 1 Stretch links, 2 Bend links.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public int Links { get; init; }
    /// <summary>#469: of a link topology, the Constraint it feeds, and how many Constraints run before it is built (0: before Update).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public int Constraint { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public int Group { get; init; }
    /// <summary>#186 Loop: every strip of 3 or more points is drawn closed (its last point joins its first).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool Loop { get; init; }
    /// <summary>#409 Interpolate: the curve of the points added to every link (Subdivisions pieces): 0 Catmull-Rom, 1 B-spline, 2 linear.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public int Curve { get; init; }
    /// <summary>#285 why the ribbon depends on the camera (ViewDependence bits); 0 = evaluated once and shared.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public uint ViewDependent { get; init; }
}
/// <summary>
/// W6-3: this program's particles are a World Field source with these tags. The engine reduces them
/// on the GPU to a hash table of Slots coarse cells (Cell in simulation units) and reads it back
/// asynchronously while a Collect Libera Particles Field takes the tags (see GpuFieldReadback).
/// </summary>
public sealed record GpuFieldSource(IReadOnlyList<string> Tags, double Cell, int Slots);
/// <summary>
/// One GPU Particle for every engine: its register packets run on the shared interpreter (shader
/// SDK module GpuParticle) and each sprite's Render Graph on GpuRenderGraph; no per-effect shader.
/// </summary>
/// <summary>
/// One Point Set a GPU particle program publishes (#140, docs/design/gpu-point-set-sources.md): the scope table index
/// Set, from its particles (Topology = -1) or from its publish-only TopologyDraws[Topology]; Points and Primitives are
/// the region's capacities (Core's liberafx/engine/PointSets/LbGpuPointSetSource.h and the engines' snapshot use the same numbers).
/// #175 Events: Event Points kinds (1 deaths | 2 Emit Event) published from the system's Events buffer; 0 = its live
/// particles.
/// </summary>
public sealed record GpuPointSetPublish(int Set, int Topology, int Points, int Primitives)
{
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public int Events { get; init; }
    /// <summary>#347: the values of the particles that the region stores, by their slot in Editor/Assets/Gpu/Layout.json; only Velocity.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<int>? Values { get; init; }
    public const int VelocityValue = 1;
    /// <summary>#347: the mask of the Emit Event names that the set reads (GpuEventNames.Mask); 0: all of them.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public int Names { get; init; }
}
public sealed record GpuProgramDelivery(
    long ProgramSequence, Guid NodeId, GpuExportMetadata Metadata,
    IReadOnlyList<GpuKernelPacket> RegisterKernels,
    IReadOnlyDictionary<string, string> ResourceAssetPaths,
    int RendererBindingsVersion, IReadOnlyList<GpuRendererBinding> RendererBindings)
{
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyDictionary<string, GeneratedGpuResourceReference>? GeneratedResources { get; init; }
    /// <summary>W6-2: Ribbon renderers of this program's particles.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuTopologyDraw>? TopologyDraws { get; init; }
    /// <summary>W6-3: World Field source through GPU readback.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuFieldSource? FieldSource { get; init; }
    /// <summary>Particle Fields this program feeds (field-kinds.md §10.6): gathered on the GPU and read back.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuParticleFieldGather>? ParticleFields { get; init; }
    /// <summary>#140: Point Sets this program publishes on the GPU (docs/design/gpu-point-set-sources.md).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuPointSetPublish>? PointSetPublishes { get; init; }
    /// <summary>#212: K children per event of a GPU Event Points set, decided on the GPU (docs/design/gpu-event-spawn.md).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuEventSpawnDelivery? EventSpawn { get; init; }
}
/// <summary>#212 eventSpawn: the Event Points set's index in the scope table and the children per event.</summary>
public sealed record GpuEventSpawnDelivery(int Set, int PerEvent);
public sealed record GpuExecutableProgram(Guid NodeId, GpuProgramDelivery Delivery);
/// <summary>How a Fluid 2D plane is drawn: one of the builtin:fluid-* looks and the plane scale. Nothing else.</summary>
public sealed record GpuFluidRenderer(string Material, double SizeScale);
public sealed record GpuFluidProgram(Guid NodeId, Fluid2DSettings Settings, GpuFluidRenderer Renderer)
{
    /// <summary>FluidPush: the Field table index of the Field that pushes it, its place among the fluids, and whether it pushes itself.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public int? PushedBy { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public int StepOrder { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool InLoop { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public bool? AutomaticPlane { get; init; }
    /// <summary>Its coarse grid for Collect Libera Fluids (field-kinds.md §7.1), when it writes to World Fields.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuFluidField? FieldGrid { get; init; }
    /// <summary>The engine asset that a Flow Map is filled from (model FlowMap).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Texture { get; init; }
}
/// <summary>
/// A Fluid 3D simulation (docs/design/fluid-3d.md): the fixed SDK kernels (module fluid-3d) run the
/// settings; PushedBy, StepOrder and InLoop are its FluidPush; FieldSource publishes it to World Fields.
/// </summary>
public sealed record GpuFluid3DProgram(Guid NodeId, Fluid3DSettings Settings)
{
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public int? PushedBy { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public int StepOrder { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool InLoop { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuFieldSource? FieldSource { get; init; }
    /// <summary>Its coarse grid for Collect Libera Fluids (field-kinds.md §7.1), when it writes to World Fields.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public GpuFluidField? FieldGrid { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuFluidSurfaceEvents>? SurfaceEvents { get; init; }
}
/// <summary>#399 (docs/design/fluid-spray.md): a Point Set that the water's surface fills on the GPU: its index in the scope's table,
/// the most points of a frame, Amount and From speed.</summary>
public sealed record GpuFluidSurfaceEvents(int Set, int Points, double Amount, double FromSpeed);
public sealed record GpuExecutablePayload(int Version, IReadOnlyList<GpuExecutableProgram> Programs)
{
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuFluidProgram>? FluidPrograms { get; init; }
    /// <summary>Fluid 3D.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuFluid3DProgram>? Fluid3DPrograms { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuGeneratedRenderTexture>? GeneratedDrawBindings { get; init; }
    /// <summary>Fluids of ancestor scopes that this scope's programs read (Local Field: a child sees its ancestors).
    /// The runtime resolves each through the spawning instance's parent chain.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<GpuAncestorProducer>? AncestorProducers { get; init; }
    /// <summary>With <see cref="AncestorProducers"/>: the scopes above this one, nearest first (null = the root).
    /// A runtime walks them with each instance's parent instance id.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<Guid?>? ParentScopes { get; init; }
}
public sealed record GpuGeneratedRenderTexture(Guid NodeId, int Slot, string Name, int Association, int Index,
    Guid ProducerNodeId, string OutputId, bool MainTexture);
public sealed record GpuDrawTextureTarget(Guid NodeId, string NodeName, string ParameterId, string ParameterName);
public sealed record GpuContainerDiagnostic(Guid NodeId, GpuDiagnostic Diagnostic);

/// <summary>A fluid in an ancestor scope; <paramref name="ContainerId"/> is the Spawnable Group that owns it, null for the root.</summary>
public sealed record GpuAncestorProducer(Guid NodeId, Guid? ContainerId, string Kind);

/// <summary>A fluid visible to a nested scope, with its state for validation.</summary>
public sealed record GpuAncestorFluid(GraphNodeSnapshot Node, Guid? ContainerId);

/// <summary>What a nested scope sees above it: the fluids of its ancestors and the ancestor scopes, nearest first.</summary>
public sealed record GpuAncestorContext(IReadOnlyList<GpuAncestorFluid> Fluids, IReadOnlyList<Guid?> ParentScopes)
{
    public static readonly GpuAncestorContext Root = new([], []);
}

public static class GpuProgramDeliveryService
{
    // Only a whole effect has the Field table that the pin Pushed by is resolved with.
    private static FluidPush Push(GraphNodeSnapshot fluid) => FluidPushes.Read(fluid) ?? (!FluidPushes.IsPushed(fluid) ? FluidPush.None
        : throw new InvalidDataException($"Fluid '{fluid.Name}' is pushed by a Field: export the whole effect, not the fluid alone."));

    /// <summary>The Fluid 2D / Fluid 3D nodes of one execution scope, as seen by its nested scopes.</summary>
    public static IReadOnlyList<GpuAncestorFluid> ScopeFluids(GraphSnapshot graph, Guid? containerId) =>
        Containers(graph).Where(node => GpuParticleEditorService.IsFluid(node.Kind)).Select(node => new GpuAncestorFluid(node, containerId)).ToArray();

    private static GpuEditorState StateForDelivery(GraphSnapshot graph, GraphNodeSnapshot node, bool hostEmission = true)
    {
        ParticleTopology.RejectUnsupported(node.Parameters);
        var state = GpuParticleEditorService.ReadState(node);
        if (!hostEmission) state = GpuParticleEditorService.WithEmissionDefaults(state, node.ChildGraph);
        if (hostEmission && (ParticleEmission.Stage(node.ChildGraph) is not null || node.Parameters?.Any(p => p.Id == "liberafxEmissionTotal") == true))
            state = state with { Program = state.Program with { SpawnRate = 0, InitialBurst = null } };
        bool Connected(GraphSnapshot scope) => scope.Connections.Any(e => e.TargetNodeId == node.Id && e.TargetPortId == "emitterMatrix") ||
            scope.Nodes.Any(n => n.Kind != GraphNodeKind.SpawnableGroup && n.ChildGraph is { } child && Connected(child));
        if (!Connected(graph)) return state;
        if (state.IsFluid) throw new InvalidDataException("Emitter Matrix applies to particle emitter shapes. Use Draw Matrix to place a fluid domain.");
        return state.Program.PlacesOfEffect ? state : state with { Program = state.Program with { TransformEmitterShape = true } };
    }
    private static string FlowMapTexture(GraphNodeSnapshot node, GpuEditorState state) =>
        state.ResourceAssetPaths.GetValueOrDefault(FlowMapFluid.Texture) is { } path && !string.IsNullOrWhiteSpace(path) ? path
            : throw new InvalidDataException($"Flow Map Field '{node.Name}' needs a texture.");

    private const int MaximumProgramsPerScope = 16;
    private static readonly JsonSerializerOptions PayloadJson = new(JsonSerializerDefaults.Web)
    {
        Converters = { new JsonStringEnumConverter() }
    };

    public static IEnumerable<GraphNodeSnapshot> Containers(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            // A GPU particle's Topology Graph is editor data (lowered into the root topology); deliveries never see it.
            if (node.KindDomain == "GpuParticle")
                yield return node.ChildGraph is { } own && own.Nodes.Any(item => GraphLayers.IsHidden(item.Kind))
                    ? node with { ChildGraph = GraphLayers.StripHidden(own) } : node;
            else if (node.Kind != GraphNodeKind.SpawnableGroup && node.ChildGraph is { } child)
                foreach (var nested in Containers(child)) yield return nested;
        }
    }
    public static IReadOnlyList<GpuContainerDiagnostic> Validate(GraphSnapshot graph) =>
        Containers(graph).SelectMany(ValidateContainer)
            .Concat(ValidateGeneratedResources(graph))
            .Concat(GeneratedDrawBindings(graph, out _, out _)).ToArray();

    private static IEnumerable<GpuContainerDiagnostic> ValidateContainer(GraphNodeSnapshot node)
    {
        var state = GpuParticleEditorService.ReadState(node);
        foreach (var diagnostic in GpuParticleEditorService.Diagnostics(state, node.ChildGraph))
            yield return new(node.Id, diagnostic);
        if (ParticleTopology.Read(node.Parameters) is not null)
            yield return new(node.Id, new GpuDiagnostic("ParticleTopologyUnsupported", ParticleTopology.UnsupportedMessage));
    }

    public static IReadOnlyList<GpuGeneratedRenderTexture> GeneratedDrawBindings(GraphSnapshot graph)
    {
        return GeneratedDrawBindings(graph, out IReadOnlySet<Guid> _);
    }

    /// <param name="shown">The fluids whose picture a draw or a material shows.</param>
    private static IReadOnlyList<GpuGeneratedRenderTexture> GeneratedDrawBindings(GraphSnapshot graph, out IReadOnlySet<Guid> shown)
    {
        var errors = GeneratedDrawBindings(graph, out var bindings, out shown);
        if (errors.Count != 0) throw new GpuValidationException(errors.Select(error => error.Diagnostic));
        return bindings;
    }

    private static IReadOnlyList<GpuContainerDiagnostic> GeneratedDrawBindings(GraphSnapshot graph, out IReadOnlyList<GpuGeneratedRenderTexture> bindings,
        out IReadOnlySet<Guid> shown)
    {
        var producers = new HashSet<Guid>();
        shown = producers;
        var errors = new List<GpuContainerDiagnostic>();
        var result = new List<GpuGeneratedRenderTexture>();
        var nodes = ScopeNodes(graph).ToDictionary(node => node.Id);
        var slots = new HashSet<(Guid, string)>();
        foreach (var producer in Containers(graph))
        {
            var state = GpuParticleEditorService.ReadState(producer);
            if (state.Fluid2D is null) continue;
            foreach (var consumer in state.GeneratedConsumers ?? [])
            {
                var definition = nodes.TryGetValue(consumer.TargetNodeId, out var target)
                    ? GraphNodeDefinition.All.FirstOrDefault(item => item.Kind == target.Kind) : null;
                if (definition?.TypeName == "ProceduralMaterial")
                {
                    // #488: its textures go with the material (ProceduralProgramBindings), not with a draw.
                    if (MaterialProblem(target!, consumer, slots) is { } problem)
                        errors.Add(new(producer.Id, new("GeneratedDrawBinding", $"The fluid '{producer.Name}' shows its picture on the Procedural Material '{target!.Name}': {problem}")));
                    else producers.Add(producer.Id);
                    continue;
                }
                var parameter = definition is null ? null : RenderNodeSchema.Read(definition, target!.Parameters)
                    .FirstOrDefault(item => item.Id == consumer.ParameterId && item.Kind == "texture");
                var main = consumer.ParameterId == "assetPath" && definition is not null && RibbonRendererSchema.Is(definition.Kind);
                if (definition is null || (!main && parameter is null) || (main && consumer.OutputId != "ColorOutput") || !slots.Add((consumer.TargetNodeId, consumer.ParameterId)) ||
                    consumer.OutputId is not ("DyeOutput" or "ColorOutput" or "FieldOutput"))
                {
                    errors.Add(new(producer.Id, new("GeneratedDrawBinding", "Generated texture target must be a unique supported draw/texture slot in the same scope.")));
                    continue;
                }
                producers.Add(producer.Id);
                result.Add(new(target!.Id, parameter?.Slot ?? 0, parameter?.Name ?? "", parameter?.Association ?? 2,
                    parameter?.Index ?? -1, producer.Id, consumer.OutputId, main));
            }
        }
        if (result.Count > 64)
            errors.Add(new(Guid.Empty, new("GeneratedDrawBindingLimit", "A scope supports at most 64 generated draw texture bindings." + LimitRegistry.Cite("generated-draw-bindings"))));
        bindings = result.ToArray();
        return errors;
    }

    private static string? MaterialProblem(GraphNodeSnapshot material, GpuGeneratedTextureConsumer consumer, HashSet<(Guid, string)> taken) =>
        !MaterialTextures(material).Contains(consumer.ParameterId) ? $"no node of it reads '{consumer.ParameterId}'. Choose another texture, or remove this one from the fluid."
        : consumer.OutputId is not ("DyeOutput" or "ColorOutput" or "FieldOutput") ? $"a fluid has no output '{consumer.OutputId}'."
        : !taken.Add((material.Id, consumer.ParameterId)) ? $"another fluid is on '{consumer.ParameterId}' already." : null;

    private static IEnumerable<string> MaterialTextures(GraphNodeSnapshot material) =>
        (ProceduralResourceSchema.EffectiveBlocks(material).InputPorts ?? []).Select(port => port.Id).Where(port => ProceduralResourceSchema.TextureSlot(port) is not null);

    private static IEnumerable<GraphNodeSnapshot> ScopeNodes(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.Kind.Value == WorldFieldTable.FluidRowKind) continue; // the Field of a fluid (#455): it has the fluid's id, and draws nothing
            yield return node;
            if (node.Kind != GraphNodeKind.SpawnableGroup && !GpuParticleEditorService.IsGpu(node.Kind) &&
                !CpuParticleSchema.HasChild(node.Kind) && node.ChildGraph is { } child)
                foreach (var nested in ScopeNodes(child)) yield return nested;
            // #155: a Ribbon renderer card draws in its container's scope (RibbonRendererSchema.Lift).
            else if (RibbonRendererSchema.IsContainer(node.Kind) && node.ChildGraph is { } cards)
                foreach (var card in cards.Nodes.Where(item => RibbonRendererSchema.Is(item.Kind))) yield return card;
        }
    }

    public static IReadOnlyList<GpuDrawTextureTarget> DrawTextureTargets(GraphSnapshot graph)
    {
        var targets = new List<GpuDrawTextureTarget>();
        foreach (var node in ScopeNodes(graph))
        {
            var definition = GraphNodeDefinition.All.FirstOrDefault(item => item.Kind == node.Kind);
            if (definition?.TypeName == "ProceduralMaterial")
                targets.AddRange(MaterialTextures(node).Select(port => new GpuDrawTextureTarget(node.Id, node.Name, port, "Texture " + ProceduralResourceSchema.TextureSlot(port))));
            // Render nodes, and Engine Materials feeding a Direct Draw / particle renderer's Material pin.
            if (definition is null || !(RenderProgramBindings.IsRenderNode(node.Kind) || definition.TypeName == "EngineMaterial")) continue;
            if (RibbonRendererSchema.Is(definition.Kind))
                targets.Add(new(node.Id, node.Name, "assetPath", ""));
            foreach (var parameter in RenderNodeSchema.Read(definition, node.Parameters).Where(parameter => parameter.Kind == "texture"))
                targets.Add(new(node.Id, node.Name, parameter.Id, parameter.Name));
        }
        return targets;
    }

    private static IReadOnlyList<GpuContainerDiagnostic> ValidateGeneratedResources(GraphSnapshot graph,
        IReadOnlyList<GpuAncestorFluid>? ancestors = null)
    {
        var nodes = Containers(graph).ToArray();
        var own = nodes.ToDictionary(node => node.Id, GpuParticleEditorService.ReadState);
        // Providers: this scope's fluids, then its ancestors' (a child sees its ancestors, never siblings or children).
        var states = new Dictionary<Guid, GpuEditorState>(own);
        foreach (var ancestor in ancestors ?? [])
            states.TryAdd(ancestor.Node.Id, GpuParticleEditorService.ReadState(ancestor.Node));
        var errors = new List<GpuContainerDiagnostic>();
        foreach (var (id, state) in own.Where(pair => !pair.Value.IsFluid))
        {
        foreach (var (resourceId, reference) in state.GeneratedResources ?? [])
        {
            var resource = state.Program.Resources.SingleOrDefault(item => item.Id == resourceId);
            if (resource is null || resource.Kind != ResourceKind.Texture2D || state.ResourceAssetPaths.ContainsKey(resourceId))
                errors.Add(new(id, new("GeneratedResourceBinding", $"'{resourceId}' requires one generated Texture2D binding, separate from engine assets.")));
            else if (!states.TryGetValue(reference.ProducerNodeId, out var producer) || producer.Fluid2D is not { } settings)
                errors.Add(new(id, new("GeneratedResourceProducer", $"Producer '{reference.ProducerNodeId}' is not an active fluid in this scope or an ancestor scope.")));
            else if (!((reference.OutputId is "DyeOutput" or "FieldOutput" or "ColorOutput") && resource.Kind == ResourceKind.Texture2D))
                errors.Add(new(id, new("GeneratedResourceOutput", $"Unsupported generated output '{reference.OutputId}'.")));
            else if (resource.Width != 0 && (resource.Width != settings.Width || resource.Height != settings.Height))
                errors.Add(new(id, new("GeneratedResourceDimensions", $"'{resourceId}' dimensions do not match the generated output.")));
        }
        }
        return errors;
    }
    public static IReadOnlyList<GpuProgramDelivery> Create(GraphSnapshot graph, long programSequence)
    {
        graph = GpuKernelGroups.Expand(graph);
        if (Containers(graph).Any(n => ParticleEmission.Stage(n.ChildGraph) is not null && !ParticleEmission.TryStaticDefaults(n.ChildGraph, out _, out _)))
            throw new InvalidDataException("Emission graphs require whole-effect package delivery; shader-only export cannot execute the host emission graph.");
        if (GroupBoundaryLowering.Lower(graph).Connections.Any(edge =>
                edge.TargetPortId == "emitterPosition" && Containers(graph).Any(node => node.Id == edge.TargetNodeId)))
            throw new InvalidDataException("GPU Emitter Position is not supported. Connect an Emitter Matrix instead.");
        if (GroupBoundaryLowering.Lower(graph).Connections.Any(edge =>
                edge.TargetPortId == "spawnRate" && Containers(graph).Any(node => node.Id == edge.TargetNodeId)))
            throw new InvalidDataException("A connected GPU spawn rate requires whole-effect package delivery.");
        return Containers(graph).Select(node =>
        {
            var state = StateForDelivery(graph, node, hostEmission: false);
            if (state.IsFluid)
            {
                throw new InvalidDataException("Fluids require the executable effect-package transport, not particle source delivery.");
            }
            if (state.GeneratedResources is { Count: > 0 })
                throw new InvalidDataException("Generated resources require whole-effect package delivery.");
            if (state.Program.Constraints is { Count: > 0 })
                throw new InvalidDataException($"The Constraints of '{node.Name}' need whole-effect package delivery: their links are topologies of the effect.");
            var compiled = GpuParticleEditorService.Compile(state);
            RequireBudget(node.Id, compiled);
            var flat = GroupBoundaryLowering.Lower(graph);
            var flatNodes = flat.Nodes.ToDictionary(item => item.Id);
            var flatIncoming = flat.Connections.ToLookup(edge => edge.TargetNodeId);
            return CreateDelivery(node.Id, node.ChildGraph, state, compiled, programSequence,
                (child, renderer) => RendererPins(node, child, renderer, flatNodes, flatIncoming,
                    new Dictionary<Guid, IReadOnlyList<Guid>>(), null));
        }).ToArray();
    }

    public static byte[] CreateExecutablePayload(GraphSnapshot graph, long programSequence = 0,
        IRenderResourceBindingContext? resources = null, GpuAncestorContext? ancestors = null, string? group = null) =>
        CreateExecutablePayloadCore(graph, programSequence, resources, ancestors, group);

    private static byte[] CreateExecutablePayloadCore(GraphSnapshot graph, long programSequence,
        IRenderResourceBindingContext? resources, GpuAncestorContext? context, string? group)
    {
        var ancestors = context?.Fluids;
        var containers = Containers(graph).ToArray();
        if (containers.Length > MaximumProgramsPerScope)
            throw new InvalidDataException($"A GPU program scope supports at most {MaximumProgramsPerScope} programs." + LimitRegistry.Cite("gpu-programs-per-scope"));

        var flat = GroupBoundaryLowering.Lower(graph);
        var flatNodes = flat.Nodes.ToDictionary(n => n.Id);
        var flatIncoming = flat.Connections.ToLookup(e => e.TargetNodeId);
        if (containers.Any(node => flatIncoming[node.Id].Any(edge => edge.TargetPortId == "emitterPosition")))
            throw new InvalidDataException("GPU Emitter Position is not supported. Connect an Emitter Matrix instead.");
        foreach (var node in containers.Where(node => flatIncoming[node.Id].Any(edge => edge.TargetPortId == "spawnRate")))
            if (GpuParticleEditorService.ReadState(node).IsFluid)
                throw new InvalidDataException("GPU spawn rate cannot drive a fluid simulation.");
        var emptyScopes = new Dictionary<Guid, IReadOnlyList<Guid>>();

        var states = containers
            .Select(node => (Node: node, State: StateForDelivery(graph, node))).ToArray();
        // W6-2: Ribbon renderers of GPU particles, by system. Lower put each next to its system.
        var topologyDraws = ScopeNodes(graph).Where(RibbonRendererCompiler.IsGpuTopology)
            .GroupBy(draw => TopologyLayer.ParticleRoute.Decode(draw)!.System).ToDictionary(group => group.Key, group => group.ToArray());
        foreach (var system in topologyDraws.Keys)
            if (!states.Any(item => item.Node.Id == system && !item.State.IsFluid))
                throw new InvalidDataException($"Ribbon renderer '{topologyDraws[system][0].Name}' draws GPU particles of a system that is not in this scope.");
        // #452: compiled here, because the budget counts what they need for every built point.
        // #225: the material's lanes first, as the render configuration makes them alone (ParticleMaterialRenderCompilation.ApplyRibbons).
        var ribbonValues = states.SelectMany(item => (topologyDraws.GetValueOrDefault(item.Node.Id) ?? []).Select(draw =>
            (draw.Id, Values: ParticleMaterialRenderCompilation.RibbonValues(draw, RibbonMaterialSource(draw, flatNodes, flatIncoming), item.State.Program))))
            .ToDictionary(item => item.Id, item => item.Values);
        var ribbonGraphs = topologyDraws.Values.SelectMany(draws => draws).ToDictionary(draw => draw.Id, draw => RibbonRendererCompiler.CompileGpuRenderGraph(draw, ribbonValues[draw.Id]));
        ulong ownedBytes = 0;
        var interpolated = new List<InterpolatedRibbon>();
        foreach (var item in states)
        {
            if (item.State.Fluid2D is { } fluid)
                ownedBytes += (ulong)fluid.Width * fluid.Height * 144;
            else if (item.State.Fluid3D is { } volume)
                ownedBytes += Fluid3DCompiler.OwnedBytes(volume) + GpuPointSetSources.SprayBytes(item.Node, volume) +
                    (GpuFieldReadback.Tags(item.Node).Count != 0 ? GpuFieldReadback.OwnedBytes : 0);
            else
            {
                var compiled = GpuParticleEditorService.Compile(item.State);
                var registerWords = compiled.RegisterKernels.Select(kernel => kernel.RegisterWords).DefaultIfEmpty().Max();
                ownedBytes += compiled.ParticleBufferBytes + (ulong)compiled.Capacity * registerWords * 4 +
                    (ulong)compiled.RegisterKernels.Sum(kernel => (long)kernel.SerializeLittleEndian().Length);
                foreach (var draw in topologyDraws.GetValueOrDefault(item.Node.Id) ?? [])
                {
                    var route = TopologyLayer.ParticleRoute.Decode(draw)!;
                    var bytes = GpuTopologyBytes(route, compiled.Capacity, ribbonValues[draw.Id].Rows) + RibbonRenderBytes(route, compiled.Capacity, ribbonGraphs[draw.Id]);
                    ownedBytes += bytes;
                    if (route.InterpolateNode is { } name)
                        interpolated.Add(new(name, draw.Name, GpuPointSetSources.TopologyPointCapacity(route, (int)compiled.Capacity), bytes));
                }
                if (GpuFieldReadback.Tags(item.Node).Count != 0) ownedBytes += GpuFieldReadback.OwnedBytes;
                ownedBytes += GpuParticleFieldBinding.OwnedBytes(item.Node);
                ownedBytes += GpuPointSetSources.OwnedBytes(item.Node, compiled.Capacity);
                ownedBytes += GpuConstraintLinks.OwnedBytes(item.Node, compiled.Capacity);
            }
        }
        // Core counts the bytes of a scope for the game and for the export (GpuMemoryCheck). This sum has what Core's does not count yet: the buffers
        // of the neighbour rules and of custom rules, the Render Graph of a ribbon, the links of Constraints, the read-backs. When Core counts them, it goes.
        if (ownedBytes > (ulong)Native.GpuScopeMemory.LimitMiB * 1024 * 1024)
        {
            var refused = new Native.GpuMemoryException(new("", group, ownedBytes), LargestInterpolated(interpolated));
            throw new InvalidDataException(refused.Message, refused); // the export adds the effect's name (EnginePackageExport)
        }
        var generatedErrors = ValidateGeneratedResources(graph, ancestors);
        if (generatedErrors.Count != 0)
            throw new GpuValidationException(generatedErrors.Select(error => error.Diagnostic));
        var drawBindings = GeneratedDrawBindings(graph, out IReadOnlySet<Guid> shown);
        var generatedBindings = states.Any(item => !item.State.IsFluid && item.State.GeneratedResources is { Count: > 0 });
        var consumers = states.Where(item => !item.State.IsFluid)
            .SelectMany(item => (item.State.GeneratedResources ?? []).Where(pair => (pair.Value.OutputId is "DyeOutput" or "ColorOutput") &&
                item.State.Program.Flow.Any(flow => flow.Kind == FlowKind.RenderSprite && flow.Resource == pair.Key)).Select(pair => pair.Value))
            .Select(reference => reference.ProducerNodeId).ToHashSet();
        consumers.UnionWith(shown);
        var fluids = states.Where(item => item.State.Fluid2D is not null).Select(item =>
        {
            if (GpuParticleEditorService.Diagnostics(item.State) is { Count: > 0 } errors)
            {
                throw new GpuValidationException(errors);
            }
            var renderer = item.State.FluidRenderer ?? new(Fluid2DPresets.RendererMaterial(item.State.Fluid2D!.Model), 1);
            var push = Push(item.Node);
            return new GpuFluidProgram(item.Node.Id, item.State.Fluid2D!, new GpuFluidRenderer(renderer.Material, renderer.SizeScale))
            {
                AutomaticPlane = item.State.FluidAutomaticPlane ?? (consumers.Contains(item.Node.Id) ? false : null),
                PushedBy = push.PushedBy < 0 ? null : push.PushedBy, StepOrder = push.StepOrder, InLoop = push.InLoop,
                FieldGrid = GpuFluidField.For(GpuFieldReadback.Tags(item.Node), item.State.Fluid2D!),
                Texture = FlowMapFluid.Is(item.State) ? FlowMapTexture(item.Node, item.State) : null
            };
        }).ToArray();
        var volumes = states.Where(item => item.State.Fluid3D is not null).Select(item =>
        {
            if (GpuParticleEditorService.Diagnostics(item.State) is { Count: > 0 } errors) throw new GpuValidationException(errors);
            var settings = item.State.Fluid3D!;
            var push = Push(item.Node);
            var tags = GpuFieldReadback.Tags(item.Node);
            return new GpuFluid3DProgram(item.Node.Id, settings)
            {
                PushedBy = push.PushedBy < 0 ? null : push.PushedBy, StepOrder = push.StepOrder, InLoop = push.InLoop,
                FieldSource = tags.Count == 0 ? null : new GpuFieldSource(tags, GpuFieldReadback.Cell(item.Node), GpuFieldReadback.Slots),
                FieldGrid = GpuFluidField.For(tags, settings),
                SurfaceEvents = GpuPointSetSources.DeliverSpray(item.Node, settings)
            };
        }).ToArray();
        var programs = states.Where(item => !item.State.IsFluid).Select(item =>
        {
            var node = item.Node;
            var state = item.State;
            var compiled = GpuParticleEditorService.Compile(state);
            RequireBudget(node.Id, compiled);
            foreach (var resource in compiled.Resources)
                if (resource.Kind != ResourceKind.SceneDepth && state.GeneratedResources?.ContainsKey(resource.Id) != true &&
                    (!state.ResourceAssetPaths.TryGetValue(resource.Id, out var assetPath) || string.IsNullOrWhiteSpace(assetPath)))
                    throw new InvalidDataException(
                        $"GPU resource '{resource.Id}' on node '{node.Id:D}' has no engine asset reference.");

            var delivery = CreateDelivery(node.Id, node.ChildGraph, state, compiled, programSequence,
                (child, renderer) => RendererPins(node, child, renderer, flatNodes, flatIncoming, emptyScopes, resources),
                resources);
            if (topologyDraws.TryGetValue(node.Id, out var draws))
            {
                if (draws.Length > 8) throw new InvalidDataException($"GPU node '{node.Id:D}' supports at most 8 Ribbon renderers of its particles." + LimitRegistry.Cite("gpu-ribbon-draws"));
                var sizeScale = state.Program.Flow.Where(flow => flow.Kind == FlowKind.RenderSprite)
                    .Select(flow => state.RendererSettings.GetValueOrDefault(flow.Id)?.SizeScale).FirstOrDefault(scale => scale is not null)
                    ?? new GpuRendererSettings().SizeScale;
                delivery = delivery with
                {
                    TopologyDraws = draws.Select(draw => WithRibbonMaterial(
                        RibbonRendererCompiler.CreateGpuTopologyDraw(draw, flatIncoming, resources, sizeScale, ribbonGraphs[draw.Id]),
                        draw, flatNodes, flatIncoming, resources, ribbonValues[draw.Id])).ToArray()
                };
            }
            if (GpuFieldReadback.Tags(node) is { Count: > 0 } fieldTags)
            {
                delivery = delivery with { FieldSource = new GpuFieldSource(fieldTags, GpuFieldReadback.Cell(node), GpuFieldReadback.Slots) };
            }
            if (GpuParticleFieldBinding.Resolve(node, compiled) is { Count: > 0 } particleFields)
                delivery = delivery with { ParticleFields = particleFields };
            if (GpuConstraintLinks.Deliver(node, delivery.TopologyDraws) is { } linkDraws)
                delivery = delivery with { TopologyDraws = linkDraws };
            if (GpuPointSetSources.Deliver(node, delivery.TopologyDraws, compiled.Capacity, compiled.EventNames) is { } published)
            {
                delivery = delivery with { TopologyDraws = published.Draws, PointSetPublishes = published.Publishes };
                // #175: the packets record deaths and Emit Events only when an Event Points set reads this system.
                if (published.Publishes.Any(publish => (publish.Events & 3) != 0)) // broken links come from the Constraint
                    delivery = delivery with
                    {
                        RegisterKernels = compiled.RegisterKernels.Select(k => GpuKernelPacket.Of(k, recordsEvents: true)).ToArray(),
                        Metadata = delivery.Metadata with { ContentHash = compiled.ContentHashWithEvents() }
                    };
            }
            if (GpuEventSpawnLowering.Read(node) is { } eventSpawn)
            {
                if (delivery.TopologyDraws?.Any(draw => draw.Surface is not null) == true)
                    throw new InvalidDataException($"GPU particle '{node.Name}': Surface Edges counts the particles as they are born, and with a spawn from Event Points only the GPU knows how many there are. Use a Burst or a rate.");
                if (delivery.Metadata.Constraints is { Count: > 0 })
                    throw new InvalidDataException($"GPU particles '{node.Name}' spawn children per GPU event and have Constraints: constraints count births on the host, which never sees these children. Use one or the other.");
                delivery = delivery with { EventSpawn = new GpuEventSpawnDelivery(eventSpawn.Set, eventSpawn.PerEvent) };
            }
            if (flatIncoming[node.Id].Any(edge => edge.TargetPortId == "spawnRate"))
                delivery = delivery with
                {
                    Metadata = delivery.Metadata with
                    {
                        DynamicSpawnRate = true
                    }
                };
            return new GpuExecutableProgram(node.Id, delivery);
        }).ToArray();
        return JsonSerializer.SerializeToUtf8Bytes(new GpuExecutablePayload(FormatVersions.GpuExecutablePayload, programs)
        {
            FluidPrograms = fluids.Length == 0 ? null : fluids,
            Fluid3DPrograms = volumes.Length == 0 ? null : volumes,
            GeneratedDrawBindings = drawBindings.Count == 0 ? null : drawBindings,
            AncestorProducers = AncestorProducers(states.Select(item => item.State), ancestors),
            ParentScopes = AncestorProducers(states.Select(item => item.State), ancestors) is null ? null : context!.ParentScopes
        }, PayloadJson);
    }

    // Only the ancestor fluids some program of this scope actually reads.
    private static IReadOnlyList<GpuAncestorProducer>? AncestorProducers(IEnumerable<GpuEditorState> states, IReadOnlyList<GpuAncestorFluid>? ancestors)
    {
        if (ancestors is not { Count: > 0 }) return null;
        var read = states.Where(state => !state.IsFluid).SelectMany(state =>
            (state.GeneratedResources ?? []).Values.Select(reference => reference.ProducerNodeId)).ToHashSet();
        var result = ancestors.Where(item => read.Contains(item.Node.Id))
            .Select(item => new GpuAncestorProducer(item.Node.Id, item.ContainerId,
                GpuParticleEditorService.IsFluid3D(item.Node.Kind) ? "Fluid3D" : "Fluid2D")).ToArray();
        return result.Length == 0 ? null : result;
    }

    // History (trail: 3 float4 per point; neighbour rules: 18 float4 per slot), meta, points (3 float4
    // each), segments and counters (neighbour rules: 16 + one per slot). With Interpolate (#409) a second set of points,
    // segments and counters and one word per built point. valueRows (#225): a float4 each behind every point and trail point. The engines allocate the same.
    internal static ulong GpuTopologyBytes(TopologyLayer.ParticleRoute route, uint capacity, int valueRows = 0)
    {
        var point = 48UL + 16UL * (ulong)valueRows;
        if (route.GpuProgram is { } custom)
        {
            // Register words (#225, 4 bytes each) and the output row per slot, the ranks (2 per slot + count), 2 points and 1 segment per slot.
            var registerWords = custom.Packet.Length == 0 ? 0UL : (ulong)RegisterWords(custom.Packet);
            return capacity * (registerWords * 4 + (ulong)custom.Stride * 4 + 8 + 2 * point + 4) + 4 + 32 + 16 + Interpolated(2UL * capacity);
        }
        var neighbours = route.Rule is "spatial" or "shortestPath" or "propagation";
        var points = route.Rule switch
        {
            "trail" => (ulong)capacity * (ulong)(route.TrailPoints + 1), "radial" or "shortestPath" => 2UL * capacity,
            "spatial" or "propagation" => 2UL * capacity * (ulong)route.MaxNeighbors, "surfaceEdges" => 6UL * capacity, _ => capacity
        };
        var history = route.Rule == "trail" ? (ulong)capacity * (ulong)route.TrailPoints * point + (ulong)capacity * 16
            : neighbours ? (ulong)capacity * 18 * 16 + (ulong)capacity * 16 : 16;
        var counters = neighbours ? (16UL + capacity) * 4 : 32;
        return history + points * point + points * 4 + counters + 32 + Interpolated(points);

        ulong Interpolated(ulong built) => route.Subdivisions > 1 ? built * (ulong)route.Subdivisions * (point + 4) + built * 4 + 32 : 0;
    }

    /// <summary>
    /// #452: what a ribbon's Render Graph needs for every point the ribbon may have, those of Interpolate too: its registers and
    /// its output row. The engines allocate the same (GpuTopologyRender).
    /// </summary>
    private static ulong RibbonRenderBytes(TopologyLayer.ParticleRoute route, uint capacity, GpuRenderProgram? graph) => graph is null ? 0
        : (ulong)GpuPointSetSources.TopologyPointCapacity(route, (int)capacity) * (RegisterWords(graph.Base64) + (ulong)graph.Stride) * 4;

    /// <summary>A ribbon with an Interpolate node (#452): the node, the renderer, the most points and all the ribbon's GPU memory.</summary>
    private sealed record InterpolatedRibbon(string Node, string Renderer, int Points, ulong Bytes);

    // Which Interpolate brings the most: the budget's message names it. Empty without one.
    private static string LargestInterpolated(IReadOnlyList<InterpolatedRibbon> ribbons) => ribbons.MaxBy(ribbon => ribbon.Bytes) is not { } most ? ""
        : string.Create(System.Globalization.CultureInfo.InvariantCulture, $" The Interpolate node '{most.Node}' gives Ribbon renderer '{most.Renderer}' up to {most.Points:N0} points; the ribbon needs {most.Bytes / (1024.0 * 1024):0.#} MiB. Lower the Pieces per link, the Trail points or the Capacity, or make the Render Graph smaller.");

    // The register count of an LGPK packet (header word 4).
    private static uint RegisterWords(string base64) => BitConverter.ToUInt32(Convert.FromBase64String(base64), 16);

    private static void RequireBudget(Guid nodeId, CompiledGpuProgram program)
    {
        var diagnostics = GpuProgramBudget.Check(program);
        if (diagnostics.Count != 0)
        {
            throw new InvalidDataException($"GPU node '{nodeId:D}': " +
                string.Join(" ", diagnostics.Select(diagnostic => diagnostic.Message)));
        }
    }

    private sealed record GpuDrawMaterialData(object[] Materials, object[] Textures, object[] Inputs);

    // What a GPU Ribbon Renderer has on its Material pin.
    private static GraphNodeSnapshot? RibbonMaterialSource(GraphNodeSnapshot card, IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes,
        ILookup<Guid, GraphConnectionSnapshot> incoming) =>
        incoming[card.Id].SingleOrDefault(item => item.TargetPortId == RendererInputs.MaterialPort) is { } edge ? nodes.GetValueOrDefault(edge.SourceNodeId) : null;

    /// <summary>
    /// #181: a GPU Ribbon Renderer's Material pin (lifted onto the card's material port): nothing (the fixed strip shader),
    /// one Engine Material or a Procedural Material.
    /// </summary>
    private static GpuTopologyDraw WithRibbonMaterial(GpuTopologyDraw draw, GraphNodeSnapshot card,
        IReadOnlyDictionary<Guid, GraphNodeSnapshot> flatNodes, ILookup<Guid, GraphConnectionSnapshot> flatIncoming,
        IRenderResourceBindingContext? resources, GpuRibbonValues values)
    {
        if (values.Lanes.Count != 0) draw = draw with { PointValues = values.Lanes };
        if (RibbonMaterialSource(card, flatNodes, flatIncoming) is not { } source) return draw;
        if (ProceduralResourceSchema.Name(source.Kind) == "ProceduralMaterial")
            return draw with { ExposureCompensation = 0, Material = SpriteMaterial.Procedural, ProceduralMaterial = ParticleMaterialRenderCompilation.RibbonMaterial(card, source, values.Links) };
        if (GraphNodeDefinition.Find(source.Kind)?.TypeName != "EngineMaterial")
            throw new InvalidDataException($"GPU Ribbon Renderer '{card.Name}': its Material pin takes an Engine or a Procedural Material.");
        var material = ReadMaterialBindings(source, resources, flatNodes, flatIncoming);
        if (material is null || material.Materials.Length != 1)
            throw new InvalidDataException($"GPU Ribbon Renderer '{card.Name}' draws one surface: its Engine Material needs exactly one material.");
        return draw with
        {
            ExposureCompensation = 0, Material = SpriteMaterial.Engine, Materials = material.Materials,
            Textures = material.Textures.Length > 0 ? material.Textures : null,
            Inputs = material.Inputs.Length > 0 ? material.Inputs : null
        };
    }

    // A GPU model's Material pin (an Engine Material) replaces the model's own slots and textures and adds its
    // inputs, graph-driven ones included, as a CPU model's does: every engine reads one model payload.
    private static object WithMaterialPin(object model, GpuDrawMaterialData? pin)
    {
        if (pin is null || pin.Materials.Length == 0) return model;
        var node = JsonSerializer.SerializeToNode(model)!.AsObject();
        node["materials"] = JsonSerializer.SerializeToNode(pin.Materials);
        node["textures"] = JsonSerializer.SerializeToNode(pin.Textures);
        var inputs = node["inputs"]!.AsArray();
        foreach (var input in inputs.Where(input => input?["materialParameter"] is not null).ToArray()) inputs.Remove(input);
        foreach (var input in pin.Inputs) inputs.Add(JsonSerializer.SerializeToNode(input));
        return node;
    }

    private static GpuDrawMaterialData? ReadMaterialBindings(GraphNodeSnapshot node, IRenderResourceBindingContext? resources,
        IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes, ILookup<Guid, GraphConnectionSnapshot> incoming)
    {
        var baseDef = GraphNodeDefinition.All.SingleOrDefault(d => d.Kind == node.Kind);
        if (baseDef is null) return null;
        var def = RenderNodeSchema.Effective(baseDef, node.Parameters);
        var entries = RenderNodeSchema.Read(def, node.Parameters);
        var slots = RenderNodeSchema.ReadMaterials(def, node.Parameters);
        var scope = resources?.GetInstancePath(node.Id, Array.Empty<Guid>()) ?? Array.Empty<Guid>();
        var materials = slots
            .Where(slot => !string.IsNullOrEmpty(slot.Path) ||
                resources?.HasResourceUse(node.Id, $"material:{slot.Slot}", scope) == true)
            .Select(slot => (object)new
            {
                slot = slot.Slot,
                path = resources?.ResolvePath(node.Id, $"material:{slot.Slot}", "material", slot.Path, scope) ?? slot.Path
            }).ToArray();
        var textures = entries.Where(entry => entry.Kind == "texture")
            .Select(entry =>
            {
                var raw = node.Parameters?.FirstOrDefault(p => p.Id == entry.Id)?.Value.GetString()
                    ?? def.Parameters.Single(p => p.Id == entry.Id).DefaultValue.GetString() ?? "";
                return (object)new
                {
                    name = entry.Name,
                    slot = entry.Slot,
                    path = resources?.ResolvePath(node.Id, "texture:" + entry.Id, "texture", raw, scope) ?? raw,
                    association = RenderNodeSchema.MaterialAssociation(entry),
                    index = entry.Index
                };
            }).ToArray();
        var inputs = entries.Where(entry => entry.Kind != "texture")
            .Select(entry =>
            {
                var declared = def.Parameters.Single(p => p.Id == entry.Id);
                var val = node.Parameters?.FirstOrDefault(p => p.Id == entry.Id)?.Value ?? declared.DefaultValue;
                var defaults = entry.Kind == "scalar"
                    ? new[] { val.GetDouble() }
                    : val.EnumerateArray().Select(v => v.GetDouble()).ToArray();
                var edge = incoming[node.Id].SingleOrDefault(e => e.TargetPortId == entry.Id);
                var component = 0;
                if (edge is not null && GraphNodeDefinition.Find(nodes[edge.SourceNodeId].Kind) is { } sourceDefinition &&
                    sourceDefinition.TypeName.StartsWith("BreakVector", StringComparison.Ordinal))
                {
                    component = sourceDefinition.OutputPorts!.ToList().FindIndex(p => p.Id == edge.SourcePortId);
                    if (component < 0) throw new InvalidDataException("Invalid engine material source component.");
                }
                return (object)new
                {
                    id = entry.Id,
                    width = defaults.Length,
                    sourceNodeId = edge is null ? (Guid?)null : edge.SourceNodeId,
                    sourceComponent = component,
                    defaults,
                    materialParameter = new
                    {
                        name = entry.Name,
                        kind = entry.Kind,
                        slot = entry.Slot,
                        association = RenderNodeSchema.MaterialAssociation(entry),
                        index = entry.Index
                    }
                };
            }).ToArray();
        return materials.Length == 0 && textures.Length == 0 && inputs.Length == 0
            ? null
            : new GpuDrawMaterialData(materials, textures, inputs);
    }

    // W7c: the Scene Depth slot is bound to the engine's captured depth ("builtin:sceneDepth").
    private static Dictionary<string, string> SceneDepthAssetPaths(GpuEditorState state, CompiledGpuProgram compiled)
    {
        var paths = new Dictionary<string, string>(state.ResourceAssetPaths);
        if (compiled.Resources.Any(resource => resource.Kind == ResourceKind.SceneDepth)) paths[GpuSceneDepth.SlotId] = "builtin:sceneDepth";
        return paths;
    }

    /// <summary>
    /// #181: what a GPU renderer's own pins carry: its Material pin (a Procedural Material, or an Engine Material's
    /// slots, textures and inputs) and, for a Model renderer, its Model pin (an Engine Model beside the GPU Particle).
    /// </summary>
    private sealed record GpuRendererPinData(Guid? ProceduralMaterial, GpuDrawMaterialData? Engine, GraphNodeSnapshot? EngineModel,
        Guid? ProceduralModel, IRenderResourceBindingContext? Resources, ILookup<Guid, GraphConnectionSnapshot> Incoming, ProceduralRecipe? Recipe)
    {
        /// <summary>The Engine Material names a slot other than 0.</summary>
        public bool OtherSlots { get; init; }
        /// <summary>#351 The Vertex Animation on the Model pin.</summary>
        public GraphNodeSnapshot? Animation { get; init; }
    }

    private static GpuRendererPinData RendererPins(GraphNodeSnapshot gpu, GraphSnapshot child, GraphNodeSnapshot renderer,
        IReadOnlyDictionary<Guid, GraphNodeSnapshot> flatNodes, ILookup<Guid, GraphConnectionSnapshot> flatIncoming,
        IReadOnlyDictionary<Guid, IReadOnlyList<Guid>> scopes, IRenderResourceBindingContext? resources)
    {
        GraphNodeSnapshot? Source(string? pin) => pin is not null &&
            flatIncoming[gpu.Id].SingleOrDefault(edge => edge.TargetPortId == pin) is { } edge &&
            flatNodes.TryGetValue(edge.SourceNodeId, out var source) ? source : null;
        var materialPin = RendererInputs.OuterPin(child, renderer.Id, RendererInputs.MaterialPort);
        var modelPin = RendererInputs.OuterPin(child, renderer.Id, RendererInputs.ModelPort);
        var material = Source(materialPin);
        var model = Source(modelPin);
        var procedural = materialPin is null ? null : ProceduralProgramBindings.Source(gpu, materialPin, "ProceduralMaterial", flatNodes, flatIncoming, scopes);
        return new(
            procedural,
            material is not null && GraphNodeDefinition.Find(material.Kind)?.TypeName == "EngineMaterial"
                ? ReadMaterialBindings(material, resources, flatNodes, flatIncoming) : null,
            model is not null && GraphNodeDefinition.Find(model.Kind)?.TypeName == "EngineModel" ? model : null,
            modelPin is null ? null : ProceduralProgramBindings.Source(gpu, modelPin, "ProceduralModel", flatNodes, flatIncoming, scopes),
            resources, flatIncoming, procedural is { } source && flatNodes.TryGetValue(source, out var recipe)
                ? ProceduralResourceSchema.ReadEffective(recipe) : null)
        {
            OtherSlots = material is not null && ParticleModelPayload.NamesOtherSlots(material),
            Animation = model is not null && VertexAnimationPins.Is(model.Kind) ? model : null
        };
    }

    private static GpuProgramDelivery CreateDelivery(Guid nodeId, GraphSnapshot? child, GpuEditorState state,
        CompiledGpuProgram compiled, long programSequence,
        Func<GraphSnapshot, GraphNodeSnapshot, GpuRendererPinData>? pins = null,
        IRenderResourceBindingContext? resources = null)
    {
        // A GPU Particle built in code (samples, tools) gets the default Render Graph for any sprite
        // step without a renderer node, exactly as the editor creates it.
        GpuRenderGraph.RejectProjectRenderers(child, nodeId);
        child = GpuRenderGraph.Synchronize(child, state, nodeId);
        var rendererBindings = state.Program.Flow.Where(f => f.Kind == FlowKind.RenderSprite).Select(f =>
        {
            var settings = state.RendererSettings.GetValueOrDefault(f.Id) ?? new GpuRendererSettings();
            // A Sprite renderer with sprite data plays it through its material; without it the quad shows the whole material.
            var sprite=settings.Renderer==GpuSpriteRenderer.Sprite
                ? ParticleSpriteAnimation.Compile(settings.SpriteAnimation,settings.SpriteComposition) : null;
            sprite?.ValidateGpuPrecision();
            // Every sprite renderer draws through its Render Graph; there is no camera-facing fallback.
            var renderer = GpuRenderGraph.Renderer(child, f.Id) ?? throw new InvalidDataException(
                $"GPU sprite step '{f.Id}' of node '{nodeId:D}' has no GPU Sprite Renderer with a Render Graph.");
            var pin = pins?.Invoke(child, renderer);
            var proceduralMaterial = pin?.ProceduralMaterial;
            var drawMaterials = pin?.Engine;
            var hasMaterials = drawMaterials?.Materials.Length > 0;
            var linkedMaterial = proceduralMaterial;
            if (proceduralMaterial is { } own && pin?.Recipe is { } recipe && settings.Renderer is GpuSpriteRenderer.Sprite or GpuSpriteRenderer.Model)
            {
                var pixels = ProceduralPixelCompilation.Compile(recipe); // a parameter that reaches no pixel needs no value
                var sources = ParticleMaterialBindings.GpuSources(state.Program);
                var links = ParticleMaterialBindings.GpuLinks(renderer.Name, pixels, ParticleMaterialBindings.Read(renderer.Parameters), sources);
                linkedMaterial = ParticleMaterialRenderCompilation.DrawnMaterial(nodeId, f.Id, own, pixels, links);
                // #337: a model passes the particle values its Procedural Material reads.
                if (settings.Renderer == GpuSpriteRenderer.Model)
                    renderer = ModelParticleValues.Prepare(renderer, pixels, links, sources).Renderer;
            }
            if (settings.Renderer == GpuSpriteRenderer.Model)
            {
                if (pin?.Animation is not null && drawMaterials is not null)
                    throw new InvalidDataException($"GPU Model Renderer '{renderer.Name}': an Engine Material cannot move a Vertex Animation yet. Connect a Procedural Material, or none.");
                renderer = VertexAnimationPins.Prepare(renderer, pin?.Animation);
            }
            var renderGraph = GpuRenderGraph.Compile(renderer, state);
            // #285 why this renderer depends on the camera (its Render Graph's view inputs, a View Depth / Distance sort).
            var materialParameters = MaterialParameterPins.Payload(renderer, renderGraph.Outputs.Select(output => (output.Id, output.Offset)),
                engineMaterial: proceduralMaterial is null && (drawMaterials is not null || pin?.EngineModel is not null)); // #300
            var viewBits = (uint)ViewDependenceRules.Of(renderGraph.Results, ParticleSort.Resolve(renderer));
            var target = RenderTargets.Resolve(renderer);
            var bounds = RendererBounds.Resolve(renderer, gpu: true);
            if (f.Resource is not null)
                throw new InvalidDataException($"GPU render step '{f.Id}' of node '{nodeId:D}' must not reference a texture; connect a material instead (sprite-materials.md).");
            if (settings.Renderer == GpuSpriteRenderer.Model)
            {
                // A model at each live particle, placed by the Render Graph. #181: a Procedural Model on its Model pin draws
                // with a Procedural Material, an Engine Material (#380) or white; an Engine Model with its own slots, an Engine Material's, or a
                // Procedural Material on every slot (#380).
                if (pin?.ProceduralModel is { } proceduralModel)
                {
                    if (drawMaterials is not null && pin.OtherSlots)
                        throw new InvalidDataException($"GPU Model Renderer '{renderer.Name}': a Procedural Model has one material slot (0), and its Engine Material names another one.");
                    return new GpuRendererBinding(f.Id, "builtin:model", proceduralMaterial is not null ? SpriteMaterial.Procedural : settings.Material,
                        settings.SizeScale, ProceduralMaterial: linkedMaterial, RenderGraph: renderGraph)
                    {
                        MaterialParameters = materialParameters,
                        Model = WithMaterialPin(ParticleModelPayload.Procedural(renderer.Id), drawMaterials),
                        ProceduralModel = proceduralModel,
                        AnimationOffset = pin.Animation is null ? null : renderGraph.Outputs.Single(output => output.Id == VertexAnimationPins.PinId).Offset,
                        Target = target,
                        ViewDependent = viewBits, // #285
                        Bounds = bounds,
                        SortMode = ParticleSort.Resolve(renderer),
                        SortMethod = ParticleSort.Method(renderer),
                        SortResolution = ParticleSort.Resolution(renderer)
                    };
                }
                var engineModel = pin?.EngineModel ?? throw new InvalidDataException(
                    $"GPU Model Renderer '{renderer.Name}' needs an Engine Model on its Model pin.");
                var scope = resources?.GetInstancePath(engineModel.Id, []) ?? [];
                return new GpuRendererBinding(f.Id, "builtin:model", proceduralMaterial is not null ? SpriteMaterial.Procedural : settings.Material,
                    settings.SizeScale, ProceduralMaterial: linkedMaterial, RenderGraph: renderGraph)
                {
                    MaterialParameters = materialParameters,
                    Model = WithMaterialPin(ParticleModelPayload.Create(engineModel, resources, scope, renderer.Id, pin.Incoming, ownMaterials: proceduralMaterial is null), drawMaterials),
                    Target = target,
                    ViewDependent = viewBits, // #285
                    Bounds = bounds,
                    SortMode = ParticleSort.Resolve(renderer),
                    SortMethod = ParticleSort.Method(renderer),
                    SortResolution = ParticleSort.Resolution(renderer)
                };
            }
            if (settings.Renderer == GpuSpriteRenderer.Metaball)
            {
                JsonElement? MetaballParam(string id) => renderer.Parameters?.FirstOrDefault(p => p.Id == id)?.Value;
                var isoLevel = MetaballParam("isoLevel") is { ValueKind: JsonValueKind.Number } iso ? iso.GetDouble() : 0.5;
                var voxelSize = MetaballParam("voxelSize") is { ValueKind: JsonValueKind.Number } vs ? vs.GetDouble() : 0.1;
                var maxGridResolution = MetaballParam("maxGridResolution") is { ValueKind: JsonValueKind.Number } mgr ? mgr.GetInt32() : 48;
                if (!double.IsFinite(isoLevel) || isoLevel <= 0 || isoLevel > 100 ||
                    !double.IsFinite(voxelSize) || voxelSize <= 0 || voxelSize > 100 ||
                    maxGridResolution < 8 || maxGridResolution > 96)
                {
                    throw new InvalidDataException($"GPU Metaball Renderer '{f.Id}' of node '{nodeId:D}' requires positive isoLevel/voxelSize and maxGridResolution in 8..96.");
                }
                if (ParticleMaterialBindings.Read(renderer.Parameters).Count > 0)
                    throw new InvalidDataException(CpuParticleCompilation.MetaballMaterialLinksUnsupported);
                if (pin?.Recipe is { } surface && ProceduralPixelCompilation.Compile(surface).Operations.FirstOrDefault(op => op.Kind == 38) is { } unread)
                    throw new InvalidDataException($"'{renderer.Name}': the material parameter '{unread.ParameterName}' has no value on a Metaball Renderer: its surface fuses many particles. Drive the surface through the Render Graph's Color output.");
                var metaballMat = proceduralMaterial is not null ? SpriteMaterial.Procedural
                    : drawMaterials is not null ? SpriteMaterial.Engine : "builtin:default-metaball";
                return new GpuRendererBinding(f.Id, "builtin:metaball", metaballMat, settings.SizeScale,
                    null, null, proceduralMaterial,
                    hasMaterials ? drawMaterials!.Materials : null,
                    drawMaterials?.Textures.Length > 0 ? drawMaterials.Textures : null,
                    drawMaterials?.Inputs.Length > 0 ? drawMaterials.Inputs : null,
                    renderGraph)
                {
                    Metaball = new GpuMetaballSettings(isoLevel, voxelSize, maxGridResolution),
                    Target = target,
                    ViewDependent = viewBits, // #285
                    Bounds = bounds
                };
            }
            if (settings.Renderer == GpuSpriteRenderer.Decal)
            {
                // #175 (#171 on the GPU): the Render Graph rows are read back and each engine places its own decals.
                var maxAngle = renderer.Parameters?.FirstOrDefault(p => p.Id == "maxAngle")?.Value is { ValueKind: JsonValueKind.Number } angle
                    ? angle.GetDouble() : DecalRenderer.DefaultMaxAngle;
                if (!double.IsFinite(maxAngle) || maxAngle <= 0 || maxAngle > 180)
                    throw new InvalidDataException($"Decal renderer '{renderer.Name}' needs a Max angle in (0, 180] degrees.");
                if (proceduralMaterial is not null)
                    throw new InvalidDataException(DecalRenderer.ProceduralMaterialUnsupported(renderer.Name));
                if (ParticleMaterialBindings.Read(renderer.Parameters).Count > 0)
                    throw new InvalidDataException(DecalRenderer.MaterialLinksUnsupported);
                if (target.Kind != "framebuffer")
                    throw new InvalidDataException($"Decal renderer '{renderer.Name}' draws into the scene only (no render target).");
                return new GpuRendererBinding(f.Id, "builtin:decal", drawMaterials is not null ? SpriteMaterial.Engine : "builtin:default-decal",
                    1, null, null, null,
                    hasMaterials ? drawMaterials!.Materials : null,
                    drawMaterials?.Textures.Length > 0 ? drawMaterials.Textures : null,
                    drawMaterials?.Inputs.Length > 0 ? drawMaterials.Inputs : null,
                    renderGraph)
                {
                    Decal = new GpuDecalSettings(maxAngle),
                    Target = target,
                    ViewDependent = viewBits, // #285
                    Bounds = bounds
                };
            }
            if (settings.Renderer == GpuSpriteRenderer.Light)
            {
                var (lightType, maxLights) = LightRenderer.Read(renderer);
                if (target.Kind != "framebuffer")
                    throw new InvalidDataException($"Light renderer '{renderer.Name}' draws into the scene only (no render target).");
                return new GpuRendererBinding(f.Id, "builtin:light", "builtin:light", 1, RenderGraph: renderGraph)
                {
                    Light = new GpuLightSettings(lightType, maxLights),
                    Target = target,
                    ViewDependent = viewBits, // #285
                    Bounds = bounds
                };
            }
            var material = proceduralMaterial is not null ? SpriteMaterial.Procedural
                : drawMaterials is not null ? SpriteMaterial.Engine : settings.Material;
            return new GpuRendererBinding(f.Id, "builtin:sprite", material, settings.SizeScale,
                sprite,
                null,
                linkedMaterial,
                hasMaterials ? drawMaterials!.Materials : null,
                drawMaterials?.Textures.Length > 0 ? drawMaterials.Textures : null,
                drawMaterials?.Inputs.Length > 0 ? drawMaterials.Inputs : null,
                renderGraph)
            {
                MaterialParameters = materialParameters,
                FrameBlend = sprite is not null && renderer.Parameters?.FirstOrDefault(p => p.Id == "frameBlend")?.Value.ValueKind == JsonValueKind.True,
                SoftParticles = SpriteSoftParticles.Resolve(renderer.Parameters, material, renderer.Name),
                Target = target,
                ViewDependent = viewBits, // #285
                Bounds = bounds,
                SortMode = ParticleSort.Resolve(renderer),
                SortMethod = ParticleSort.Method(renderer),
                SortResolution = ParticleSort.Resolution(renderer)
            };
        }).ToArray();
        if (rendererBindings.Length != state.Program.Flow.Count(f => f.Kind == FlowKind.RenderSprite) ||
            rendererBindings.Any(binding => !double.IsFinite(binding.SizeScale) || binding.SizeScale <= 0 ||
                binding.SizeScale > 10000 ||
                binding.Renderer == "builtin:sprite" && !SpriteMaterial.IsValid(binding.Material)))
            throw new InvalidDataException($"GPU renderer bindings for node '{nodeId:D}' are invalid.");
        // A sprite binding is a quad drawn with its material (default-sprite-alpha,
        // procedural-material or engine-material) and no texture resource; "builtin:model" carries its model.
        const int bindingsVersion = FormatVersions.GpuRendererBindings;
        return new GpuProgramDelivery(programSequence, nodeId,
            compiled.GetExportMetadata(),
            compiled.RegisterKernels.Select(k => GpuKernelPacket.Of(k)).ToArray(),
            SceneDepthAssetPaths(state, compiled), bindingsVersion, rendererBindings)
        {
            GeneratedResources = state.GeneratedResources is { Count: > 0 } ? state.GeneratedResources : null
        };
    }
}
