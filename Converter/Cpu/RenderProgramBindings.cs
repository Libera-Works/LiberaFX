using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Converter.Cpu;

public static class RenderProgramBindings
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);
    public static bool IsRenderNode(GraphNodeKind kind) => PreviewDebugDraw.IsDebugNode(kind) || RibbonRendererCompiler.IsNode(kind);

    internal static bool HasGpuDrawMatrix(GraphSnapshot graph)
    {
        var gpuIds = graph.Nodes.Where(node => GpuParticleEditorService.IsGpu(node.Kind)).Select(node => node.Id).ToHashSet();
        return graph.Connections.Any(edge => edge.TargetPortId is "drawMatrix" or "emitterMatrix" && gpuIds.Contains(edge.TargetNodeId)) ||
            graph.Nodes.Any(node => node.ChildGraph is { } child && !GpuParticleEditorService.IsGpu(node.Kind) &&
                HasGpuDrawMatrix(child));
    }

    internal static GraphSnapshot LowerGpuBursts(GraphSnapshot graph)
    {
        var nodes = graph.Nodes.Select(n => n.ChildGraph is { } child && !GpuParticleEditorService.IsGpu(n.Kind)
            ? n with { ChildGraph = LowerGpuBursts(child) } : n).ToList();
        var gpuNodes = nodes.Where(node => GpuParticleEditorService.IsGpu(node.Kind)).ToDictionary(n => n.Id);
        if (gpuNodes.Count == 0) return nodes.SequenceEqual(graph.Nodes) ? graph : graph with { Nodes = nodes.ToArray() };
        var edges = new List<GraphConnectionSnapshot>();
        var byTarget = graph.Connections.ToLookup(e => e.TargetNodeId);
        var counterDef = GraphNodeDefinition.All.Single(d => d.TypeName == "SignalToNumber");
        var composeDef = GraphNodeDefinition.All.Single(d => d.TypeName == "ComposeVector4");
        var captureDef = GraphNodeDefinition.All.Single(d => d.TypeName == "SignalCaptureVector4");
        static Guid DerivedId(string tag, Guid id) =>
            new(SHA256.HashData(Encoding.UTF8.GetBytes($"{tag}:{id:D}")).AsSpan(0, 16), true);

        foreach (var edge in graph.Connections)
        {
            if (gpuNodes.ContainsKey(edge.TargetNodeId) && edge.TargetPortId is "burstTrigger" or "burstCount")
                continue;
            edges.Add(edge);
        }
        foreach (var target in gpuNodes.Values)
        {
            var emissionTotal = target.Parameters?.SingleOrDefault(p => p.Id == "liberafxEmissionTotal");
            if (emissionTotal is not null)
            {
                var one = target.Parameters!.Single(p => p.Id == "liberafxEmissionOne");
                edges.Add(new(Guid.Parse(emissionTotal.Value.GetString()!), target.Id, "burstCounterNode"));
                edges.Add(new(Guid.Parse(one.Value.GetString()!), target.Id, "burstValueNode"));
                continue;
            }
            var burstEdges = byTarget[target.Id].Where(e => e.TargetPortId == "burstTrigger").ToArray();
            if (burstEdges.Length == 0) continue;
            var counterId = DerivedId("LiberaFx.gpu-burst-count.v1", target.Id);
            var vecId = DerivedId("LiberaFx.gpu-burst-vec.v1", target.Id);
            var captureId = DerivedId("LiberaFx.gpu-burst-value.v1", target.Id);
            var countDefault = target.Parameters?.FirstOrDefault(p => p.Id == "burstCount")?.Value is { } saved
                ? saved.Clone() : JsonSerializer.SerializeToElement(0d);
            nodes.Add(new(counterId, counterDef.Kind, $"{target.Name}: burst counter", target.X, target.Y,
                counterDef.PortType, counterDef.PortCategory,
                Parameters: [new(GraphLogicalSchema.ModeParameterId, $"enum:{GraphLogicalSchema.SignalToNumberModeTypeId:D}",
                    JsonSerializer.SerializeToElement(2))]));
            nodes.Add(new(vecId, composeDef.Kind, $"{target.Name}: burst count", target.X, target.Y,
                composeDef.PortType, composeDef.PortCategory,
                Parameters: [new("r", "float", countDefault)]));
            nodes.Add(new(captureId, captureDef.Kind, $"{target.Name}: burst value", target.X, target.Y,
                captureDef.PortType, captureDef.PortCategory));
            foreach (var burstEdge in burstEdges)
            {
                edges.Add(burstEdge with { TargetNodeId = counterId, TargetPortId = GraphLogicalSchema.SignalInput });
                edges.Add(burstEdge with { TargetNodeId = captureId, TargetPortId = GraphLogicalSchema.SignalInput });
            }
            var countEdge = byTarget[target.Id].SingleOrDefault(e => e.TargetPortId == "burstCount");
            if (countEdge is not null)
                edges.Add(countEdge with { TargetNodeId = vecId, TargetPortId = "r" });
            edges.Add(new(vecId, captureId, "value", "value"));
            edges.Add(new(counterId, target.Id, "burstCounterNode", GraphLogicalSchema.ValueOutput));
            edges.Add(new(captureId, target.Id, "burstValueNode", "value"));
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    public static byte[] CreateScene(GraphSnapshot graph, long programSequence,
        IRenderResourceBindingContext? resourceContext = null, VfxCompileOptions? options = null) =>
        CreateSceneCore(graph, programSequence, resourceContext, options, forPackage: false);

    internal static byte[] CreateProceduralScene(GraphSnapshot graph, long programSequence,
        IRenderResourceBindingContext? resourceContext = null, VfxCompileOptions? options = null) =>
        CreateSceneCore(graph, programSequence, resourceContext, options, forPackage: false, allowProceduralScene: true);

    internal static byte[] CreateSceneForPackage(GraphSnapshot graph, long programSequence,
        IRenderResourceBindingContext? resourceContext = null, VfxCompileOptions? options = null) =>
        CreateSceneCore(graph, programSequence, resourceContext, options, forPackage: true);

    private static byte[] CreateSceneCore(GraphSnapshot graph, long programSequence,
        IRenderResourceBindingContext? resourceContext, VfxCompileOptions? options, bool forPackage,
        bool allowProceduralScene = false)
    {
        if (!forPackage && CpuParticleCompilation.Contains(graph))
        {
            throw new NotSupportedException("CPU Particle rendering requires effect-package playback with matching updated SDK adapters.");
        }
        if (options?.IncludePreviewDebugDraw != true) graph = PreviewDebugDraw.Strip(graph);
        graph = EngineTextureWiring.Apply(graph);
        var generatedTextures = GpuProgramDeliveryService.GeneratedDrawBindings(graph);
        if (!forPackage && generatedTextures.Count != 0)
            throw new NotSupportedException("Generated draw textures require whole-effect package playback.");
        var generatedByNode = generatedTextures.ToLookup(binding => binding.NodeId);
        var mappedGenerated = generatedTextures.ToDictionary(binding => (binding.NodeId, binding.Slot, binding.Name, binding.MainTexture));
        var instanceScopes = CollectInstanceScopes(graph);
        graph = GroupExposedItems.Materialize(graph);
        graph = InnerGameIoLowering.Lift(graph);
        if (GameIoSchema.HasCurrentCamera(graph))
        {
            graph = GameIoSchema.Lower(graph).Graph;
        }
        graph = GraphPolymorphism.LowerWithOutputs(GroupBoundaryLowering.Lower(graph), typedMatrices: true).Graph;
        var nodes = Flatten(graph).ToDictionary(node => node.Id);
        var connections = Connections(graph).ToLookup(connection => connection.TargetNodeId);
        var proceduralResources = ProceduralProgramBindings.Resources(nodes, connections, instanceScopes);
        if (!forPackage && !allowProceduralScene && proceduralResources.Length != 0)
        {
            throw new NotSupportedException("Procedural resources require whole-effect package playback with updated SDK adapters.");
        }
        var renderNodes = new List<object>();
        // #155: Ribbon renderers travel with the other CPU renderers (cpuParticles[], kind "ribbon").
        var ribbonDraws = new List<object>();
        var gpuDrawTransforms = new List<object>();
        var gpuEmitterTransforms = new List<object>();
        var gpuBurstTriggers = new List<object>();
        var gpuSpawnRates = new List<object>();
        var gpuDiscontinuity = new List<object>();
        var gpuBirthSpread = new List<object>();
        foreach (var node in nodes.Values.Where(node => GpuParticleEditorService.IsGpu(node.Kind)))
        {
            if (options?.HiddenPreviewNodeIds?.Contains(node.Id) == true) continue;
            if (connections[node.Id].Any(edge => edge.TargetPortId == "emitterPosition"))
                throw new InvalidDataException("GPU Emitter Position is not supported. Connect an Emitter Matrix instead.");
            var spawnRate = connections[node.Id].SingleOrDefault(edge => edge.TargetPortId == "spawnRate");
            if (spawnRate is not null)
            {
                if (!forPackage) throw new InvalidDataException("A connected GPU spawn rate requires effect-package playback.");
                if (GpuParticleEditorService.ReadState(node).IsFluid)
                    throw new InvalidDataException("GPU spawn rate cannot drive a fluid simulation.");
                var source = nodes[spawnRate.SourceNodeId];
                var sourceDefinition = GraphNodeDefinition.Find(source.Kind)
                    ?? throw new InvalidDataException("GPU spawn rate source definition is missing.");
                var component = sourceDefinition.TypeName.StartsWith("BreakVector", StringComparison.Ordinal)
                    ? sourceDefinition.OutputPorts!.ToList().FindIndex(port => port.Id == spawnRate.SourcePortId) : 0;
                if (component is < 0 or > 3) throw new InvalidDataException("Invalid GPU spawn rate source component.");
                gpuSpawnRates.Add(new { nodeId = node.Id, sourceNodeId = source.Id, sourceComponent = component });
            }
            var burstCounter = connections[node.Id].SingleOrDefault(edge => edge.TargetPortId == "burstCounterNode");
            var burstValue = connections[node.Id].SingleOrDefault(edge => edge.TargetPortId == "burstValueNode");
            if (burstCounter is not null && burstValue is not null)
                gpuBurstTriggers.Add(new { nodeId = node.Id, countNodeId = burstCounter.SourceNodeId, valueNodeId = burstValue.SourceNodeId });
            var emitterBindings = connections[node.Id].Where(edge => edge.TargetPortId?.StartsWith("emitterRow", StringComparison.Ordinal) == true).ToArray();
            Guid[]? emitterRows = null; // #624: none is an emitter that stands still
            if (emitterBindings.Length != 0)
            {
                if (emitterBindings.Length != 4) throw new InvalidDataException("Emitter Matrix requires four rows.");
                emitterRows = Enumerable.Range(0, 4)
                    .Select(row => emitterBindings.Single(edge => edge.TargetPortId == $"emitterRow{row}").SourceNodeId).ToArray();
                gpuEmitterTransforms.Add(new { nodeId = node.Id, rowNodeIds = emitterRows });
            }
            // #437: the runtime spreads the births of these Emitter Rates over the step, along the way of the matrix.
            if (burstCounter is not null && !GpuParticleEditorService.ReadState(node).IsFluid && BirthSpreadSetting.Of(node) &&
                BirthSpreadLowering.Rates(nodes, connections, burstCounter.SourceNodeId) is { Count: > 0 } rates)
                gpuBirthSpread.Add(emitterRows is null ? (object)new { node = node.Id, rates } : new { node = node.Id, rows = emitterRows, rates });
            // #128: the Owner Discontinuity rows (GpuDiscontinuityLowering.ComposeRows): six FloatX4 values the engine
            // writes to the GPU Particle's FieldMappings rows 16-21 every frame.
            string[] discontinuityPorts = [GpuDiscontinuityLowering.Row0Port, GpuDiscontinuityLowering.Row1Port,
                "discontinuityDeltaRow0", "discontinuityDeltaRow1", "discontinuityDeltaRow2", "discontinuityDeltaRow3"];
            var discontinuityRows = discontinuityPorts.Select(port =>
                connections[node.Id].SingleOrDefault(edge => edge.TargetPortId == port)?.SourceNodeId).ToArray();
            if (discontinuityRows[0] is not null)
            {
                if (!forPackage) throw new InvalidDataException("GPU Owner Discontinuity requires effect-package playback.");
                if (discontinuityRows.Any(row => row is null))
                    throw new InvalidDataException($"GPU Particle '{node.Name}' has an incomplete Owner Discontinuity binding.");
                gpuDiscontinuity.Add(new { nodeId = node.Id, rowNodeIds = discontinuityRows });
            }
            var bindings = connections[node.Id].Where(edge =>
                edge.TargetPortId?.StartsWith("drawRow", StringComparison.Ordinal) == true).ToArray();
            if (bindings.Length == 0)
            {
                continue;
            }
            if (bindings.Length != 4)
            {
                throw new InvalidDataException($"GPU Draw Matrix on node '{node.Id}' does not have four row bindings.");
            }
            var rowNodeIds = Enumerable.Range(0, 4)
                .Select(row => bindings.Single(edge => edge.TargetPortId == $"drawRow{row}").SourceNodeId)
                .ToArray();
            gpuDrawTransforms.Add(new { nodeId = node.Id, rowNodeIds });
        }
        foreach (var node in nodes.Values.Where(node => IsRenderNode(node.Kind)))
        {
            if (options?.HiddenPreviewNodeIds?.Contains(node.Id) == true) continue;
            var localPath = instanceScopes.GetValueOrDefault(node.Id) ?? Array.Empty<Guid>();
            var instancePath = resourceContext?.GetInstancePath(node.Id, localPath) ?? localPath;
            // W6-2: a Ribbon renderer of GPU particles travels with the GPU program (GpuProgramDelivery.TopologyDraws).
            if (RibbonRendererCompiler.IsGpuTopology(node)) continue;
            if (RibbonRendererCompiler.IsNode(node.Kind))
            {
                if (ribbonDraws.Count >= 128)
                {
                    throw new InvalidDataException("A render scope supports at most 128 draws." + LimitRegistry.Cite("render-scope-draws"));
                }
                ribbonDraws.Add(RibbonRendererCompiler.CreateDraw(node, nodes, connections, resourceContext, instancePath,
                    generatedByNode[node.Id].Any(binding => binding.MainTexture), instanceScopes));
                continue;
            }
            if (PreviewDebugDraw.IsDebugNode(node.Kind))
            {
                if (!PreviewDebugDraw.Enabled(node)) continue;
                if (renderNodes.Count >= 128) throw new InvalidDataException("A render scope supports at most 128 draws." + LimitRegistry.Cite("render-scope-draws"));
                renderNodes.Add(PreviewDebugDraw.CreateDraw(node, nodes, connections, resourceContext, instancePath));
                continue;
            }
        }
            var bytes = gpuDrawTransforms.Count == 0
                ? JsonSerializer.SerializeToUtf8Bytes(
                    new { type = "render_config", programSequence, nodes = renderNodes }, JsonOptions)
                : JsonSerializer.SerializeToUtf8Bytes(
                    new { type = "render_config", programSequence, nodes = renderNodes, gpuDrawTransforms }, JsonOptions);
            if (ribbonDraws.Count != 0)
            {
                var document = JsonNode.Parse(bytes)!;
                document["cpuParticles"] = JsonSerializer.SerializeToNode(ribbonDraws, JsonOptions);
                bytes = JsonSerializer.SerializeToUtf8Bytes(document, JsonOptions);
            }
            if (gpuEmitterTransforms.Count != 0)
            {
                var document = JsonNode.Parse(bytes)!;
                document["gpuEmitterTransforms"] = JsonSerializer.SerializeToNode(gpuEmitterTransforms, JsonOptions);
                bytes = JsonSerializer.SerializeToUtf8Bytes(document, JsonOptions);
            }
            if (gpuBurstTriggers.Count != 0)
            {
                var document = JsonNode.Parse(bytes)!;
                document["gpuBurstTriggers"] = JsonSerializer.SerializeToNode(gpuBurstTriggers, JsonOptions);
                bytes = JsonSerializer.SerializeToUtf8Bytes(document, JsonOptions);
            }
            if (gpuDiscontinuity.Count != 0)
            {
                var document = JsonNode.Parse(bytes)!;
                document["gpuDiscontinuity"] = JsonSerializer.SerializeToNode(gpuDiscontinuity, JsonOptions);
                bytes = JsonSerializer.SerializeToUtf8Bytes(document, JsonOptions);
            }
            if (gpuBirthSpread.Count != 0)
            {
                var document = JsonNode.Parse(bytes)!;
                document["gpuBirthSpread"] = JsonSerializer.SerializeToNode(gpuBirthSpread, JsonOptions);
                bytes = JsonSerializer.SerializeToUtf8Bytes(document, JsonOptions);
            }
            if (gpuSpawnRates.Count != 0)
            {
                var document = JsonNode.Parse(bytes)!;
                document["gpuSpawnRates"] = JsonSerializer.SerializeToNode(gpuSpawnRates, JsonOptions);
                bytes = JsonSerializer.SerializeToUtf8Bytes(document, JsonOptions);
            }
            if (proceduralResources.Length != 0)
            {
                var document = JsonNode.Parse(bytes)!;
                document["proceduralResources"] = JsonSerializer.SerializeToNode(proceduralResources, JsonOptions);
                bytes = JsonSerializer.SerializeToUtf8Bytes(document, JsonOptions);
            }
            if (generatedTextures.Count != 0)
            {
                var document = JsonNode.Parse(bytes)!;
                foreach (var draw in document["nodes"]!.AsArray().Concat(document["cpuParticles"]?.AsArray() ?? []))
                {
                    var id = draw!["nodeId"]!.GetValue<Guid>();
                    var bindings = generatedByNode[id].Select(binding => mappedGenerated[(binding.NodeId, binding.Slot, binding.Name, binding.MainTexture)]).ToArray();
                    if (bindings.Length == 0) continue;
                    draw["generatedTextures"] = JsonSerializer.SerializeToNode(bindings, JsonOptions);
                }
                bytes = JsonSerializer.SerializeToUtf8Bytes(document, JsonOptions);
            }
            if (bytes.Length > 4 * 1024 * 1024)
                throw new InvalidDataException("Render configuration exceeds the 4 MiB engine payload limit." + LimitRegistry.Cite("render-config-size"));
            return bytes;
        }

    private static IReadOnlyDictionary<Guid, IReadOnlyList<Guid>> CollectInstanceScopes(GraphSnapshot graph)
    {
        var result = new Dictionary<Guid, IReadOnlyList<Guid>>();
        void Visit(GraphSnapshot current, IReadOnlyList<Guid> scope)
        {
            foreach (var node in current.Nodes)
            {
                if (!result.TryAdd(node.Id, scope))
                    throw new InvalidDataException($"Graph contains duplicate node ID '{node.Id}'.");
                if (node.ChildGraph is { } child && !GpuParticleEditorService.IsGpu(node.Kind) &&
                    !CpuParticleSchema.HasChild(node.Kind) &&
                    node.Kind != GraphNodeKind.SpawnableGroup)
                    Visit(child, ResourceIdentityScope.Child(scope, node.Id));
            }
        }
        Visit(graph, Array.Empty<Guid>());
        return result;
    }

    private static IEnumerable<GraphNodeSnapshot> Flatten(GraphSnapshot graph) => graph.Nodes.SelectMany(node =>
        node.Kind == GraphNodeKind.SpawnableGroup ? Array.Empty<GraphNodeSnapshot>() :
        !GpuParticleEditorService.IsGpu(node.Kind) && !CpuParticleSchema.HasChild(node.Kind) &&
        node.ChildGraph is { } child ? Flatten(child) : new[] { node });
    private static IEnumerable<GraphConnectionSnapshot> Connections(GraphSnapshot graph) =>
        graph.Connections.Concat(graph.Nodes.Where(node => node.ChildGraph is not null &&
            !GpuParticleEditorService.IsGpu(node.Kind) && !CpuParticleSchema.HasChild(node.Kind) &&
            node.Kind != GraphNodeKind.SpawnableGroup).SelectMany(node => Connections(node.ChildGraph!)));
}
