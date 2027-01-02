using System.Security.Cryptography;
using System.Buffers.Binary;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

public sealed record SpawnableInput(string PortId, Guid TemplateNodeId, string PortType, int Width, bool IsColor, bool IsLive = false);
public sealed record SpawnableOutput(string PortId, Guid TemplateNodeId, string PortType);
public sealed record SpawnableSignalPort(string PortId, Guid TemplateNodeId, Guid ProxyNodeId = default);
public sealed record SpawnableSignalRoute(Guid SourceContainerId, Guid SourceNodeId, Guid TargetNodeId);
public sealed record SpawnableLifecycle(Guid? OnStartNodeId, Guid? LifeNodeId, Guid? OwnerDestroyNodeId = null);
// SourceComponent: the source node's output port (#144: each Break Vector lane is its own port); the capture
// takes Width lanes from the start of that port's value.
public sealed record SpawnableRouteCapture(Guid TargetNodeId, int Width, Guid? SourceContainerId,
    Guid SourceNodeId, int SourceComponent);
public sealed record SpawnablePauseSource(Guid SourceNodeId, int SourceComponent);
public sealed record SpawnableDestroyRoute(Guid SourceContainerId, Guid TargetContainerId,
    IReadOnlyList<SpawnableRouteCapture> Captures, Guid? DelayNodeId = null);
public sealed record SpawnableTemplate(Guid ContainerId, Guid SignalTypeId, byte[] Bytecode,
    IReadOnlyList<SpawnableInput> Inputs, byte[] RenderConfiguration, IReadOnlyList<GraphNodeSnapshot> GpuContainers,
    SpawnableLifecycle? Lifecycle = null, IReadOnlyList<SpawnableOutput>? Outputs = null,
    IReadOnlyList<SpawnableRouteCapture>? LiveInputs = null,
    IReadOnlyList<SpawnableRouteCapture>? CapturedInputs = null,
    IReadOnlyList<SpawnableSignalPort>? SignalInputs = null,
    IReadOnlyList<SpawnableSignalPort>? SignalOutputs = null)
{
    public byte[] GpuPrograms { get; init; } = [];
    /// <summary>Not in the file: what the refusal of its graphics memory adds (GpuProgramDeliveryService.LargestInterpolate).</summary>
    [JsonIgnore] public string LargestInterpolate { get; init; } = "";
    public Guid? ParentContainerId { get; init; }
    /// <summary>#376: the name of the group or Effect node, for messages and statistics (header flag 16384).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public string Name { get; init; } = "";
    public byte[] CpuPrograms { get; init; } = [];
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool DynamicEmissionKeepAlive { get; init; }
    // #180: an Effect node's template ends naturally once idle, like an effect root with End automatically when idle.
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool EndWhenIdle { get; init; }
    /// <summary>#416: where the seeds of its instances come from (header flag 32); null: each its own, from the play.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public PackageGroupSeed? Seed { get; init; }
    // #369: how long an Effect node's GPU particles can outlive emission (header flag 2048); null: it has none, or this
    // is an ordinary Spawnable Group, whose Destroy (natural) does not wait for them.
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public PackageGpuLifetime? GpuLifetime { get; init; }
    /// <summary>#654: the longest Trail of its CPU particles in seconds (header flag 2048), which an instance is drawn on for after its end; 0: none.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public double TrailSeconds { get; init; }
    /// <summary>#369: On Destroy of the group's own graph: once, when nothing of the instance is left, before its Destroy (natural).</summary>
    public Guid? OnDestroyNodeId { get; init; }
    /// <summary>#377: a placed effect that has Fields, or tags a Field can collect: for them it is an effect of its own.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool OwnFields { get; init; }
    /// <summary>#377, only with OwnFields: it reads its owner, so its Fields stand at its node's Matrix of the start (otherwise at the world origin).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool FieldsAtMatrix { get; init; }
    // #262: the index in Inputs of row 0 of the instance's Instance Matrix (rows 0..3 follow), null without one.
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public int? InstanceMatrixInput { get; init; }
    /// <summary>#515: the Bool of the owner that holds the instances still, as SourceNodeId and SourceComponent (header flag 4194304); null: the pin is not wired.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public SpawnablePauseSource? PausedBy { get; init; }
    public bool UsesExtendedCaptureInputs => Inputs.Count > 4 || Inputs.Sum(input => input.Width) > 16;
}
/// <summary>#290: seconds the GPU particles of the root or of an Effect node can outlive the end of emission; Known is
/// false when some of them (or a fluid) have no known longest lifetime, so Seconds covers the others only (game-api.md
/// §6). FinishSeconds and FinishKnown: the same after Finish, where children of GPU events are no longer born.</summary>
public sealed record PackageGpuLifetime(double Seconds, bool Known, double FinishSeconds, bool FinishKnown)
{
    public static PackageGpuLifetime? Of(GraphSnapshot loweredScope, bool instance = false) => GpuRootLifetime.Of(loweredScope, instance: instance) is { } gpu
        ? new(gpu.Seconds, gpu.Unbounded.Count == 0, gpu.FinishSeconds, gpu.FinishKnown) : null;
}
/// <summary>#290: a port that is global (header flag 1024): the id game code uses, and the name, type (null: a Signal
/// without a value) and initial value the project's list had when the package was made. A Signal's value port is the next one.</summary>
public sealed record PackageGlobal(int Port, Guid Id, string Name, int? Type, IReadOnlyList<double> Initial)
{
    internal static IReadOnlyList<PackageGlobal> From(IReadOnlyList<GameIoPort> ports, IReadOnlyDictionary<Guid, GlobalGameIoCard> cards)
    {
        if (cards.Count == 0) return [];
        var globals = new List<PackageGlobal>();
        for (var index = 0; index < ports.Count; index++)
            if (!ports[index].IsSignalValue && cards.TryGetValue(ports[index].NodeId, out var card))
                globals.Add(new(index, card.EffectiveId, card.Name, card.Type, card.Initial));
        return globals.Count == cards.Count ? globals.AsReadOnly()
            : throw new InvalidDataException("A global card of the effect has no port in the program.");
    }
}
public sealed record SpawnableGroupPackage(byte[] ParentBytecode, IReadOnlyList<SpawnableTemplate> Templates)
{
    public const int FormatVersion = LiberaFx.Models.FormatVersions.SpawnablePackage;
    public int Version => FormatVersion;
    // #97: the engine id (EngineTargets) an exported package was made for; its asset references are that engine's.
    // Empty: not engine-specific (live preview, packages without engine assets). Runtimes refuse another engine's.
    public string TargetEngine { get; init; } = "";
    /// <summary>#391: a row is off at a Feature Level (header flag 2097152).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool UsesFeatureLevels { get; init; }

    /// <summary>The package for one engine: its id, the renderers that the project checks, and with rows that are off at a Feature Level
    /// the level of each renderer.</summary>
    public SpawnableGroupPackage For(string engine)
    {
        var package = WithRendererLevels(engine);
        return package with { TargetEngine = engine, RootRenderConfiguration = DrawLevelsLowering.AddCheckedRenderers(package.RootRenderConfiguration, engine) };
    }

    /// <summary>#391: the levels of an engine's renderers alone, for a preview: it plays in that engine and is not an export for it.</summary>
    public SpawnableGroupPackage WithRendererLevels(string engine) => !UsesFeatureLevels ? this
        : this with { RootRenderConfiguration = DrawLevelsLowering.AddRendererLevels(RootRenderConfiguration, engine) };
    // #141: the saved asset (.lfxproj) the package comes from (GraphSnapshot.AssetId); Empty when it has none. Games
    // key asset overrides ("tune while playing") by it.
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public Guid AssetId { get; init; }
    // #203: what the effect references, reads and publishes (dependency-graph.md §7; header flag 16 in the binary).
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public IReadOnlyList<PackageDependency> Dependencies { get; init; } = [];
    // #215: the Point Set library sources the CPU programs name by key (table kind 17): in the library block, a soft one
    // by key only (its .lfxpts file holds the content; #244: the package keeps its slot).
    [JsonIgnore]
    public IReadOnlyList<PointSetLibraryPayload> PointSetLibraries { get; init; } = [];
    public byte[] CpuPrograms { get; init; } = [];
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool DynamicEmissionKeepAlive { get; init; }
    public bool AutoDestroyWhenIdle { get; init; } = true;
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public double WarmupTime { get; init; }
    public int WarmupFps { get; init; } = WarmupSettings.DefaultFps;
    // #147: fixed-step simulation (header flag 2 in the binary); 0 = one step per advance.
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public int FixedStepRate { get; init; }
    public int FixedStepMaxSteps { get; init; } = FixedStepSettings.DefaultMaxSteps;
    // #416 (docs/design/game-seed.md): the effect's own seed (header flag 32), and where an engine takes another one from at
    // the start of a play (header flags 32768 and 65536).
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public uint Seed { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public SeedSource SeedSource { get; init; }
    /// <summary>Something in the effect asks the game's shared source: a play takes one seed from it (header flag 131072).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool TakesSharedSeed { get; init; }
    /// <summary>A system, a group or a Random node is Truly Random: a play takes one number from that source (header flag 1048576).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool TakesTrulyRandom { get; init; }
    /// <summary>#416: the CPU and GPU systems that do not follow the effect's seed, in the package's order.</summary>
    public IReadOnlyList<PackageSystemSeed> SystemSeeds { get; init; } = [];
    // #251: the static cost weight (header flag 128, thread-provider.md §6b): orders the effect on its first frames
    // in a parallel effect world, before measured time exists. 0 = none (not written).
    public ulong CostWeight { get; init; }
    // #290: how long GPU particles at the root can outlive emission (header flag 512); null: the root has none.
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public PackageGpuLifetime? RootGpuLifetime { get; init; }
    /// <summary>#654: as of a template, for the particles of the root (header flag 8388608).</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public double RootTrailSeconds { get; init; }
    // #369: the effect's own Life Time node (header flag 4096); null: it has none.
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public Guid? RootLifeNodeId { get; init; }
    public bool HasLiveInputs => Templates.Any(template => template.Inputs.Any(input => input.IsLive));
    public bool HasSignalPorts => Templates.Any(template =>
        template.SignalInputs is { Count: > 0 } || template.SignalOutputs is { Count: > 0 });
    public bool HasDeferredSignals { get; init; }
    public bool HasChildDeferredSignals { get; init; }
    public Guid? OnStartNodeId { get; init; }
    public Guid? OnDestroyNodeId { get; init; }
    public IReadOnlyList<SpawnableDestroyRoute> DestroyRoutes { get; init; } = [];
    public IReadOnlyList<SpawnableSignalRoute> SignalRoutes { get; init; } = [];
    // #369 R4: values from running instances up to their parents (header flag 8192), inner scopes first.
    public IReadOnlyList<SpawnableValueRoute> ValueRoutes { get; init; } = [];
    public IReadOnlyList<GameIoPort> GameIoPorts { get; init; } = [];
    // #290: which of the ports are global (header flag 1024), in port order. Output Signals with a value can share an id.
    public IReadOnlyList<PackageGlobal> GlobalGameIo { get; init; } = [];
    public byte[] RootRenderConfiguration { get; init; } = [];
    public IReadOnlyList<GraphNodeSnapshot> RootGpuContainers { get; init; } = [];
    public byte[] RootGpuPrograms { get; init; } = [];
    /// <summary>As of a template.</summary>
    [JsonIgnore] public string RootLargestInterpolate { get; init; } = "";
    public static readonly Guid SignalPassthroughTypeId = Guid.Parse("989fa5b5-485f-4e75-8542-9c5500000001");

    public static Guid SignalTypeId(Guid containerId, GraphSnapshot child)
    {
        var shape = string.Join(";", child.Nodes.Where(node => SpawnableGroupSchema.IsInput(node.Kind) ||
                SpawnableGroupSchema.IsSignalInput(node.Kind))
            .Select(node => $"{node.Id:D}:{node.PortType}"));
        var digest = SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.SpawnableGroup.Signal.v1:{containerId:D}:{shape}"));
        return new Guid(digest.AsSpan(0, 16), bigEndian: true);
    }

    public static Guid SignalInputTypeId(Guid containerId, Guid inputNodeId)
    {
        var digest = SHA256.HashData(Encoding.UTF8.GetBytes(
            $"LiberaFx.SpawnableGroup.SignalInput.v1:{containerId:D}:{inputNodeId:D}"));
        return new Guid(digest.AsSpan(0, 16), bigEndian: true);
    }

    public static Guid SignalInputProxyNodeId(Guid containerId, Guid inputNodeId)
    {
        var digest = SHA256.HashData(Encoding.UTF8.GetBytes(
            $"LiberaFx.SpawnableGroup.SignalInputProxy.v1:{containerId:D}:{inputNodeId:D}"));
        return new Guid(digest.AsSpan(0, 16), bigEndian: true);
    }

    public static SpawnableGroupPackage Compile(GraphSnapshot graph, bool includePreviewSignalKeys = false,
        IRenderResourceBindingContext? resourceContext = null, VfxCompileOptions? options = null)
    {
        var owners = new Dictionary<Guid, NodeContent.Owner>();
        try { return CompileCore(LiberaFx.Converter.Language.EffectForm.Of(graph), includePreviewSignalKeys, resourceContext, options, owners); } // #395: the same before and after it was saved
        catch (InvalidDataException error) when (NodeContent.Said(error, owners) is { } said) { throw said; }
    }

    private static void RefuseGroupWarmup(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.ChildGraph is not { } child) continue;
            if (node.Kind == GraphNodeKind.SpawnableGroup && child.WarmupTime > 0 && EffectNodeSchema.Read(node) is null)
                throw new InvalidDataException($"Spawnable '{node.Name}' has a Warmup of its own, which nothing runs. Set it to 0, or use the Effect Warmup.");
            RefuseGroupWarmup(child);
        }
    }

    private static SpawnableGroupPackage CompileCore(GraphSnapshot graph, bool includePreviewSignalKeys,
        IRenderResourceBindingContext? resourceContext, VfxCompileOptions? options, Dictionary<Guid, NodeContent.Owner> owners)
    {
        // #270: the effect's F-Curve table defaults while its programs compile (a child scope keeps its root's).
        using var curveLut = CurveLutSettings.Use(graph.CurveLut ?? CurveLutSettings.Current);
        // #141: the saved asset's identity, taken before the lowerings rebuild the root.
        var assetId = graph.AssetId ?? Guid.Empty;
        // #203: the effect's own dependencies (Effect nodes' content included: it is compiled into this package).
        // #217: an engine export names each resource by the engine asset it is bound to.
        var dependencies = PackageDependency.From(graph,
            resourceContext is LiberaFx.Services.Assets.ResourceIdentityRenderContext context ? context.EngineIdentity : null);
        // #419: the whole effect has a warm-up, a group has none. An Effect node plays its effect from the beginning.
        WarmupSettings.RequireSteps(graph.WarmupTime, graph.WarmupFps, graph.FixedStepRate);
        RefuseGroupWarmup(graph);
        graph = PreviewMotionGraph.Strip(graph); // #187: it moves the preview and is no part of the effect
        // #147: root-only; read before the lowering passes rebuild the root snapshot.
        var fixedStep = (Rate: graph.FixedStepRate, MaxSteps: graph.FixedStepMaxSteps);
        var seed = graph.Seed ?? SeedSetting.Default; // #416, read here as the fixed step
        var draws = SystemSeedLowering.Draws(graph);
        var groupSeeds = new Dictionary<Guid, PackageGroupSeed>();
        // #127: each scope's Render View, read from the authored document (the lowerings below rebuild scopes).
        var renderViews = RenderViews.Collect(graph);
        // #180: Effect node templates that end when idle, read from the authored document for the same reason.
        var endWhenIdle = new HashSet<Guid>();
        // #180: an Effect copy with engine resource uses binds them by its own node ids, so it keeps its own body.
        var ownBodies = new HashSet<Guid>();
        void CollectEndWhenIdle(GraphSnapshot scope)
        {
            foreach (var node in scope.Nodes)
            {
                if (node.ChildGraph is not { } inner) continue;
                if (node.Kind == GraphNodeKind.SpawnableGroup && inner.EndWhenIdle) endWhenIdle.Add(node.Id);
                if (node.Kind == GraphNodeKind.SpawnableGroup && PackageGroupSeed.Of(node) is { } own) groupSeeds[node.Id] = own;
                if (node.Kind == GraphNodeKind.SpawnableGroup && (inner.ResourceIdentities?.Uses.Count > 0 || inner.ResourceIdentities?.ParameterUses.Count > 0)) ownBodies.Add(node.Id);
                CollectEndWhenIdle(inner);
            }
        }
        CollectEndWhenIdle(graph);
        // Emission is the one spawn source (cpu-particles.md#emission-host-graph). A particle without its Emission
        // stage, as code makes it, gets the one the editor builds, so an engine plays what the editor shows; GPU
        // programs carry no initial burst of their own.
        if (MissingEmission(graph)) graph = ParticleEmission.Complete(graph);
        // #114: a Procedural Texture or Material made without a graph has the default one, as the editor gives it.
        graph = ProceduralGraph.Complete(graph);
        UnknownNodes.RequireNone(graph);
        // #121: every node is usable where it sits (node places); the error names the node.
        NodeAvailability.RequireUsable(graph);
        graph = EventBurstLowering.Lower(graph); // #347, before anything reads which Point Sets a graph names
        graph = ConstraintMatrixLowering.Lower(graph); // #461, before anything asks what reads the owner
        if (NodeContent.Contains(graph)) // #648, before any step that knows a node by its name
        {
            graph = ContentCards.Mark(NodeContent.Expand(graph, owners), owners);
            NodeAvailability.RequireUsable(graph);
        }
        graph = Services.Gpu.GpuKernelGroups.Expand(graph); // #360, the Graph Groups in the kernels of GPU Particles
        // #360, while a number in the graph is still a number. The own values of each use go in now: later steps replace or move their nodes.
        graph = GroupExposedItems.Materialize(FixedChoiceLowering.Lower(graph));
        // #183: fluids and Flow Maps are stored in their scope's Local Field graph; they run as the scope's GPU work. The nodes that give a
        // number of a Field go with them, before any pass looks for names, variables, Game Inputs or Owner Matrix in the graphs of the effect.
        graph = LocalFieldLowering.Hoist(graph);
        graph = VariableLowering.Lower(graph); // #359, with the check of every variable of the document
        graph = PreviewLineCards.Add(graph, options?.Lines ?? PreviewLines.None, options?.HiddenPreviewNodeIds); // #510, for the CPU and the GPU alike
        graph = RandomSeedLowering.Lower(graph); // #416, while a card on the GPU still has its stages
        graph = RunsOnLowering.Lower(graph); // #562, while custom attributes have their names
        CpuParticleSchema.RefuseGpuRenderers(graph); // what runs on the GPU is a GPU Particle now, and each Ribbon is still in its particle
        graph = ParticleAttributeLowering.Lower(graph); // #359, custom attributes of CPU particles from names to places
        // #290: global cards take the project's list and become one port per id. #369: cards inside groups and Effect nodes
        // get their ports at the root too; what leaves a Spawnable Group as a value is a route.
        graph = GlobalGameIoLowering.Lower(graph, out var valueRoutes);
        var globalCards = graph.Nodes.Select(node => (node.Id, Card: GlobalGameIoCard.Read(node))).Where(item => item.Card is not null)
            .ToDictionary(item => item.Id, item => item.Card!);
        graph = SystemSeedLowering.Lower(graph, out var systemSeeds); // #416, while each system still has its Emission
        // #128: Camera Anchor becomes matrix math; each particle's On Camera Cut becomes Update / Emission nodes.
        graph = CameraFollowLowering.Lower(graph);
        graph = ParticleStayLowering.Lower(graph); // #465, when the Updates of GPU particles are complete
        // #130: every renderer's Sort Group index and rank inside its section, from the authored document.
        graph = DrawOrderLowering.Lower(graph, out var sortGroups);
        // #146/#185: every renderer's quality and LOD entry, and each scope's resolved LOD bands (presets baked).
        var budget = graph.LodLevels?.Budget; // #233, baked into the root render configuration below
        graph = DrawLevelsLowering.Lower(graph, out var drawLevels);
        // Direct Draw is a one-particle CPU Particle from here on (DirectDrawSchema).
        // #283: the draws whose Draw Matrix follows the owner, found before Owner Matrix nodes are routed.
        var ownerDrawTargets = OwnerDrawRows.Targets(graph);
        // #377: per Effect node whether its effect stands at its owner when it is played alone (at the world origin if not).
        var fieldsAtMatrix = new Dictionary<Guid, bool>();
        void EachPlaced(GraphSnapshot whole)
        {
            foreach (var node in whole.Nodes)
                if (node.ChildGraph is { } child)
                {
                    if (EffectNodeSchema.IsEffect(node)) fieldsAtMatrix[node.Id] = OwnerMatrixLowering.ReadsOwner(child);
                    EachPlaced(child);
                }
        }
        EachPlaced(graph);
        // Owner Matrix nodes anywhere in the effect become one root port routed into each scope.
        graph = DirectDrawSchema.Lower(OwnerMatrixLowering.Lower(graph, ref valueRoutes));
        // #97: Engine Textures fill the texture parameters they are wired into; Point Set meshes take this engine's asset.
        graph = EngineTextureWiring.Apply(graph);
        // #215: library-reading External Points become the library's nodes (before their Engine Meshes are resolved).
        graph = Services.PointSets.PointSetLibrary.Lower(graph);
        // #192: Emit from Shape becomes a Point Set read or a formula, before the Point Sets are collected.
        // A placed effect emits from the shapes of its own Attribute Graph (#377).
        graph = EffectNodeSchema.EachEffect(graph, (own, _) => EmitShapeLowering.Lower(own));
        if (resourceContext is not null) graph = PointSetMeshResolution.Apply(graph, resourceContext);
        // The World Field graph becomes a table every CPU particle world carries (world-layers.md W2);
        // the layers themselves are not part of the Effect runtime.
        // Local Field graphs (#120) add their rows after the World Field rows; every read must respect the scope rule.
        var localFields = LocalFieldScopes.Build(graph, "Root").DepthFirst().Any(scope => scope.Container is not null);
        // #377: a placed effect with Fields or tags is an effect of its own: every effect has its own table, by its Effect
        // node, and the groups in it read that one.
        var ownFields = WorldFieldTable.InPlacedEffects(graph);
        var derivedNumbers = WorldFieldTable.DerivedNumbers(graph);
        var fieldTables = new Dictionary<Guid, WorldFieldTable>();
        var taggedEffects = new HashSet<Guid>();
        bool OwnFields(Guid node) => ownFields && fieldsAtMatrix.ContainsKey(node) &&
            (Fields(node).Fields.Count > 0 || PointSets(node).PublishesToWorldField || taggedEffects.Contains(node));
        if (options?.WorldFields is { } givenFields) fieldTables[Guid.Empty] = givenFields;
        WorldFieldTable Fields(Guid? effect) => fieldTables.GetValueOrDefault(ownFields ? effect ?? Guid.Empty : Guid.Empty) ?? WorldFieldTable.Empty;
        GraphSnapshot EachFieldTable(GraphSnapshot whole, Func<GraphSnapshot, Guid?, GraphSnapshot> step) =>
            ownFields ? EffectNodeSchema.EachEffect(whole, step) : step(whole, null);
        EachFieldTable(graph, (own, effect) =>
        {
            if (!fieldTables.ContainsKey(effect ?? Guid.Empty) && (GraphLayers.Find(own, GraphLayer.Field) is not null || localFields))
                fieldTables[effect ?? Guid.Empty] = WorldFieldTable.Extract(own, derivedNumbers);
            Fields(effect).ValidateLocalReads(own);
            return own;
        });
        // #193: a Constraint Solver's link topologies are hidden Topology Points sets too.
        // #377: a placed effect has a table of its own, by its Effect node; the groups in it read that one.
        var pointSets = new Dictionary<Guid, PointSetTable>();
        PointSetTable PointSets(Guid? effect) => pointSets.GetValueOrDefault(effect ?? Guid.Empty) ?? PointSetTable.Empty;
        if (options?.PointSets is { } givenPointSets) pointSets[Guid.Empty] = givenPointSets;
        graph = EffectNodeSchema.EachEffect(graph, (own, effect) =>
        {
            if (!pointSets.ContainsKey(effect ?? Guid.Empty) && (GraphLayers.Find(own, GraphLayer.Attribute) is not null || WorldFieldTable.DerivedTopologies(own).Count > 0 ||
                    CpuParticleCompilation.ConstraintTopologies(own).Count > 0 || GeometryCopyAttributes.Read(own).Count > 0))
                pointSets[effect ?? Guid.Empty] = PointSetTable.Extract(own, derivedNumbers);
            // #534 Point Set nodes of the Effect Graph, the Spawnable Groups and the Emissions, while no step has bound an id of them.
            // #539 Before that, what a geometry card takes from an attribute of its own vertices, which needs no Location.
            var (cut, vertices) = GeometryValueLowering.Lower(own, PointSets(effect));
            var (lowered, read) = HostPointSetLowering.Lower(cut, vertices);
            if (!ReferenceEquals(read, PointSets(effect))) pointSets[effect ?? Guid.Empty] = read;
            return lowered;
        });
        // #513 SDF Shapes that are Point Sets.
        EachFieldTable(graph, (own, effect) =>
        {
            if (Fields(effect) is { IsEmpty: false } fields) fieldTables[effect ?? Guid.Empty] = PointSetDistances.Resolve(fields, PointSets(effect), own);
            return own;
        });
        if (pointSets.Count != 0)
        {
            // The package lists the libraries of all of them.
            var payloads = (pointSets.GetValueOrDefault(Guid.Empty) ?? pointSets.Values.First()).LibraryPayloads;
            foreach (var (effect, table) in pointSets.ToArray())
                if (!ReferenceEquals(table.LibraryPayloads, payloads)) pointSets[effect] = table with { LibraryPayloads = payloads };
            options = (options ?? VfxCompileOptions.Distribution) with { PointSets = pointSets.GetValueOrDefault(Guid.Empty) };
        }
        if (localFields) graph = GraphLayers.StripLocalFields(graph);
        // GPU particles reading Fields (W6-1); a read with no World Field graph fails here with the Field's name.
        graph = EachFieldTable(graph, (own, effect) =>
        {
            var (bound, table) = GpuWorldFieldBinding.Bind(own, Fields(effect));
            if (!ReferenceEquals(bound, own)) fieldTables[effect ?? Guid.Empty] = table;
            return bound;
        });
        graph = EffectNodeSchema.EachEffect(graph, (own, effect) =>
        {
            var table = PointSets(effect);
            // GPU particles reading Point Sets index the scope's table; a name not in the Attribute Graph fails here.
            own = GpuPointSetBinding.Bind(own, table);
            // #212: Events so far × K of GPU Event Points in a GPU system's Emission becomes its event spawn (on the GPU).
            own = GpuEventSpawnLowering.Bind(own, table);
            // Point Set Count nodes (#101) read the same table by index.
            own = PointSetCountBinding.Bind(own, table);
            // #192 Procedural Models that read a Point Set.
            own = GeometryPointSetBinding.Bind(own, table);
            // #467 Distance to Lines nodes that draw the curves of a Point Set.
            own = PictureLineBinding.Bind(own, table);
            // #140 GPU particle systems and GPU topologies that are Point Set sources publish them on the GPU.
            own = GpuPointSetSources.Bind(own, table);
            // #193 GPU Constraint Solvers build their link topologies (publish-only draws next to the system's draws).
            return GpuConstraintLinks.Bind(own, table);
        });
        // Tagged GPU particle systems become World Field sources through GPU readback (W6-3).
        graph = EachFieldTable(graph, (own, effect) =>
        {
            if (effect is { } placed && Fields(effect).HasTaggedSystem(own)) taggedEffects.Add(placed);
            return FlowMapFluid.RemoveUnread(GpuFieldReadback.Bind(own, Fields(effect)));
        });
        // GPU particle systems that feed Particle Fields gather on the GPU and read the grid back (#120 §10.6).
        graph = EachFieldTable(graph, (own, effect) => GpuParticleFieldBinding.Bind(own, Fields(effect)));
        // Ribbon renderer Matrices are bound after the topology lowering, so every Merge branch's copy of a
        // Ribbon renderer gets its own rows (#92).
        graph = RibbonRendererCompiler.BindDrawMatrices(EffectNodeSchema.EachEffect(graph, (own, effect) => GraphLayers.StripLayers(
            TopologyLayer.Lower(own, localFields || ownFields ? Fields(effect) : null, localFields || effect is not null ? PointSets(effect) : null))));
        VfxProgram.ValidateForCompilation(graph);
        graph = RerouteLowering.Lower(graph);
        CpuParticleSchema.ValidateContext(graph);
        if (options?.IncludePreviewDebugDraw != true) graph = PreviewDebugDraw.Strip(graph);
        VfxProgram.ValidateForCompilation(graph);
        graph = GroupExposedItems.Materialize(graph);
        VfxProgram.ValidateForCompilation(graph);
        graph = SignalTimelineLowering.Lower(graph, includePreviewSignalKeys);
        // #196: the preview's Preview Signal keys bypass a valued Input Signal; its value starts at its Preview Value.
        if (includePreviewSignalKeys)
            options = (options ?? VfxCompileOptions.Distribution) with { UsePreviewValues = true };
        VfxProgram.ValidateForCompilation(graph);
        GraphTypeDiagnostics.Validate(graph);
        graph = ParticleMaterialCompilation.Bind(PlainMaterials.Lower(graph));
        var templates = new List<SpawnableTemplate>();
        var destroyRoutes = new List<SpawnableDestroyRoute>();
        var signalRoutes = new List<SpawnableSignalRoute>();
        var hasDeferredSignals = false;
        var hasChildDeferredSignals = false;
        // #180: Effect nodes of the same file and revision build their bodies from one copy, so the bodies match byte
        // for byte and the package stores them once (SpawnableGroupPackageBinary, header flag 8). sharedIds maps
        // each such template's own node ids to the shared copy's.
        var effectBodies = new Dictionary<string, GraphSnapshot>(StringComparer.Ordinal);
        var sharedIds = new Dictionary<Guid, IReadOnlyDictionary<Guid, Guid>>();
        // #377: the Effect node each of those bodies was taken from; its Point Sets and Matrix input go with it.
        var bodyNodes = new Dictionary<GraphSnapshot, GraphNodeSnapshot>(ReferenceEqualityComparer.Instance);

        ScopeBuild BuildScope(GraphSnapshot source, Guid? ownerContainerId, IRenderResourceBindingContext? scopeResources,
            IReadOnlyList<Guid?> parentScopes, Guid? effect = null, Guid? ownerMatrixInput = null, bool publishesPointSets = true)
        {
            IReadOnlyList<Guid?> scopesOfChildren = [ownerContainerId, .. parentScopes]; // nearest first
            var emissionScope = GroupBoundaryLowering.Lower(source);
            // #290: in a scope that ends when idle (the root, #369 an Effect node) an emission that only counts events
            // or bursts from its start (EmissionEnds) ends with them. In a Spawnable Group it counts as one that may go on: it does not wait for its GPU particles.
            var endsWhenIdle = ownerContainerId is not { } owner || endWhenIdle.Contains(owner);
            var continuing = EmissionEnds.Of(emissionScope).Select(item => item.ParticleId).ToHashSet();
            bool Ends(GraphNodeSnapshot node) => ParticleEmission.TryStaticDefaults(node.ChildGraph, out var rate, out _) ? rate == 0
                : endsWhenIdle && !continuing.Contains(node.Id);
            var emitters = emissionScope.Nodes.Where(node => ParticleNode(node) && ParticleEmission.Stage(node.ChildGraph) is not null).ToArray();
            var countsOnGpu = emitters.Any(node => GpuParticleEditorService.IsGpu(node.Kind) && !ParticleEmission.TryStaticDefaults(node.ChildGraph, out _, out _));
            var emissionKeepAlive = emitters.Any(node => !Ends(node)) ||
                emissionScope.Connections.Any(e => e.TargetPortId is "rate" or "spawnRate");
            // #317: values the host reads by node id.
            source = HostReadOutputLowering.Lower(ParticleEmissionLowering.Lower(source, gpu: true));
            ValidateScope(source, ownerContainerId);
            var cpuSource = source;
            // Local Fields (#120): the package records how many scopes up each Local Field's owner is.
            IReadOnlyList<Guid> fieldScopes = [ownerContainerId ?? Guid.Empty, .. parentScopes.Select(scope => scope ?? Guid.Empty)];
            // #377: in a table of its own a placed effect's scope is the root.
            if (ownFields && effect is { } placed) fieldScopes = [.. fieldScopes.TakeWhile(scope => scope != placed), Guid.Empty];
            var scopeOptions = options is null && fieldTables.Count == 0 ? null : (options ?? VfxCompileOptions.Distribution) with
            {
                WorldFields = fieldTables.Count == 0 ? null : Fields(effect),
                PointSets = PointSets(effect),
                OwnerMatrixInput = ownerMatrixInput,
                PublishesPointSets = publishesPointSets,
                FieldScopes = fieldScopes
            };
            var cpu = CpuParticleCompilation.Lower(source, scopeResources, scopeOptions);
            var scope = cpu.Graph;
            var flat = GroupBoundaryLowering.Lower(scope);
            if (flat.Nodes.Count(node => node.Kind.Value == "LifeTime") > 1)
                throw new InvalidDataException("An execution scope can contain at most one Life Time.");

            var routes = CreateRoutes(flat);
            destroyRoutes.AddRange(routes);
            var routedDelays = routes.Where(route => route.DelayNodeId is not null)
                .Select(route => route.DelayNodeId!.Value).ToHashSet();
            var delays = flat.Nodes.Where(node => node.Kind.Value == "Delay").ToArray();
            if (ownerContainerId is null)
                hasDeferredSignals |= delays.Any(node => !routedDelays.Contains(node.Id));
            else
                hasChildDeferredSignals |= delays.Length > 0;

            var parentWithSignalInputs = LowerSignalInputs(flat, out var signalTypes, out var signalProxies);
            foreach (var pair in cpu.SignalTypes) signalTypes = AddSignalType(signalTypes, pair.Key, pair.Value);
            signalRoutes.AddRange(CreateSignalRoutes(flat, signalProxies));
            var program = VfxProgram.CompileForPackage(RemoveLocalRoutes(parentWithSignalInputs, routedDelays),
                out var render, signalTypes, scopeResources, options);
            render = CpuParticleCompilation.AddDraws(render, cpuSource, scopeResources, options);
            render = ParticleMaterialRenderCompilation.ApplyGpu(render, cpuSource);
            render = ParticleMaterialRenderCompilation.ApplyRibbons(render, cpuSource);
            render = ParticleMaterialRenderCompilation.WithoutRecipes(render); // the last reader was the line above
            render = RenderTargetCompilation.AddSlots(render, cpuSource, sortGroups.For(ownerContainerId));
            render = DrawLevelsLowering.AddTo(render, drawLevels.For(ownerContainerId));
            render = RenderViews.AddTo(render, renderViews.GetValueOrDefault(ownerContainerId ?? Guid.Empty)); // #127: "renderView", Game unless the scope names another.
            render = OwnerDrawRows.AddTo(render, ownerDrawTargets, cpuSource); // #283: "ownerDrawRows"
            if (ownerContainerId is null) render = DrawLevelsLowering.AddDefaultTier(render, QualityLevels.CurrentDefaultTier);

            var nodes = flat.Nodes.ToDictionary(node => node.Id);
            foreach (var node in flat.Nodes.Where(item => item.Kind == GraphNodeKind.SpawnableGroup))
            {
                var child = node.ChildGraph!;
                var inputs = child.Nodes.Where(item => SpawnableGroupSchema.IsInput(item.Kind))
                    .Select(item => new SpawnableInput(SpawnableGroupSchema.PortId(item.Id), item.Id,
                        item.PortType, SpawnableGroupSchema.InputWidth(item.PortType),
                        item.PortType == "Color", SpawnableGroupSchema.IsLive(item))).ToArray();
                var usesExtendedCaptureInputs = inputs.Length > 4 || inputs.Sum(input => input.Width) > 16;
                var capturedInputs = new List<SpawnableRouteCapture>();
                foreach (var input in inputs.Where(input => usesExtendedCaptureInputs && !input.IsLive))
                {
                    var edge = flat.Connections.SingleOrDefault(item =>
                        item.TargetNodeId == node.Id && item.TargetPortId == input.PortId);
                    if (edge is null) continue;
                    var binding = nodes[edge.SourceNodeId];
                    // #257: a valued Input Signal's Value pin reads the hidden property that holds the firing's value
                    // (GameIoSchema.ExpandSignalValues gives it a derived id).
                    if (GameIoSchema.IsSignalValueSource(binding, edge.SourcePortId))
                        capturedInputs.Add(new(input.TemplateNodeId, input.Width, null, GameIoSchema.SignalValueNodeId(binding.Id), 0));
                    else if (binding.Kind != GraphNodeKind.SpawnableGroup)
                        capturedInputs.Add(new(input.TemplateNodeId, input.Width, null, binding.Id,
                            ParameterSourceComponent(binding, edge.SourcePortId)));
                }

                var childResources = ScopedRenderResourceBindingContext.UnderGroup(scopeResources, node.Id);
                IReadOnlyDictionary<Guid, Guid>? bodyIds = null;
                var body = ownBodies.Contains(node.Id) ? child : EffectNodeAssets.BodyFor(node, effectBodies, out bodyIds);
                if (bodyIds is not null) sharedIds[node.Id] = bodyIds;
                var isEffect = EffectNodeSchema.IsEffect(node);
                if (isEffect) bodyNodes.TryAdd(body, node);
                var childBuild = isEffect
                    ? BuildScope(body, node.Id, childResources, scopesOfChildren, bodyNodes[body].Id, InstanceMatrixLowering.InputOf(bodyNodes[body]))
                    : BuildScope(body, node.Id, childResources, scopesOfChildren, effect, OwnerMatrixLowering.InputOf(node.Id, body), publishesPointSets: false);
                var gpuChild = HostReadOutputLowering.Lower(body);
                var life = childBuild.Graph.Nodes.Where(item => item.Kind.Value == "LifeTime").ToArray();
                var onStart = childBuild.Graph.Nodes.Where(item => item.Kind.Value == "OnStart").ToArray();
                var ownerDestroy = childBuild.Graph.Nodes.Where(item => item.Kind.Value == "OwnerDestroy").ToArray();
                var onDestroy = childBuild.Graph.Nodes.Where(item => item.Kind.Value == "OnDestroy").ToArray();
                if (life.Length > 1) throw new InvalidDataException($"Spawnable '{node.Name}' has multiple Life Times; exactly one or none is supported.");
                if (onStart.Length > 1) throw new InvalidDataException($"Spawnable '{node.Name}' has multiple On Start entries.");
                if (ownerDestroy.Length > 1) throw new InvalidDataException($"Spawnable '{node.Name}' has multiple Owner Destroy entries.");
                if (onDestroy.Length > 1) throw new InvalidDataException($"Spawnable '{node.Name}' has multiple On Destroy entries.");
                if (life.Length == 1) RequireLifeSeconds(childBuild.Graph, life[0], $"Spawnable '{node.Name}'");
                var outputs = child.Nodes.Where(item => SpawnableGroupSchema.IsOutput(item.Kind))
                    .Select(item => new SpawnableOutput(SpawnableGroupSchema.OutputPortId(item.Id), item.Id, item.PortType)).ToArray();
                var signalInputs = child.Nodes.Where(item => SpawnableGroupSchema.IsSignalInput(item.Kind))
                    .Select(item => new SpawnableSignalPort(SpawnableGroupSchema.PortId(item.Id), item.Id,
                        SignalInputProxyNodeId(node.Id, item.Id))).ToArray();
                var signalOutputs = child.Nodes.Where(item => SpawnableGroupSchema.IsSignalOutput(item.Kind))
                    .Select(item => new SpawnableSignalPort(SpawnableGroupSchema.OutputPortId(item.Id), item.Id)).ToArray();
                // What the host reads from the owner in every step: a live input, and the pin Paused (#515).
                (Guid Node, int Component)? OwnerValue(string port)
                {
                    var edge = flat.Connections.SingleOrDefault(item => item.TargetNodeId == node.Id && item.TargetPortId == port);
                    if (edge is null) return null;
                    var binding = nodes[edge.SourceNodeId];
                    if (binding.Kind == GraphNodeKind.SpawnableGroup)
                        throw new InvalidDataException("Live cannot read a completed Spawnable's local output. Use CaptureAtSpawn on Destroy routes.");
                    // A valued Input Signal's Value pin: as for a captured input above.
                    return GameIoSchema.IsSignalValueSource(binding, edge.SourcePortId)
                        ? (GameIoSchema.SignalValueNodeId(binding.Id), 0) : (binding.Id, ParameterSourceComponent(binding, edge.SourcePortId));
                }
                var liveInputs = new List<SpawnableRouteCapture>();
                foreach (var input in inputs.Where(input => input.IsLive))
                    if (OwnerValue(input.PortId) is { } from) liveInputs.Add(new(input.TemplateNodeId, input.Width, null, from.Node, from.Component));
                var gpuLifetime = endWhenIdle.Contains(node.Id) ? PackageGpuLifetime.Of(childBuild.Graph, instance: true) : null;
                templates.Add(new(node.Id, SignalTypeId(node.Id, child), childBuild.Bytecode, inputs,
                    childBuild.RenderConfiguration, PackageGpuContainers.Collect(gpuChild).ToArray(),
                    new(onStart.SingleOrDefault()?.Id, life.SingleOrDefault()?.Id, ownerDestroy.SingleOrDefault()?.Id),
                    outputs, liveInputs.AsReadOnly(), capturedInputs.AsReadOnly(), signalInputs, signalOutputs)
                {
                    GpuPrograms = CreateGpuPrograms(gpuChild, childBuild.RenderConfiguration, childResources, options),
                    LargestInterpolate = GpuProgramDeliveryService.LargestInterpolate(gpuChild),
                    ParentContainerId = ownerContainerId,
                    Name = SpawnableGroupPackageBinary.StoredName(node.Name),
                    InstanceMatrixInput = InstanceMatrixInput(node, inputs),
                    CpuPrograms = childBuild.CpuPrograms,
                    GpuLifetime = gpuLifetime,
                    TrailSeconds = RibbonTrails.Longest(childBuild.RenderConfiguration),
                    OnDestroyNodeId = onDestroy.SingleOrDefault()?.Id,
                    DynamicEmissionKeepAlive = KeepsAlive(childBuild, gpuLifetime) || HasDynamicEmission(childBuild.CpuPrograms, childBuild.RenderConfiguration, childBuild.Graph),
                    EndWhenIdle = endWhenIdle.Contains(node.Id),
                    Seed = groupSeeds.GetValueOrDefault(node.Id),
                    PausedBy = OwnerValue(SpawnableGroupSchema.PausedPortId) is { } pause ? new(pause.Node, pause.Component) : null,
                    OwnFields = OwnFields(node.Id),
                    FieldsAtMatrix = OwnFields(node.Id) && fieldsAtMatrix[node.Id]
                });
            }

            return new(program.ToPackageBinary(), render, cpu.Payload, flat, program.GameIoPorts, emissionKeepAlive, countsOnGpu);
        }

        var rootBuild = BuildScope(graph, null, resourceContext, []);
        if (sharedIds.Count != 0)
        {
            ShareTemplateIds(templates, destroyRoutes, signalRoutes, sharedIds);
            // A shared body holds no Spawnable Group, so only the sources of a value can be in one.
            systemSeeds = SystemSeedLowering.Sorted(systemSeeds.SelectMany(system => sharedIds.Values
                .Where(map => map.ContainsKey(system.SystemId)).Select(map => system with { SystemId = map[system.SystemId] })
                .DefaultIfEmpty(system)));
            valueRoutes = valueRoutes.Select(route => !sharedIds.TryGetValue(route.SourceContainerId, out var map) ? route : route with
            {
                SourceNodeId = map.GetValueOrDefault(route.SourceNodeId, route.SourceNodeId),
                SignalNodeId = route.SignalNodeId is { } signal ? map.GetValueOrDefault(signal, signal) : null
            }).ToArray();
        }
        // #231: the rows set to Stop, with system ids as the package names them (an Effect node's shared body).
        rootBuild = rootBuild with
        {
            RenderConfiguration = DrawLevelsLowering.AddGameTags(DrawLevelsLowering.AddBudget(DrawLevelsLowering.AddStops(rootBuild.RenderConfiguration, drawLevels.Stops,
                (container, id) => container is { } key && sharedIds.TryGetValue(key, out var map) && map.TryGetValue(id, out var mapped) ? mapped : id), budget),
                graph.GameTags)
        };
        var starts = rootBuild.Graph.Nodes.Where(node => node.Kind.Value == "OnStart").ToArray();
        if (starts.Length > 1) throw new InvalidDataException("Only one direct On Start entry is supported.");
        var destroys = graph.Nodes.Where(node => node.Kind.Value == "OnDestroy").ToArray();
        if (destroys.Length > 1) throw new InvalidDataException("Only one root On Destroy entry is supported.");
        // #369: the effect's own Life Time (at most one: BuildScope).
        var rootLife = rootBuild.Graph.Nodes.SingleOrDefault(node => node.Kind.Value == "LifeTime");
        if (rootLife is not null) RequireLifeSeconds(rootBuild.Graph, rootLife, "The effect's");
        var rootGpuLifetime = PackageGpuLifetime.Of(rootBuild.Graph);
        var package = new SpawnableGroupPackage(rootBuild.Bytecode, templates.AsReadOnly())
        {
            AssetId = assetId,
            Dependencies = dependencies,
            AutoDestroyWhenIdle = graph.AutoDestroyWhenIdle,
            WarmupTime = graph.WarmupTime,
            WarmupFps = graph.WarmupFps,
            Seed = seed.Source == SeedSource.Fixed ? seed.Number : 0,
            SeedSource = seed.Source,
            TakesSharedSeed = seed.Source == SeedSource.Shared || draws.Shared,
            TakesTrulyRandom = draws.TrulyRandom,
            SystemSeeds = systemSeeds,
            FixedStepRate = fixedStep.Rate,
            FixedStepMaxSteps = fixedStep.MaxSteps,
            OnStartNodeId = starts.SingleOrDefault()?.Id,
            OnDestroyNodeId = destroys.SingleOrDefault()?.Id,
            HasDeferredSignals = hasDeferredSignals,
            HasChildDeferredSignals = hasChildDeferredSignals,
            DestroyRoutes = destroyRoutes.AsReadOnly(),
            SignalRoutes = signalRoutes,
            ValueRoutes = valueRoutes,
            GameIoPorts = rootBuild.GameIoPorts,
            GlobalGameIo = PackageGlobal.From(rootBuild.GameIoPorts, globalCards),
            RootRenderConfiguration = rootBuild.RenderConfiguration,
            UsesFeatureLevels = drawLevels.UsesFeatureLevels,
            CpuPrograms = rootBuild.CpuPrograms,
            // #465: the CPU cannot count GPU particles that stay. (CPU ones keep the effect because they live; for an Effect
            // node its GpuLifetime says it, so that Finish can end it.)
            DynamicEmissionKeepAlive = rootBuild.Graph.Nodes.Any(node => node.Kind == GpuParticleEditorService.Kind && ParticleStaySetting.Stays(node)) ||
                KeepsAlive(rootBuild, rootGpuLifetime) || HasDynamicEmission(rootBuild.CpuPrograms, rootBuild.RenderConfiguration, rootBuild.Graph),
            RootGpuContainers = PackageGpuContainers.Collect(rootBuild.Graph).ToArray(),
            RootGpuPrograms = CreateGpuPrograms(rootBuild.Graph, rootBuild.RenderConfiguration, resourceContext, options),
            RootLargestInterpolate = GpuProgramDeliveryService.LargestInterpolate(rootBuild.Graph),
            PointSetLibraries = options?.PointSets?.LibraryPayloads.Entries ?? [],
            CostWeight = PackageCostWeight.Of(graph),
            RootGpuLifetime = rootGpuLifetime,
            RootTrailSeconds = RibbonTrails.Longest(rootBuild.RenderConfiguration),
            RootLifeNodeId = rootLife?.Id
        };
        // #391: a texture or material that only draws which are off at a Feature Level use is off there too.
        return !drawLevels.UsesFeatureLevels ? package : package with
        {
            RootRenderConfiguration = ProceduralLevels.AddTo(package.RootRenderConfiguration, package.RootGpuPrograms),
            Templates = [.. package.Templates.Select(template => template with { RenderConfiguration = ProceduralLevels.AddTo(template.RenderConfiguration, template.GpuPrograms) })]
        };
    }

    private static void RequireLifeSeconds(GraphSnapshot graph, GraphNodeSnapshot life, string owner)
    {
        if (graph.Connections.Any(edge => edge.TargetNodeId == life.Id)) return;
        var seconds = life.Parameters?.SingleOrDefault(parameter => parameter.Id == "seconds")?.Value.GetDouble() ?? 2;
        if (!double.IsFinite(seconds) || seconds < 0) throw new InvalidDataException($"{owner} Life Time must be nonnegative finite seconds.");
    }

    // #290: GPU particles born from events and without a known longest lifetime keep the effect until it is stopped.
    private static bool KeepsAlive(ScopeBuild build, PackageGpuLifetime? gpu) =>
        build.EmissionKeepAlive || build.CountsOnGpu && gpu is { Known: false };

    /// <summary>A CPU or GPU particle (not a fluid) without its Emission stage, at any depth.</summary>
    internal static bool MissingEmission(GraphSnapshot graph) => graph.Nodes.Any(n =>
        ParticleEmission.IsContainer(n.Kind) && ParticleEmission.Stage(n.ChildGraph) is null &&
        (!GpuParticleEditorService.IsGpu(n.Kind) || !GpuParticleEditorService.ReadState(n).IsFluid) ||
        n.ChildGraph is { } child && MissingEmission(child));

    private static bool ParticleNode(GraphNodeSnapshot node) => ParticleEmission.IsContainer(node.Kind);

    private static bool HasDynamicEmission(byte[] cpuPrograms, byte[] renderConfiguration, GraphSnapshot graph)
    {
        if (cpuPrograms.Length >= 4 && BinaryPrimitives.ReadUInt32LittleEndian(cpuPrograms) == 3)
            return true;
        if (renderConfiguration.Length == 0) return false;
        using var document = JsonDocument.Parse(renderConfiguration);
        return document.RootElement.TryGetProperty("gpuSpawnRates", out var rates) &&
            rates.ValueKind == JsonValueKind.Array && rates.GetArrayLength() != 0 ||
            document.RootElement.TryGetProperty("gpuBurstTriggers", out var bursts) &&
            bursts.ValueKind == JsonValueKind.Array && bursts.EnumerateArray().Any(entry =>
                !entry.TryGetProperty("nodeId", out var id) ||
                graph.Nodes.SingleOrDefault(n => n.Id == id.GetGuid())?.Parameters?
                    .SingleOrDefault(p => p.Id == "liberafxEmissionCanContinue")?.Value.GetBoolean() != false);
    }

    private sealed record ScopeBuild(byte[] Bytecode, byte[] RenderConfiguration, byte[] CpuPrograms,
        GraphSnapshot Graph, IReadOnlyList<GameIoPort> GameIoPorts, bool EmissionKeepAlive, bool CountsOnGpu);

    private static IReadOnlyDictionary<Guid, Guid> AddSignalType(IReadOnlyDictionary<Guid, Guid> source,
        Guid nodeId, Guid typeId)
    {
        var result = source.ToDictionary(pair => pair.Key, pair => pair.Value);
        result.Add(nodeId, typeId);
        return result;
    }

    private static void ValidateScope(GraphSnapshot graph, Guid? ownerContainerId)
    {
        var root = ownerContainerId is null;
        void Visit(GraphSnapshot current, bool insideOrdinaryGroup)
        {
            foreach (var node in current.Nodes)
            {
                if (node.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } groupChild)
                {
                    Visit(groupChild, true);
                    continue;
                }
                if (insideOrdinaryGroup &&
                    (GameIoSchema.IsInstanceNode(node.Kind) || SpawnableGroupSchema.IsInput(node.Kind) ||
                     SpawnableGroupSchema.IsSignalInput(node.Kind) || SpawnableGroupSchema.IsSignalOutput(node.Kind) ||
                     SpawnableGroupSchema.IsOutput(node.Kind) ||
                     node.Kind.Value is "LifeTime" or "OwnerDestroy" or "OnDestroy"))
                    throw new InvalidDataException("Spawnable boundary and lifecycle nodes must be directly inside their execution scope, not inside an ordinary Graph Group.");
                if (insideOrdinaryGroup && root && node.Kind.Value == "OnStart")
                    throw new InvalidDataException("Root On Start must be directly in the effect graph.");
                if (GameIoSchema.IsInstanceNode(node.Kind) && root)
                    throw new InvalidDataException("Instance Game I/O must be directly inside a Spawnable Group.");
                if ((SpawnableGroupSchema.IsInput(node.Kind) || SpawnableGroupSchema.IsSignalInput(node.Kind) ||
                     SpawnableGroupSchema.IsSignalOutput(node.Kind)) && root)
                    throw new InvalidDataException("Spawnable boundary nodes must be directly inside a Spawnable Group.");
                if (SpawnableGroupSchema.IsOutput(node.Kind) && root)
                    throw new InvalidDataException("Group Output must be directly inside a Spawnable Group.");
                if (node.Kind.Value == "OwnerDestroy" && root)
                    throw new InvalidDataException("Owner Destroy must be directly inside a Spawnable Group.");
            }
        }
        Visit(graph, false);
    }

    private static byte[] CreateGpuPrograms(GraphSnapshot graph, byte[] renderConfiguration,
        IRenderResourceBindingContext? resources, VfxCompileOptions? options)
    {
        var bytes = GpuProgramDeliveryService.CreateExecutablePayload(graph, resources: resources, hidden: options?.HiddenPreviewNodeIds);
        PackageReferences.Require(renderConfiguration, bytes, graph);
        if (renderConfiguration.Length == 0) return bytes;
        var render = JsonNode.Parse(renderConfiguration)!;
        var bindings = render["nodes"]!.AsArray()
            .Concat(render["cpuParticles"] as JsonArray ?? [])
            .Where(node => node?["generatedTextures"] is JsonArray)
            .SelectMany(node => node!["generatedTextures"]!.AsArray()).Select(binding => binding!.DeepClone()).ToArray();
        if (bindings.Length == 0) return bytes;
        var payload = JsonNode.Parse(bytes)!;
        payload["generatedDrawBindings"] = new JsonArray(bindings);
        return JsonSerializer.SerializeToUtf8Bytes(payload);
    }

    // Local Destroy is not a signal branch evaluated at spawn. Remove only
    // explicitly represented event/value edges; the host routes frozen values.
    private static GraphSnapshot RemoveLocalRoutes(GraphSnapshot graph, IReadOnlySet<Guid> delays)
    {
        return graph with
        {
            Connections = graph.Connections.Where(edge =>
                !delays.Contains(edge.SourceNodeId) &&
                !(delays.Contains(edge.TargetNodeId) && edge.TargetPortId == "signal") &&
                !graph.Nodes.Any(node => node.Id == edge.SourceNodeId &&
                    node.Kind == GraphNodeKind.SpawnableGroup && edge.SourcePortId != "then"))
                .Select(edge => delays.Contains(edge.TargetNodeId) ? edge with { TargetPortId = null } : edge).ToArray(),
            Nodes = graph.Nodes.Select(node => delays.Contains(node.Id)
                ? node with { Kind = GraphNodeKind.Float, PortType = "Float", PortCategory = GraphPortCategory.Parameter,
                    Parameters = [new("value", "float", node.Parameters?.SingleOrDefault(p => p.Id == "seconds")?.Value
                        ?? JsonSerializer.SerializeToElement(1d))] }
                : node.ChildGraph is { } child
                    ? node with { ChildGraph = node.Kind == GraphNodeKind.SpawnableGroup ? RemoveCaptures(child) : RemoveLocalRoutes(child, delays) }
                    : node).ToArray()
        };
    }

    // #369: a group's own scope is built apart, so what its inner groups capture at a Destroy is not this program's.
    private static GraphSnapshot RemoveCaptures(GraphSnapshot graph) => graph with
    {
        Connections = graph.Connections.Where(edge => edge.SourcePortId is null or "then" or "destroy" ||
            !graph.Nodes.Any(node => node.Id == edge.SourceNodeId && node.Kind == GraphNodeKind.SpawnableGroup)).ToArray(),
        Nodes = graph.Nodes.Select(node => node.ChildGraph is { } child ? node with { ChildGraph = RemoveCaptures(child) } : node).ToArray()
    };

    /// <summary>#180: a template built from a shared Effect copy names that copy's nodes: its ports keep the parent's
    /// port ids, and every template node id in its ports, captures and routes moves to the shared copy's.</summary>
    private static void ShareTemplateIds(List<SpawnableTemplate> templates, List<SpawnableDestroyRoute> destroyRoutes,
        List<SpawnableSignalRoute> signalRoutes, Dictionary<Guid, IReadOnlyDictionary<Guid, Guid>> sharedIds)
    {
        Guid In(Guid? container, Guid id) =>
            container is { } key && sharedIds.TryGetValue(key, out var map) && map.TryGetValue(id, out var mapped) ? mapped : id;
        SpawnableRouteCapture Capture(SpawnableRouteCapture capture, Guid target) => capture with
        {
            TargetNodeId = In(target, capture.TargetNodeId),
            SourceNodeId = In(capture.SourceContainerId, capture.SourceNodeId)
        };
        for (var index = 0; index < templates.Count; index++)
        {
            var template = templates[index];
            var id = template.ContainerId;
            templates[index] = template with
            {
                Inputs = template.Inputs.Select(item => item with { TemplateNodeId = In(id, item.TemplateNodeId) }).ToArray(),
                Outputs = template.Outputs?.Select(item => item with { TemplateNodeId = In(id, item.TemplateNodeId) }).ToArray(),
                LiveInputs = template.LiveInputs?.Select(item => Capture(item, id)).ToArray(),
                CapturedInputs = template.CapturedInputs?.Select(item => Capture(item, id)).ToArray(),
                SignalInputs = template.SignalInputs?.Select(item => item with { TemplateNodeId = In(id, item.TemplateNodeId) }).ToArray(),
                SignalOutputs = template.SignalOutputs?.Select(item => item with { TemplateNodeId = In(id, item.TemplateNodeId) }).ToArray()
            };
        }
        for (var index = 0; index < destroyRoutes.Count; index++)
        {
            var route = destroyRoutes[index];
            destroyRoutes[index] = route with { Captures = route.Captures.Select(item => Capture(item, route.TargetContainerId)).ToArray() };
        }
        for (var index = 0; index < signalRoutes.Count; index++)
            signalRoutes[index] = signalRoutes[index] with
            {
                SourceNodeId = In(signalRoutes[index].SourceContainerId, signalRoutes[index].SourceNodeId)
            };
    }

    private static GraphSnapshot LowerSignalInputs(GraphSnapshot graph,
        out IReadOnlyDictionary<Guid, Guid> signalTypeIds,
        out IReadOnlyDictionary<(Guid ContainerId, string PortId), Guid> proxyNodes)
    {
        var types = new Dictionary<Guid, Guid>();
        var proxies = new Dictionary<(Guid, string), Guid>();
        var nodes = graph.Nodes.ToList();
        var connections = graph.Connections.ToArray();
        foreach (var group in graph.Nodes.Where(node => node.Kind == GraphNodeKind.SpawnableGroup))
        {
            foreach (var input in group.ChildGraph!.Nodes.Where(node => SpawnableGroupSchema.IsSignalInput(node.Kind)))
            {
                var portId = SpawnableGroupSchema.PortId(input.Id);
                var proxyId = SignalInputProxyNodeId(group.Id, input.Id);
                if (nodes.Any(node => node.Id == proxyId))
                    throw new InvalidDataException("A Spawnable Signal input proxy ID collides with a graph node.");
                nodes.Add(new GraphNodeSnapshot(proxyId, GraphNodeKind.Signal, input.Name,
                    group.X, group.Y, "Signal", GraphPortCategory.Signal));
                types.Add(proxyId, SignalInputTypeId(group.Id, input.Id));
                proxies.Add((group.Id, portId), proxyId);
                connections = connections.Select(edge =>
                    edge.TargetNodeId == group.Id && edge.TargetPortId == portId
                        ? edge with { TargetNodeId = proxyId, TargetPortId = null } : edge).ToArray();
            }
        }
        signalTypeIds = types;
        proxyNodes = proxies;
        return graph with { Nodes = nodes.AsReadOnly(), Connections = connections };
    }

    private static IReadOnlyList<SpawnableSignalRoute> CreateSignalRoutes(GraphSnapshot graph,
        IReadOnlyDictionary<(Guid ContainerId, string PortId), Guid> proxyNodes)
    {
        var groups = graph.Nodes.Where(node => node.Kind == GraphNodeKind.SpawnableGroup)
            .ToDictionary(node => node.Id);
        var routes = new List<SpawnableSignalRoute>();
        foreach (var edge in graph.Connections)
        {
            if (!groups.TryGetValue(edge.SourceNodeId, out var source)) continue;
            var output = source.ChildGraph!.Nodes.SingleOrDefault(node =>
                SpawnableGroupSchema.IsSignalOutput(node.Kind) &&
                SpawnableGroupSchema.OutputPortId(node.Id) == edge.SourcePortId);
            if (output is null) continue;
            var targetId = edge.TargetNodeId;
            if (groups.TryGetValue(targetId, out var target) &&
                proxyNodes.TryGetValue((targetId, edge.TargetPortId ?? string.Empty), out var proxy))
                targetId = proxy;
            routes.Add(new(source.Id, output.Id, targetId));
        }
        return routes.AsReadOnly();
    }

    private static IReadOnlyList<SpawnableDestroyRoute> CreateRoutes(GraphSnapshot graph)
    {
        var groups = graph.Nodes.Where(node => node.Kind == GraphNodeKind.SpawnableGroup).ToDictionary(node => node.Id);
        var delays = graph.Nodes.Where(node => node.Kind.Value == "Delay").ToDictionary(node => node.Id);
        var sequences = graph.Nodes.Where(node => SequenceSchema.IsSequence(node.Kind)).ToDictionary(node => node.Id);
        var routes = new List<SpawnableDestroyRoute>();
        foreach (var edge in graph.Connections.Where(edge => groups.ContainsKey(edge.SourceNodeId) && edge.SourcePortId == "destroy"))
        {
            var targets = new List<(GraphConnectionSnapshot Edge, Guid? Delay)>();
            var visiting = new HashSet<Guid>();
            var steps = 0;
            void VisitTarget(GraphConnectionSnapshot current, Guid? delayId)
            {
                if (++steps > 10000 || !visiting.Add(current.TargetNodeId))
                    throw new InvalidDataException("Destroy routing contains a cycle or too many steps.");
                if (sequences.TryGetValue(current.TargetNodeId, out var sequence))
                {
                    if (current.TargetPortId != "signal")
                        throw new InvalidDataException("Sequence requires a Signal input.");
                    for (var index = 0; index < SequenceSchema.OutputCount(sequence.Parameters); index++)
                        foreach (var next in graph.Connections.Where(other =>
                            other.SourceNodeId == sequence.Id && other.SourcePortId == SequenceSchema.OutputId(index)))
                            VisitTarget(next, delayId);
                }
                else if (delays.ContainsKey(current.TargetNodeId))
                {
                    if (delayId is not null || current.TargetPortId != "signal" ||
                        graph.Connections.Count(other => other.TargetNodeId == current.TargetNodeId &&
                            other.TargetPortId == "signal") != 1)
                        throw new InvalidDataException("A Destroy route supports one Delay with a single Signal source.");
                    foreach (var next in graph.Connections.Where(other =>
                        other.SourceNodeId == current.TargetNodeId && other.SourcePortId == "then"))
                        VisitTarget(next, current.TargetNodeId);
                }
                else targets.Add((current, delayId));
                visiting.Remove(current.TargetNodeId);
            }
            VisitTarget(edge, null);
            foreach (var (targetEdge, delayId) in targets)
            {
                if (!groups.TryGetValue(targetEdge.TargetNodeId, out var target) || targetEdge.TargetPortId != "spawn")
                    throw new InvalidDataException("Local Destroy currently supports a sibling Spawnable directly or through Delay.");
                if (target.Id == edge.SourceNodeId) throw new InvalidDataException("Self-spawning Destroy routes are unsupported.");
                var captures = new List<SpawnableRouteCapture>();
                foreach (var input in target.ChildGraph!.Nodes.Where(node => SpawnableGroupSchema.IsInput(node.Kind)))
                {
                    var sourceEdge = graph.Connections.SingleOrDefault(other => other.TargetNodeId == target.Id &&
                        other.TargetPortId == SpawnableGroupSchema.PortId(input.Id));
                    if (sourceEdge is null) continue; // Authored template defaults.
                    var source = graph.Nodes.Single(node => node.Id == sourceEdge.SourceNodeId);
                    Guid? container = null;
                    var sourceId = source.Id;
                    var component = 0;
                    if (source.Kind == GraphNodeKind.SpawnableGroup)
                    {
                        if (source.Id != edge.SourceNodeId)
                            throw new InvalidDataException("Destroy capture must read the expiring source instance, not an ambiguous sibling.");
                        var output = source.ChildGraph!.Nodes.SingleOrDefault(node =>
                            SpawnableGroupSchema.IsOutput(node.Kind) && SpawnableGroupSchema.OutputPortId(node.Id) == sourceEdge.SourcePortId)
                            ?? throw new InvalidDataException("Invalid local Group Output capture.");
                        container = source.Id;
                        sourceId = output.Id;
                    }
                    else component = ParameterSourceComponent(source, sourceEdge.SourcePortId);
                    var width = SpawnableGroupSchema.InputWidth(input.PortType);
                    captures.Add(new(input.Id, width, container, sourceId, component));
                }
                routes.Add(new(edge.SourceNodeId, target.Id, captures, delayId));
            }
        }
        foreach (var edge in graph.Connections.Where(edge => groups.ContainsKey(edge.SourceNodeId) &&
            edge.SourcePortId is not ("then" or "destroy")))
            if (!groups[edge.SourceNodeId].ChildGraph!.Nodes.Any(node =>
                    SpawnableGroupSchema.IsSignalOutput(node.Kind) &&
                    SpawnableGroupSchema.OutputPortId(node.Id) == edge.SourcePortId) &&
                !routes.Any(route => route.SourceContainerId == edge.SourceNodeId && route.TargetContainerId == edge.TargetNodeId))
                throw new InvalidDataException("Local Group Output is readable only on its explicitly connected Destroy -> sibling Spawn route.");
        foreach (var node in graph.Nodes.Where(node => node.ChildGraph is not null && node.Kind != GraphNodeKind.SpawnableGroup))
            if (CreateRoutes(node.ChildGraph!).Count != 0)
                throw new InvalidDataException("Lifecycle routing currently requires root sibling Spawnable Groups.");
        return routes.AsReadOnly();
    }

    // #262: rows 0..3 of the group's instance matrix must be four consecutive Vector4 inputs.
    private static int? InstanceMatrixInput(GraphNodeSnapshot group, IReadOnlyList<SpawnableInput> inputs)
    {
        if (InstanceMatrixLowering.RowZero(group) is not { } row) return null;
        var index = inputs.ToList().FindIndex(input => input.TemplateNodeId == row);
        if (index < 0) return null;
        if (index + 4 > inputs.Count || Enumerable.Range(index, 4).Any(item => inputs[item].Width != 4))
            throw new InvalidDataException($"Spawnable '{group.Name}': the Instance Matrix rows are not consecutive inputs.");
        return index;
    }

    private static int ParameterSourceComponent(GraphNodeSnapshot source, string? portId)
    {
        if (portId is null) return 0;
        var definition = GraphNodeDefinition.All.Single(item => item.Kind == source.Kind);
        var index = definition.OutputPorts?.Select((port, index) => (port, index))
            .Single(item => item.port.Id == portId).index
            ?? throw new InvalidDataException("Invalid named root input binding.");
        if (source.Kind.Value.StartsWith("BreakVector", StringComparison.Ordinal)) return index;
        if (index != 0) throw new InvalidDataException("Named root input binding is unsupported for this output.");
        return 0;
    }

    public static class ScopedRenderResourceBindingContext
    {
        public static IRenderResourceBindingContext? UnderGroup(
            IRenderResourceBindingContext? context, Guid groupNodeId)
        {
            if (context is null) return null;
            if (groupNodeId == Guid.Empty) throw new ArgumentException("Group ID must not be empty.", nameof(groupNodeId));
            return new Scope(context, [groupNodeId]);
        }

        private sealed class Scope(IRenderResourceBindingContext inner, IReadOnlyList<Guid> prefix)
            : IRenderResourceBindingContext
        {
            public IReadOnlyList<Guid> GetInstancePath(Guid nodeId)
            {
                var innerPath = inner.GetInstancePath(nodeId);
                return innerPath.Count > 0 ? innerPath : Combine(Array.Empty<Guid>());
            }

            public IReadOnlyList<Guid> GetInstancePath(Guid nodeId, IReadOnlyList<Guid> localPath)
            {
                var innerPath = inner.GetInstancePath(nodeId);
                return innerPath.Count > 0 ? innerPath : Combine(nodeId, localPath);
            }

            public bool HasResourceUse(Guid nodeId, string location) =>
                HasResourceUse(nodeId, location, Array.Empty<Guid>());

            public bool HasResourceUse(Guid nodeId, string location, IReadOnlyList<Guid> instancePath) =>
                inner.HasResourceUse(nodeId, location, Combine(nodeId, instancePath));

            public void ValidateRenderNode(Guid nodeId, IEnumerable<(string Id, string Kind, int Slot)> parameters) =>
                ValidateRenderNode(nodeId, parameters, Array.Empty<Guid>());

            public void ValidateRenderNode(Guid nodeId, IEnumerable<(string Id, string Kind, int Slot)> parameters,
                IReadOnlyList<Guid> instancePath) =>
                inner.ValidateRenderNode(nodeId, parameters, Combine(nodeId, instancePath));

            public void ValidateRenderNode(Guid nodeId, IEnumerable<(string Id, string Kind, int Slot)> parameters,
                IReadOnlyList<Guid> instancePath, IReadOnlyList<int> materialSlots) =>
                inner.ValidateRenderNode(nodeId, parameters, Combine(nodeId, instancePath), materialSlots);

            public string ResolvePath(Guid nodeId, string location, string kind, string path) =>
                ResolvePath(nodeId, location, kind, path, Array.Empty<Guid>());

            public string ResolvePath(Guid nodeId, string location, string kind, string path,
                IReadOnlyList<Guid> instancePath) =>
                inner.ResolvePath(nodeId, location, kind, path, Combine(nodeId, instancePath));

            public (string Name, int Association, int Index)? ResolveParameter(
                Guid nodeId, string pinId, int slot, string kind) =>
                ResolveParameter(nodeId, pinId, slot, kind, Array.Empty<Guid>());

            public (string Name, int Association, int Index)? ResolveParameter(
                Guid nodeId, string pinId, int slot, string kind, IReadOnlyList<Guid> instancePath) =>
                inner.ResolveParameter(nodeId, pinId, slot, kind, Combine(nodeId, instancePath));

            private IReadOnlyList<Guid> Combine(Guid nodeId, IReadOnlyList<Guid>? path)
            {
                var boundPath = inner.GetInstancePath(nodeId);
                if (boundPath.Count > 0) return boundPath;
                var combined = prefix.Concat(path ?? Array.Empty<Guid>()).ToArray();
                ResourceIdentityScope.Validate(combined);
                return combined;
            }

            private IReadOnlyList<Guid> Combine(IReadOnlyList<Guid>? path)
            {
                var combined = prefix.Concat(path ?? Array.Empty<Guid>()).ToArray();
                ResourceIdentityScope.Validate(combined);
                return combined;
            }
        }
    }
}
