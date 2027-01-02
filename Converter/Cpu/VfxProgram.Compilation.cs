using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;

namespace LiberaFx.Converter.Cpu;

public sealed partial class VfxProgram
{
    public static VfxProgram Compile(GraphSnapshot graph) => Compile(graph, out _);

    public static VfxProgram Compile(GraphSnapshot graph, out byte[] renderConfiguration,
        IRenderResourceBindingContext? resourceContext = null, VfxCompileOptions? options = null)
    {
        var owners = new Dictionary<Guid, NodeContent.Owner>();
        try { return CompileAlone(graph, out renderConfiguration, resourceContext, options, owners); }
        catch (InvalidDataException error) when (NodeContent.Said(error, owners) is { } said) { throw said; }
    }

    private static VfxProgram CompileAlone(GraphSnapshot graph, out byte[] renderConfiguration,
        IRenderResourceBindingContext? resourceContext, VfxCompileOptions? options, Dictionary<Guid, NodeContent.Owner> owners)
    {
        // #270: the effect's F-Curve table defaults while its programs compile (a child scope keeps its root's).
        using var curveLut = CurveLutSettings.Use(graph.CurveLut ?? CurveLutSettings.Current);
        graph = PreviewMotionGraph.Strip(graph); // #187: it moves the preview and is no part of the effect
        graph = NodeContent.Expand(graph, owners); // #648, before any step that knows a node by its name
        graph = GroupExposedItems.Materialize(FixedChoiceLowering.Lower(graph)); // the values of each use, while their nodes are there
        graph = RibbonRendererCompiler.BindDrawMatrices(DirectDrawSchema.Lower(GraphLayers.StripLayers(TopologyLayer.Lower(OwnerMatrixLowering.Lower(CameraFollowLowering.Lower(InnerGameIoLowering.Lift(graph)))))));
        ValidateForCompilation(graph);
        graph = RerouteLowering.Lower(graph);
        CpuParticleSchema.ValidateContext(graph);
        if (CpuParticleCompilation.Contains(graph))
        {
            throw new InvalidDataException("CPU Particle requires an effect package; export .lfxp with a matching updated SDK.");
        }
        if (options?.RefuseGpuParticles == true && Flatten(graph).Any(node => GpuParticleEditorService.IsGpu(node.Kind)))
        {
            throw new InvalidDataException("GPU systems require executable GPU export from the editor; CPU-only conversion cannot discard them.");
        }
        if (GpuProgramDeliveryService.Containers(graph).Any(node =>
                GpuParticleEditorService.ReadState(node).IsFluid))
        {
            throw new InvalidDataException("2D fluid requires an effect package; export .lfxp with matching updated SDK adapters.");
        }
        if (Flatten(graph).Any(node => GameIoSchema.IsInstanceNode(node.Kind)))
        {
            throw new InvalidDataException("Instance Game I/O requires an effect package; export with EffectBinary to .lfxp.");
        }
        if (Flatten(graph).Any(node => node.SignalKeys?.Any(key => key.Mode == SignalTimelineMode.Runtime) == true))
        {
            throw new InvalidDataException("Runtime Signal timeline keys require an effect package; export with EffectBinary to .lfxp.");
        }
        var starts = graph.Nodes.Where(node => node.Kind.Value == "OnStart").ToArray();
        if (starts.Length == 1 && !graph.Connections.Any(edge => edge.SourceNodeId == starts[0].Id))
            graph = graph with { Nodes = graph.Nodes.Where(node => node.Id != starts[0].Id).ToArray() };
        if (ContainsSpawnable(graph))
            throw new InvalidDataException("Compile Spawnable Groups with SpawnableGroupPackage so templates are not discarded.");
        if (RenderProgramBindings.HasGpuDrawMatrix(graph))
        {
            throw new InvalidDataException("A GPU Draw Matrix requires an effect package; export with EffectBinary to .lfxp.");
        }
        if (Flatten(graph).Any(node => SpawnableGroupSchema.IsInput(node.Kind) ||
            SpawnableGroupSchema.IsOutput(node.Kind) || SpawnableGroupSchema.IsSignalInput(node.Kind) ||
            SpawnableGroupSchema.IsSignalOutput(node.Kind) || node.Kind.Value is "LifeTime" or "OnStart" or
                "InstanceRemaining" or "InstanceNormalizedAge" or "OwnerDestroy" or "OnDestroy" or "Delay"))
            throw new InvalidDataException("Lifecycle and Spawn boundary nodes require a Spawnable Group package.");
        graph = PlainMaterials.Lower(ParticleAttributeLowering.Lower(graph)); // a package does it once, for the whole effect: later its graphs have numbered cards of the converter
        return CompileForPackage(graph, out renderConfiguration, resourceContext: resourceContext, options: options, lowerGpuEmission: false);
    }

    internal static VfxProgram CompileForPackage(GraphSnapshot graph,
        IReadOnlyDictionary<Guid, Guid>? signalTypeOverrides = null) =>
        CompileForPackage(graph, out _, signalTypeOverrides);

    internal static VfxProgram CompileForPackage(GraphSnapshot graph, out byte[] renderConfiguration,
        IReadOnlyDictionary<Guid, Guid>? signalTypeOverrides = null,
        IRenderResourceBindingContext? resourceContext = null, VfxCompileOptions? options = null,
        bool lowerGpuEmission = true)
    {
        // #270: the effect's F-Curve table defaults while its programs compile (a child scope keeps its root's).
        using var curveLut = CurveLutSettings.Use(graph.CurveLut ?? CurveLutSettings.Current);
        graph = VariableLowering.Lower(GroupExposedItems.Materialize(graph)); // done before for a package
        graph = CameraFollowLowering.Lower(EngineTextureWiring.Apply(InnerGameIoLowering.Lift(graph)));
        graph = RibbonRendererCompiler.BindDrawMatrices(DirectDrawSchema.Lower(OwnerMatrixLowering.Lower(graph)));
        ValidateForCompilation(graph);
        graph = RerouteLowering.Lower(graph);
        graph = TimeOutputLowering.Lower(graph);
        // Strip terminal observers before lowering; never run reachability pruning.
        if (options?.IncludePreviewDebugDraw != true) graph = PreviewDebugDraw.Strip(graph);
        graph = GroupExposedItems.Materialize(graph);
        ValidateForCompilation(graph);
        if (lowerGpuEmission) graph = ParticleEmissionLowering.Lower(graph, gpu: true);
        graph = TemporalValueSchema.Lower(graph);
        var lifeNodeId = graph.Nodes.SingleOrDefault(node => node.Kind.Value == "LifeTime")?.Id;
        var (loweredGameIo, gameIoPorts) = GameIoSchema.Lower(graph, options?.UsePreviewValues == true);
        graph = LowerLifecycle(loweredGameIo, lifeNodeId is not null);
        // The diagnostics travel as data; the editor turns them into its localized text (GraphTypeDiagnostics.Presenter).
        GraphTypeDiagnostics.Validate(graph);
        graph = ProceduralLowering.Lower(graph);
        graph = GroupBoundaryLowering.Lower(graph);
        if (lifeNodeId is { } lifeId)
            graph = graph with { Connections = graph.Connections.Concat(graph.Nodes
                .Where(node => node.Kind.Value is "LifecycleRuntimeRemaining" or "LifecycleRuntimeNormalizedAge")
                .Select(node => new GraphConnectionSnapshot(lifeId, node.Id, "duration"))).ToArray() };
        graph = PackNodeLowering.Lower(graph); // #328
        var matrixLowering = GraphPolymorphism.LowerWithOutputs(graph, typedMatrices: true);
        var matrixTypes = matrixLowering.MatrixTypes;
        graph = matrixLowering.Graph;
        gameIoPorts = gameIoPorts.Select(port =>
        {
            if (port.RuntimeNodeIds is not null) return port;
            if (port.Width != 16) return port with { RuntimeNodeIds = [port.NodeId] };
            if (!matrixLowering.Outputs.TryGetValue((port.NodeId, "value"), out var outputs) ||
                outputs.Count != 4)
                throw new InvalidDataException($"Matrix Game I/O port '{port.Name}' did not lower to four rows.");
            return port with { RuntimeNodeIds = outputs.Select(output => output.NodeId).ToArray() };
        }).ToArray();
        graph = RenderProgramBindings.LowerGpuBursts(graph);
        graph = GpuDiscontinuityLowering.ComposeRows(graph);
        renderConfiguration = RenderProgramBindings.CreateSceneForPackage(graph, 0, resourceContext, options);
        (graph, var branches) = BranchLowering.Lower(graph); // #361
        graph = SequenceSchema.Lower(graph);
        var nodes = Flatten(graph)
            .Where(node => node.Kind != GraphNodeKind.Comment && node.Kind != GraphNodeKind.GraphGroup &&
                !GpuParticleEditorService.IsGpu(node.Kind) &&
                !RibbonRendererCompiler.IsMetadata(node.Kind) &&
                !ProceduralResourceSchema.IsMetadata(node.Kind) &&
                !EngineCards.Is(node.Kind) && !VertexAnimationPins.Is(node.Kind) &&
                !RenderProgramBindings.IsRenderNode(node.Kind))
            .ToArray();
        if (nodes.Length > MaxInstructions) throw new InvalidDataException("Too many runtime nodes.");
        var byId = nodes.ToDictionary(node => node.Id);
        var definitions = GraphNodeDefinition.All.ToDictionary(item => item.Kind);
        // #144: one compile path for every program; matrix nodes compile as typed operations.
        return CompileWithCustomNodes(graph, nodes, definitions, gameIoPorts, signalTypeOverrides, branches, matrixTypes);
    }
}
