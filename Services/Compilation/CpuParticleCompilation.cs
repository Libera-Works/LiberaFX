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

namespace LiberaFx.Services.Compilation;

/// <summary>Compiles normal CPU VM programs, not the GPU language. Stage UUIDs remain document state.</summary>
public static class CpuParticleCompilation
{
    private static readonly Guid SpriteDrawTypeId = new("7c7e1000-2521-4bdb-b8a0-210000000004");
    private static readonly Guid SpriteAnimationDrawTypeId = new("7c7e1000-2521-4bdb-b8a0-210000000064");

    public static GraphSnapshot LowerEmitters(GraphSnapshot graph)
    {
        var counters = new Dictionary<Guid, Guid>();
        var nodes = new List<GraphNodeSnapshot>();
        foreach (var original in graph.Nodes)
        {
            var node = original with { ChildGraph = original.ChildGraph is { } child ? LowerEmitters(child) : null };
            if (CpuParticleSchema.Name(node.Kind) != "EmitterBurst")
            {
                nodes.Add(node);
                continue;
            }
            var count = Parameter(node, "count").GetDouble();
            if (!double.IsFinite(count) || count < 0 || count > uint.MaxValue || Math.Truncate(count) != count)
            {
                throw new InvalidDataException("Emitter Burst count must be an exact nonnegative UInt32.");
            }
            var id = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.Burst.v1:{node.Id:D}")).AsSpan(0, 16), true);
            counters.Add(node.Id, id);
            nodes.Add(new(id, new(GraphLogicalSchema.SignalToNumberTypeId.ToString("D")), node.Name + " counter",
                node.X, node.Y, "Float", GraphPortCategory.Parameter, Parameters:
                [new("mode", $"enum:{GraphLogicalSchema.SignalToNumberModeTypeId:D}", JsonSerializer.SerializeToElement(2))]));
            nodes.Add(node with { Kind = GraphNodeKind.Multiply, Parameters =
                [new("a", "float", JsonSerializer.SerializeToElement(0d)), new("b", "float", JsonSerializer.SerializeToElement(count))] });
        }
        return graph with { Nodes = nodes, Connections = graph.Connections.Select(edge => edge with
        {
            TargetNodeId = counters.GetValueOrDefault(edge.TargetNodeId, edge.TargetNodeId),
            TargetPortId = counters.ContainsKey(edge.TargetNodeId) ? "signal" : edge.TargetPortId,
            SourcePortId = counters.ContainsKey(edge.SourceNodeId) ? null : edge.SourcePortId
        }).Concat(counters.Select(pair => new GraphConnectionSnapshot(pair.Value, pair.Key, "a", "value"))).ToArray() };
    }
    private sealed record Io(byte Kind, int Width, Guid NodeId, Guid RootId, int Component);
    public static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node => CpuParticleSchema.IsContainer(node.Kind) ||
        node.ChildGraph is { } child && !CpuParticleSchema.HasChild(node.Kind) && Contains(child));
    public static IEnumerable<GraphNodeSnapshot> Systems(GraphSnapshot graph) => graph.Nodes.SelectMany(node =>
        CpuParticleSchema.IsContainer(node.Kind) ? new[] { node } :
        node.Kind != GraphNodeKind.SpawnableGroup && node.ChildGraph is { } child &&
        !GpuParticleEditorService.IsGpu(node.Kind) ? Systems(child) : Array.Empty<GraphNodeSnapshot>());

    public static (GraphSnapshot Graph, byte[] Payload, IReadOnlyDictionary<Guid, Guid> SignalTypes) Lower(
        GraphSnapshot original, IRenderResourceBindingContext? resources, VfxCompileOptions? options)
    {
        ParticleTopology.RejectUnsupported(original);
        CpuParticleSchema.ValidateContext(original);
        var graph = TemporalValueSchema.Lower(ParticleEmissionLowering.Lower(GroupBoundaryLowering.Lower(original), gpu: false));
        var systems = graph.Nodes.Where(node => CpuParticleSchema.IsContainer(node.Kind)).ToArray();
        if (systems.Length == 0)
        {
            return (graph, [], new Dictionary<Guid, Guid>());
        }
        var emitterRows = new Dictionary<Guid, Guid[]>();
        foreach (var system in systems)
        {
            var binding = CpuEmitterMatrixLowering.Bind(graph, system);
            graph = binding.Graph;
            emitterRows[system.Id] = binding.Rows;
            graph = CpuEmitterMatrixLowering.Bind(graph, system, "draw").Graph;
        }
        var nodes = graph.Nodes.Where(node => !CpuParticleSchema.IsContainer(node.Kind)).ToList();
        var ids = systems.Select(node => node.Id).ToHashSet();
        var edges = graph.Connections.Where(edge => !ids.Contains(edge.SourceNodeId) && !ids.Contains(edge.TargetNodeId)).ToList();
        var types = new Dictionary<Guid, Guid>();
        foreach (var system in systems)
        {
            var burstEdges = graph.Connections.Where(edge => edge.TargetNodeId == system.Id && edge.TargetPortId == "burstTrigger").ToArray();
            if (burstEdges.Length == 0) continue;
            var burstNodeId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.BurstNode.v1:{system.Id:D}")).AsSpan(0, 16), true);
            var burstTypeBytes = system.Id.ToByteArray(bigEndian: true);
            burstTypeBytes[0] ^= 0x4c; burstTypeBytes[1] ^= 0x42; burstTypeBytes[2] ^= 0x46; burstTypeBytes[3] ^= 0x58;
            var burstTypeId = new Guid(burstTypeBytes, bigEndian: true);
            var burstCountDefault = system.Parameters?.FirstOrDefault(p => p.Id == "burstCount")?.Value is { } savedCount
                ? savedCount.Clone() : JsonSerializer.SerializeToElement(0d);
            nodes.Add(new GraphNodeSnapshot(burstNodeId, new GraphNodeKind("CpuParticleBurst"), "CPU Burst", system.X, system.Y,
                "Signal", GraphPortCategory.Signal, Parameters: [new("burstCount", "float", burstCountDefault)]));
            types.Add(burstNodeId, burstTypeId);
            foreach (var burstEdge in burstEdges)
                edges.Add(burstEdge with { TargetNodeId = burstNodeId, TargetPortId = "signal" });
            var countEdge = graph.Connections.SingleOrDefault(edge => edge.TargetNodeId == system.Id && edge.TargetPortId == "burstCount");
            if (countEdge is not null)
                edges.Add(countEdge with { TargetNodeId = burstNodeId, TargetPortId = "burstCount" });
        }
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream, Encoding.UTF8, true);
        var dynamicRate = systems.Any(system => graph.Connections.Any(edge =>
            edge.TargetNodeId == system.Id && edge.TargetPortId == "rate"));
        var hostEmission = systems.Any(s => s.Parameters?.Any(p => p.Id == "liberafxEmissionCanContinue") == true);
        var world = options?.WorldFields ?? WorldFieldTable.Empty;
        var worldFields = !world.IsEmpty || systems.Any(system => GraphLayers.ReadTags(system).Count > 0);
        // v5 carries tags and the Field table; it implies the v3 and v4 fields.
        if (worldFields) hostEmission = true;
        writer.Write(worldFields ? 5u : hostEmission ? 4u : dynamicRate ? 3u : 2u);
        writer.Write(systems.Length);
        foreach (var system in systems)
        {
            if (Parameter(system, "outputReduction").GetString() is not ("None" or "LastById"))
            {
                throw new InvalidDataException("CPU output reduction must be None or LastById.");
            }
            GuidId(writer, system.Id);
            var capacity = Integer(system, "capacity", 1, 1_000_000);
            var queueCapacity = Integer(system, "queueCapacity", 1, 1_000_000);
            var seed = Number(system, "seed");
            if (seed < 0 || seed > uint.MaxValue || Math.Truncate(seed) != seed)
            {
                throw new InvalidDataException("CPU Particle Seed must be an exact UInt32.");
            }
            writer.Write(capacity);
            writer.Write((uint)seed);
            writer.Write(queueCapacity);
            var rate = Number(system, "rate");
            if (rate < 0)
            {
                throw new InvalidDataException("CPU Particle rate must be nonnegative.");
            }
            writer.Write(rate);
            writer.Write(Integer(system, "burst", 0, capacity));
            writer.Write(0d);
            var emission = graph.Connections.SingleOrDefault(edge => edge.TargetNodeId == system.Id && edge.TargetPortId == "emitted");
            GuidId(writer, emission?.SourceNodeId ?? Guid.Empty);
            writer.Write(emission is null ? 0 : Component(graph, emission));
            var stageEntries = new[] { "CpuParticleSpawn", "CpuParticleUpdate" }.Select(stageName =>
            {
                var stage = system.ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == stageName);
                var stageGraph = RerouteLowering.Lower(stage.ChildGraph!);
                var entry = stageGraph.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent").ToArray();
                if (entry.Length > 1)
                {
                    throw new InvalidDataException("Each CPU stage supports one Stage Event entry.");
                }
                if (stageGraph.Nodes.Any(node => node.Kind.Value is "OnStart" or "OnDestroy" or "OwnerDestroy" or "LifeTime" or "Delay"))
                {
                    throw new InvalidDataException("Use CPU Stage Event and particle Life. Deferred lifecycle continuations are not supported inside CPU particle kernels.");
                }
                var flattened = GroupBoundaryLowering.Lower(stageGraph);
                if (stageName == "CpuParticleSpawn" && flattened.Nodes.Any(node =>
                        CpuParticleSchema.Name(node.Kind) is "CpuParticlePathPosition" or "CpuParticlePathScalar" or "CpuParticlePathBool"))
                {
                    // A spawning particle is not on the start-of-step path yet.
                    throw new InvalidDataException("Particle Path Position is available only in the CPU Update stage; a particle joins the path in the step after its birth.");
                }
                var loweredAttrs = LowerAttributeStageNodes(LowerWorldFields(LowerRibbonFields(flattened, systems, system), world));
                return (Stage: stage, StageGraph: stageGraph, Entry: entry, LoweredAttrs: loweredAttrs);
            }).ToArray();
            var customCount = 0;
            foreach (var entryItem in stageEntries)
            {
                foreach (var node in entryItem.LoweredAttrs.Nodes)
                {
                    var name = CpuParticleSchema.Name(node.Kind);
                    if (name is "CpuParticleCustomRead" or "CpuParticleCustomWrite" ||
                        (name == "CpuParticleReadByIdScalar" && (int)Math.Round(Number(node, "attr")) == 7))
                    {
                        var slot = Integer(node, "slot", 0, 1_000_000);
                        if (slot + 1 > customCount) customCount = slot + 1;
                    }
                }
            }
            writer.Write((uint)customCount);
            if (dynamicRate || hostEmission)
            {
                var rateEdge = graph.Connections.SingleOrDefault(edge =>
                    edge.TargetNodeId == system.Id && edge.TargetPortId == "rate");
                if (rateEdge is not null && emission is not null)
                    throw new InvalidDataException("CPU Particle cannot use both rate and emitted inputs.");
                if (rateEdge is not null && ids.Contains(rateEdge.SourceNodeId))
                    throw new InvalidDataException("CPU Particle rate must come from an ordinary outer Float node.");
                var component = rateEdge is null ? 0 : Component(graph, rateEdge);
                if (component is < 0 or > 3)
                    throw new InvalidDataException("Invalid CPU Particle rate source component.");
                GuidId(writer, rateEdge?.SourceNodeId ?? Guid.Empty);
                writer.Write(component);
            }
            if (hostEmission)
                writer.Write(system.Parameters?.SingleOrDefault(p => p.Id == "liberafxEmissionCanContinue")?.Value.GetBoolean() ?? true);
            foreach (var (stage, stageGraph, entry, loweredAttrs) in stageEntries)
            {
                var io = new List<Io>();
                foreach (var boundary in stageGraph.Nodes.Where(node => CpuParticleSchema.IsBoundary(node.Kind)))
                {
                    if (CpuParticleSchema.Name(boundary.Kind) == "CpuParticleInputMesh") continue;
                    var input = CpuParticleSchema.IsInput(boundary.Kind);
                    var signal = boundary.PortCategory == GraphPortCategory.Signal;
                    var edge = input
                        ? graph.Connections.SingleOrDefault(edge => edge.TargetNodeId == system.Id &&
                            edge.TargetPortId == CpuParticleSchema.PortId(boundary.Id))
                        : graph.Connections.SingleOrDefault(edge => edge.SourceNodeId == system.Id &&
                            edge.SourcePortId == CpuParticleSchema.PortId(boundary.Id));
                    var rootId = edge is null ? Guid.Empty : input ? edge.SourceNodeId : boundary.Id;
                    if (edge is not null && (ids.Contains(edge.SourceNodeId) && input || ids.Contains(edge.TargetNodeId) && !input))
                    {
                        throw new InvalidDataException("Connect CPU systems through ordinary outer Property/Signal nodes; direct cross-system boundary links are not supported.");
                    }
                    if (!input && signal && edge is not null)
                    {
                        // The CPU payload dispatches by entry UUID. Let a regular VM
                        // edge from that entry encode the destination's named input slot.
                        rootId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes(
                            $"LiberaFx.Cpu.OutputSignal.v1:{system.Id:D}:{boundary.Id:D}")).AsSpan(0, 16), true);
                        nodes.Add(ValueNode(boundary, GraphNodeKind.Signal) with { Id = rootId });
                        edges.Add(edge with { SourceNodeId = rootId, SourcePortId = null });
                    }
                    if (input && signal)
                    {
                        if (CpuParticleSchema.Name(stage.Kind) == "CpuParticleSpawn")
                        {
                            throw new InvalidDataException("Place external Input Signal in Update; Spawn executes once and is not an ongoing event scope.");
                        }
                        nodes.Add(ValueNode(boundary, GraphNodeKind.Signal));
                        types.Add(boundary.Id, boundary.Id);
                        if (edge is not null)
                        {
                            edges.Add(edge with { TargetNodeId = boundary.Id, TargetPortId = null });
                        }
                    }
                    if (!input && !signal && edge is not null)
                    {
                        var reduction = Parameter(system, "outputReduction").GetString();
                        if (reduction != "LastById")
                        {
                            throw new InvalidDataException("Many particles cannot implicitly overwrite one outer Property. Select explicit Output reduction 'LastById', or consume identity-bearing CPU events in the host.");
                        }
                        nodes.Add(ValueNode(boundary, ValueKind(boundary.PortType)));
                        edges.Add(edge with { SourceNodeId = boundary.Id, SourcePortId = null });
                    }
                    io.Add(new((byte)(signal ? input ? 2 : 3 : input ? 0 : 1),
                        signal ? 0 : SpawnableGroupSchema.InputWidth(boundary.PortType), boundary.Id, rootId,
                        input && edge is not null && !signal ? Component(graph, edge) : 0));
                }
                var lowered = CpuEmitterMatrixLowering.TransformShapes(
                    LowerBoundaries(loweredAttrs), stage.Id,
                    emitterRows[system.Id], out var matrixBindings, system);
                io.AddRange(matrixBindings.Select(binding => new Io(0, 4, binding.Inner, binding.Outer, 0)));
                if (dynamicRate && graph.Connections.SingleOrDefault(edge =>
                        edge.TargetNodeId == system.Id && edge.TargetPortId == "rate") is { } rateInput)
                {
                    foreach (var emitter in loweredAttrs.Nodes.Where(node =>
                        CpuParticleSchema.Name(node.Kind) == "CpuParticleEmitterInput" &&
                        loweredAttrs.Connections.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == "rate")))
                    {
                        var inner = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes(
                            $"LiberaFx.cpu-emitter.v1:{emitter.Id:D}:emitter-in-rate")).AsSpan(0, 16), true);
                        io.Add(new Io(0, 1, inner, rateInput.SourceNodeId, Component(graph, rateInput)));
                    }
                }
                var program = VfxProgram.CompileForPackage(lowered, out var render, resourceContext: resources, options: options);
                if (render.Length != 0 && lowered.Nodes.Any(node => RenderProgramBindings.IsRenderNode(node.Kind)))
                {
                    throw new InvalidDataException("Particle stage graphs cannot contain Draw nodes; use CpuParticleSpriteDraw in the container.");
                }
                GuidId(writer, entry.SingleOrDefault()?.Id ?? Guid.Empty);
                if (io.Count == 0 && options?.OptimizeCpuParticleKernels != false && options?.IncludePreviewDebugDraw != true)
                    program = program.OptimizeCpuKernel();
                var bytes = program.ToPackageBinary();
                writer.Write(bytes.Length);
                writer.Write(bytes);
                writer.Write(io.Count);
                foreach (var port in io)
                {
                    writer.Write(port.Kind);
                    writer.Write(port.Width);
                    GuidId(writer, port.NodeId);
                    GuidId(writer, port.RootId);
                    writer.Write(port.Component);
                }
            }
            var inputMeshNodes = system.ChildGraph!.Nodes.Where(stage => CpuParticleSchema.IsStage(stage.Kind))
                .SelectMany(stage => stage.ChildGraph!.Nodes)
                .Where(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleInputMesh").ToArray();
            if (inputMeshNodes.Length > 1)
                throw new InvalidDataException("CPU Particle supports at most one Particle Input Mesh per system.");
            var meshEdge = inputMeshNodes.Length == 1
                ? graph.Connections.SingleOrDefault(edge => edge.TargetNodeId == system.Id &&
                    edge.TargetPortId == CpuParticleSchema.PortId(inputMeshNodes[0].Id))
                : graph.Connections.SingleOrDefault(edge => edge.TargetNodeId == system.Id && edge.TargetPortId == "emitterMesh");
            bool GraphNeedsMesh(GraphSnapshot g)
            {
                var emitterInputIds = g.Nodes.Where(n => CpuParticleSchema.Name(n.Kind) == "CpuParticleEmitterInput").Select(n => n.Id).ToHashSet();
                return g.Nodes.Any(n => CpuParticleSchema.Name(n.Kind) is
                        "CpuParticleGetMeshInfo" or "CpuParticleInputMesh" or
                        "CpuParticleMeshPosition" or "CpuParticleMeshNormal" or "CpuParticleMeshUV" or "CpuParticleMeshColor" or
                        "CpuParticleMeshVertexPosition" or "CpuParticleMeshVertexNormal" or "CpuParticleMeshVertexUV" or "CpuParticleMeshVertexColor" or
                        "CpuParticleMeshVertexCount" or "CpuParticleMeshTriangleCount" ||
                        n.ChildGraph is { } cg && GraphNeedsMesh(cg)) ||
                    g.Connections.Any(e => emitterInputIds.Contains(e.SourceNodeId) && e.SourcePortId is
                        "vertexCount" or "triangleCount" or "meshPosition" or "meshNormal" or "meshUv" or "meshVertexPosition" or "meshVertexNormal");
            }
            var needsMesh = system.ChildGraph!.Nodes.Where(stage => CpuParticleSchema.IsStage(stage.Kind))
                .Any(stage => GraphNeedsMesh(stage.ChildGraph!));
            if (needsMesh && meshEdge is null)
                throw new InvalidDataException("Connect a Procedural Model to CPU Particle's Emitter Mesh before using mesh sampling nodes.");
            byte[] definition = [];
            if (meshEdge is not null)
            {
                var mesh = graph.Nodes.Single(node => node.Id == meshEdge.SourceNodeId);
                var modelDefinition = GraphNodeDefinition.Find(mesh.Kind)!;
                if (ProceduralResourceSchema.Name(mesh.Kind) != "ProceduralModel")
                    throw new InvalidDataException("Emitter Mesh currently requires a Procedural Model.");
                if (graph.Connections.Any(edge => edge.TargetNodeId == mesh.Id))
                    throw new InvalidDataException("Mesh emission currently supports procedural Flow settings and time animation; connected Flow parameters are not yet supported.");
                definition = Convert.FromBase64String(ProceduralDefinitionWriter.Encode("ProceduralModel",
                    ProceduralResourceSchema.ReadEffective(modelDefinition, mesh.Parameters), mesh,
                    graph.Connections.ToLookup(edge => edge.TargetNodeId)));
            }
            writer.Write(definition.Length);
            writer.Write(definition);
            if (worldFields) WorldFieldTable.WriteTags(writer, world.SystemTags(system));
        }
        if (worldFields) world.WriteFields(writer);
        writer.Flush();
        return (graph with { Nodes = nodes, Connections = edges }, stream.ToArray(), types);
    }

    // Ribbon Field (#82): another CPU Particle system in this scope, its
    // particles joined in birth order, is a polyline this particle samples.
    // Each connected output becomes one hidden runtime read that carries the
    // source system's payload index; the runtime reads the start-of-frame ribbon.
    private static GraphSnapshot LowerRibbonFields(GraphSnapshot graph, IReadOnlyList<GraphNodeSnapshot> systems, GraphNodeSnapshot self)
    {
        var fields = graph.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleRibbonField").ToArray();
        if (fields.Length == 0) return graph;
        var nodes = graph.Nodes.Where(node => !fields.Contains(node)).ToList();
        var connections = graph.Connections.ToList();
        var definition = GraphNodeDefinition.Find(new("CpuParticleRibbonFieldScalar"))!;
        foreach (var field in fields)
        {
            var name = field.Parameters?.FirstOrDefault(parameter => parameter.Id == "source")?.Value is { ValueKind: JsonValueKind.String } value
                ? value.GetString() ?? "" : "";
            var matches = systems.Select((system, index) => (system, index))
                .Where(item => string.Equals(item.system.Name, name, StringComparison.Ordinal)).ToArray();
            if (string.IsNullOrWhiteSpace(name) || matches.Length != 1)
                throw new InvalidDataException($"Ribbon Field '{field.Name}' needs the name of exactly one CPU Particle system in the same scope; '{name}' matches {matches.Length}.");
            if (matches[0].system.Id == self.Id)
                throw new InvalidDataException($"Ribbon Field '{field.Name}' must read another CPU Particle system, not its own.");
            var radius = field.Parameters?.FirstOrDefault(parameter => parameter.Id == "radius")?.Value is { ValueKind: JsonValueKind.Number } r
                ? r.GetDouble() : 1d;
            if (!(radius > 0) || !double.IsFinite(radius))
                throw new InvalidDataException($"Ribbon Field '{field.Name}' Radius must be positive.");
            var radiusEdges = connections.Where(edge => edge.TargetNodeId == field.Id && edge.TargetPortId == "radius").ToArray();
            foreach (var edge in radiusEdges) connections.Remove(edge);
            var readers = new Dictionary<string, Guid>(StringComparer.Ordinal);
            foreach (var edge in connections.Where(edge => edge.SourceNodeId == field.Id).ToArray())
            {
                var port = edge.SourcePortId ?? "influence";
                if (!readers.TryGetValue(port, out var reader))
                {
                    var kind = port switch
                    {
                        "inside" => 0, "influence" => 1, "distance" => 2, "along" => 3,
                        _ => throw new InvalidDataException($"Unknown Ribbon Field output '{port}'.")
                    };
                    reader = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.RibbonField.v1:{field.Id:D}:{port}")).AsSpan(0, 16), true);
                    readers[port] = reader;
                    nodes.Add(new GraphNodeSnapshot(reader, definition.Kind, definition.Name, field.X, field.Y,
                        definition.PortType, definition.PortCategory, Parameters:
                        [
                            new("kind", "int", JsonSerializer.SerializeToElement(kind)),
                            new("source", "int", JsonSerializer.SerializeToElement(matches[0].index)),
                            new("radius", "float", JsonSerializer.SerializeToElement(radius))
                        ]));
                    connections.AddRange(radiusEdges.Select(input => input with { TargetNodeId = reader }));
                }
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = reader, SourcePortId = "value" };
            }
            connections.RemoveAll(edge => edge.SourceNodeId == field.Id || edge.TargetNodeId == field.Id);
        }
        return graph with { Nodes = nodes, Connections = connections };
    }

    // World Field (#82 W2): reads a Field of this effect's Field graph by name.
    // Each connected output becomes one hidden runtime read carrying the Field's
    // table index and which value it wants (vectors use the Vector3 read).
    private static GraphSnapshot LowerWorldFields(GraphSnapshot graph, WorldFieldTable world)
    {
        var fields = graph.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleWorldField").ToArray();
        if (fields.Length == 0) return graph;
        var nodes = graph.Nodes.Where(node => !fields.Contains(node)).ToList();
        var connections = graph.Connections.ToList();
        var scalar = GraphNodeDefinition.Find(new("CpuParticleWorldFieldScalar"))!;
        var vector = GraphNodeDefinition.Find(new("CpuParticleWorldFieldVec3"))!;
        foreach (var field in fields)
        {
            var name = field.Parameters?.FirstOrDefault(parameter => parameter.Id == "field")?.Value is { ValueKind: JsonValueKind.String } value
                ? value.GetString()?.Trim() ?? "" : "";
            if (name.Length == 0) throw new InvalidDataException($"World Field '{field.Name}' needs the name of a Field from this effect's Field graph.");
            var index = world.IndexOf(name, field.Name);
            var readers = new Dictionary<string, Guid>(StringComparer.Ordinal);
            foreach (var edge in connections.Where(edge => edge.SourceNodeId == field.Id).ToArray())
            {
                var port = edge.SourcePortId ?? "influence";
                if (!readers.TryGetValue(port, out var reader))
                {
                    var (kind, isVector) = port switch
                    {
                        "influence" => (0, false), "inside" => (1, false), "distance" => (2, false), "count" => (3, false),
                        "direction" => (4, true), "nearest" => (7, true), "force" => (10, true),
                        _ => throw new InvalidDataException($"Unknown World Field output '{port}'.")
                    };
                    var definition = isVector ? vector : scalar;
                    reader = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.WorldField.v1:{field.Id:D}:{port}")).AsSpan(0, 16), true);
                    readers[port] = reader;
                    nodes.Add(new GraphNodeSnapshot(reader, definition.Kind, definition.Name, field.X, field.Y,
                        definition.PortType, definition.PortCategory, Parameters:
                        [
                            new("kind", "int", JsonSerializer.SerializeToElement(kind)),
                            new("field", "int", JsonSerializer.SerializeToElement(index))
                        ]));
                }
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = reader, SourcePortId = "value" };
            }
            connections.RemoveAll(edge => edge.SourceNodeId == field.Id || edge.TargetNodeId == field.Id);
        }
        return graph with { Nodes = nodes, Connections = connections };
    }

    private static GraphSnapshot LowerAttributeStageNodes(GraphSnapshot graph)
    {
        var inputStageNodes = graph.Nodes
            .Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput")
            .ToDictionary(node => node.Id);
        var outputStageNodes = graph.Nodes
            .Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput")
            .ToDictionary(node => node.Id);
        var readByIdNodes = graph.Nodes
            .Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleReadById")
            .ToDictionary(node => node.Id);
        var integrateNodes = graph.Nodes
            .Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleIntegrateMotion")
            .ToDictionary(node => node.Id);
        var neighborNodes = graph.Nodes
            .Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleNeighbors")
            .ToDictionary(node => node.Id);
        var pathNodes = graph.Nodes
            .Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticlePathPosition")
            .ToDictionary(node => node.Id);
        var normalEdges = graph.Connections
            .Where(edge => edge.SourcePortId == "normal" &&
                           graph.Nodes.Any(n => n.Id == edge.SourceNodeId &&
                                                CpuParticleSchema.Name(n.Kind) is "CpuParticleEmitterSphere" or "CpuParticleEmitterBox" or "CpuParticleEmitterCircle"))
            .ToArray();
        if (inputStageNodes.Count == 0 && outputStageNodes.Count == 0 && readByIdNodes.Count == 0 &&
            integrateNodes.Count == 0 && neighborNodes.Count == 0 && pathNodes.Count == 0 && normalEdges.Length == 0)
        {
            return graph;
        }

        var nodes = graph.Nodes
            .Where(node => !inputStageNodes.ContainsKey(node.Id) && !outputStageNodes.ContainsKey(node.Id) &&
                !readByIdNodes.ContainsKey(node.Id) && !integrateNodes.ContainsKey(node.Id) &&
                !neighborNodes.ContainsKey(node.Id) && !pathNodes.ContainsKey(node.Id))
            .ToList();
        var connections = graph.Connections.ToList();

        foreach (var (nodeId, integrateNode) in integrateNodes)
        {
            static Guid SubId(Guid parent, string role) =>
                new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.IntegrateMotion.v1:{parent:D}:{role}")).AsSpan(0, 16), true);

            JsonElement ParamDefault(string paramId, object fallback) =>
                integrateNode.Parameters?.FirstOrDefault(p => p.Id == paramId)?.Value
                ?? JsonSerializer.SerializeToElement(fallback);

            var posDefault = ParamDefault("position", new double[] { 0, 0, 0 });
            var velDefault = ParamDefault("velocity", new double[] { 0, 0, 0 });
            var accDefault = ParamDefault("acceleration", new double[] { 0, 0, 0 });
            var deltaDefault = ParamDefault("delta", 0d);

            var scalarToVecDef = GraphNodeDefinition.Find(new("ScalarToVector3"))!;
            var mulVecDef = GraphNodeDefinition.Find(new("MultiplyVector3"))!;
            var addVecDef = GraphNodeDefinition.Find(new("AddVector3"))!;

            var deltaVecId = SubId(nodeId, "deltaVec");
            var dvId = SubId(nodeId, "dv");
            var newVelId = SubId(nodeId, "newVel");
            var dpId = SubId(nodeId, "dp");
            var newPosId = SubId(nodeId, "newPos");

            nodes.Add(new GraphNodeSnapshot(deltaVecId, scalarToVecDef.Kind, scalarToVecDef.Name,
                integrateNode.X, integrateNode.Y, scalarToVecDef.PortType, scalarToVecDef.PortCategory,
                Parameters: [new NodeParameterSnapshot("a", "float", deltaDefault)]));
            nodes.Add(new GraphNodeSnapshot(dvId, mulVecDef.Kind, mulVecDef.Name,
                integrateNode.X, integrateNode.Y, mulVecDef.PortType, mulVecDef.PortCategory,
                Parameters: [new NodeParameterSnapshot("a", "vector3", accDefault)]));
            nodes.Add(new GraphNodeSnapshot(newVelId, addVecDef.Kind, addVecDef.Name,
                integrateNode.X, integrateNode.Y, addVecDef.PortType, addVecDef.PortCategory,
                Parameters: [new NodeParameterSnapshot("a", "vector3", velDefault)]));
            nodes.Add(new GraphNodeSnapshot(dpId, mulVecDef.Kind, mulVecDef.Name,
                integrateNode.X, integrateNode.Y, mulVecDef.PortType, mulVecDef.PortCategory));
            nodes.Add(new GraphNodeSnapshot(newPosId, addVecDef.Kind, addVecDef.Name,
                integrateNode.X, integrateNode.Y, addVecDef.PortType, addVecDef.PortCategory,
                Parameters: [new NodeParameterSnapshot("a", "vector3", posDefault)]));

            connections.Add(new GraphConnectionSnapshot(deltaVecId, dvId, "b", null));
            connections.Add(new GraphConnectionSnapshot(dvId, newVelId, "b", null));
            connections.Add(new GraphConnectionSnapshot(newVelId, dpId, "a", null));
            connections.Add(new GraphConnectionSnapshot(deltaVecId, dpId, "b", null));
            connections.Add(new GraphConnectionSnapshot(dpId, newPosId, "b", null));

            for (var index = connections.Count - 1; index >= 0; index--)
            {
                var edge = connections[index];
                if (edge.TargetNodeId == nodeId)
                {
                    connections[index] = edge.TargetPortId switch
                    {
                        "delta" => edge with { TargetNodeId = deltaVecId, TargetPortId = "a" },
                        "acceleration" => edge with { TargetNodeId = dvId, TargetPortId = "a" },
                        "velocity" => edge with { TargetNodeId = newVelId, TargetPortId = "a" },
                        "position" => edge with { TargetNodeId = newPosId, TargetPortId = "a" },
                        _ => edge
                    };
                }
                else if (edge.SourceNodeId == nodeId)
                {
                    var targetId = edge.SourcePortId == "velocity" ? newVelId : newPosId;
                    connections[index] = edge with { SourceNodeId = targetId, SourcePortId = null };
                }
            }
        }

        foreach (var shape in nodes.Where(n => CpuParticleSchema.Name(n.Kind) is
                     "CpuParticleEmitterSphere" or "CpuParticleEmitterBox" or "CpuParticleEmitterCircle").ToArray())
        {
            var shapeNormalEdges = connections.Where(e => e.SourceNodeId == shape.Id && e.SourcePortId == "normal").ToArray();
            if (shapeNormalEdges.Length == 0) continue;
            var centerEdge = connections.SingleOrDefault(e => e.TargetNodeId == shape.Id && e.TargetPortId == "center");
            var centerDefault = shape.Parameters?.FirstOrDefault(p => p.Id == "center")?.Value
                ?? JsonSerializer.SerializeToElement(new double[] { 0, 0, 0 });
            var subDef = GraphNodeDefinition.Find(new("SubtractVector3"))!;
            var normDef = GraphNodeDefinition.Find(new("NormalizeVector3"))!;
            var subId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.ShapeNormal.Sub.v1:{shape.Id:D}")).AsSpan(0, 16), true);
            var normId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.ShapeNormal.Norm.v1:{shape.Id:D}")).AsSpan(0, 16), true);
            nodes.Add(new GraphNodeSnapshot(subId, subDef.Kind, subDef.Name, shape.X, shape.Y, subDef.PortType, subDef.PortCategory,
                Parameters: [new NodeParameterSnapshot("b", "vector3", centerDefault)]));
            nodes.Add(new GraphNodeSnapshot(normId, normDef.Kind, normDef.Name, shape.X, shape.Y, normDef.PortType, normDef.PortCategory));
            connections.Add(new GraphConnectionSnapshot(shape.Id, subId, "a", "value"));
            if (centerEdge is not null)
            {
                connections.Add(centerEdge with { TargetNodeId = subId, TargetPortId = "b" });
            }
            connections.Add(new GraphConnectionSnapshot(subId, normId, "a", null));
            foreach (var edge in shapeNormalEdges)
            {
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = normId, SourcePortId = "value" };
            }
        }

        foreach (var (nodeId, readNode) in readByIdNodes)
        {
            var idEdge = connections.SingleOrDefault(edge => edge.TargetNodeId == nodeId && edge.TargetPortId == "id");
            if (idEdge is not null) connections.Remove(idEdge);
            var idDefault = readNode.Parameters?.FirstOrDefault(p => p.Id == "id")?.Value ?? JsonSerializer.SerializeToElement(1d);
            var outgoing = connections.Where(edge => edge.SourceNodeId == nodeId).ToArray();
            var portMap = new Dictionary<string, Guid>(StringComparer.Ordinal);
            foreach (var edge in outgoing)
            {
                var portId = edge.SourcePortId ?? "position";
                if (!portMap.TryGetValue(portId, out var readerId))
                {
                    readerId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.ReadById.v1:{nodeId:D}:{portId}")).AsSpan(0, 16), true);
                    portMap[portId] = readerId;
                    var (kindName, attrKind, customSlot) = portId switch
                    {
                        // Found keeps its authored Bool type (op 0x6A). The Float 0x1A
                        // attr 0 path stays valid for older packages.
                        "found" => ("CpuParticleReadByIdBool", 0, 0),
                        "position" => ("CpuParticleReadByIdVec3", 1, 0),
                        "velocity" => ("CpuParticleReadByIdVec3", 2, 0),
                        "color" => ("CpuParticleReadByIdColor", 3, 0),
                        "size" => ("CpuParticleReadByIdVec2", 4, 0),
                        "life" => ("CpuParticleReadByIdScalar", 5, 0),
                        "age" => ("CpuParticleReadByIdScalar", 6, 0),
                        _ when portId.StartsWith("custom", StringComparison.Ordinal) &&
                               int.TryParse(portId.AsSpan(6), out var customSlotIndex) &&
                               customSlotIndex >= 0
                            => ("CpuParticleReadByIdScalar", 7, customSlotIndex),
                        _ => throw new InvalidDataException($"Unknown CPU particle ReadById output attribute '{portId}'.")
                    };
                    var def = GraphNodeDefinition.Find(new(kindName))!;
                    var parameters = new[]
                    {
                        new NodeParameterSnapshot("id", "float", idDefault),
                        new NodeParameterSnapshot("attr", "int", JsonSerializer.SerializeToElement(attrKind)),
                        new NodeParameterSnapshot("slot", "int", JsonSerializer.SerializeToElement(customSlot))
                    };
                    nodes.Add(new GraphNodeSnapshot(readerId, def.Kind, def.Name, readNode.X, readNode.Y,
                        def.PortType, def.PortCategory, Parameters: parameters));
                    if (idEdge is not null)
                    {
                        connections.Add(idEdge with { TargetNodeId = readerId, TargetPortId = "id" });
                    }
                }
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = readerId, SourcePortId = "value" };
            }
        }

        // Nearby Particles reads the start-of-step snapshot. Each connected
        // result becomes one hidden runtime query; identical queries of one
        // particle are answered from the runtime's exact per-step cache.
        foreach (var (nodeId, neighborNode) in neighborNodes)
        {
            var radiusEdge = connections.SingleOrDefault(edge => edge.TargetNodeId == nodeId && edge.TargetPortId == "radius");
            if (radiusEdge is not null) connections.Remove(radiusEdge);
            var radiusDefault = neighborNode.Parameters?.FirstOrDefault(p => p.Id == "radius")?.Value ?? JsonSerializer.SerializeToElement(1d);
            if (radiusEdge is null)
            {
                var radius = radiusDefault.GetDouble();
                if (!double.IsFinite(radius) || radius <= 0 || radius > 1e15)
                {
                    throw new InvalidDataException("Nearby Particles radius must be greater than 0 and at most 1e15.");
                }
            }
            var searchLimit = neighborNode.Parameters?.Any(p => p.Id == "searchLimit") == true
                ? Integer(neighborNode, "searchLimit", 1, 65536)
                : 256;
            var outgoing = connections.Where(edge => edge.SourceNodeId == nodeId).ToArray();
            var portMap = new Dictionary<string, Guid>(StringComparer.Ordinal);
            foreach (var edge in outgoing)
            {
                var portId = edge.SourcePortId ?? "count";
                if (!portMap.TryGetValue(portId, out var queryId))
                {
                    queryId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.Neighbors.v1:{nodeId:D}:{portId}")).AsSpan(0, 16), true);
                    portMap[portId] = queryId;
                    var (kindName, resultKind) = portId switch
                    {
                        "count" => ("CpuParticleNeighborScalar", 0),
                        "found" => ("CpuParticleNeighborBool", 1),
                        "nearestId" => ("CpuParticleNeighborScalar", 2),
                        "nearestDistance" => ("CpuParticleNeighborScalar", 3),
                        "complete" => ("CpuParticleNeighborBool", 4),
                        "center" => ("CpuParticleNeighborVec3", 5),
                        _ => throw new InvalidDataException($"Unknown Nearby Particles output '{portId}'.")
                    };
                    var def = GraphNodeDefinition.Find(new(kindName))!;
                    var parameters = new[]
                    {
                        new NodeParameterSnapshot("radius", "float", radiusDefault),
                        new NodeParameterSnapshot("limit", "int", JsonSerializer.SerializeToElement(searchLimit)),
                        new NodeParameterSnapshot("kind", "int", JsonSerializer.SerializeToElement(resultKind))
                    };
                    nodes.Add(new GraphNodeSnapshot(queryId, def.Kind, def.Name, neighborNode.X, neighborNode.Y,
                        def.PortType, def.PortCategory, Parameters: parameters));
                    if (radiusEdge is not null)
                    {
                        connections.Add(radiusEdge with { TargetNodeId = queryId, TargetPortId = "radius" });
                    }
                }
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = queryId, SourcePortId = "value" };
            }
        }

        // Particle Path Position reads the runtime's start-of-step birth-order
        // Break segments (Update only). Each connected result becomes one
        // hidden runtime read whose type matches the authored pin (On Path
        // stays Bool).
        foreach (var (nodeId, pathNode) in pathNodes)
        {
            var outgoing = connections.Where(edge => edge.SourceNodeId == nodeId).ToArray();
            var portMap = new Dictionary<string, Guid>(StringComparer.Ordinal);
            foreach (var edge in outgoing)
            {
                var portId = edge.SourcePortId ?? "found";
                if (!portMap.TryGetValue(portId, out var readerId))
                {
                    readerId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.Path.v1:{nodeId:D}:{portId}")).AsSpan(0, 16), true);
                    portMap[portId] = readerId;
                    var (kindName, resultKind) = portId switch
                    {
                        "found" => ("CpuParticlePathBool", 0),
                        "index" => ("CpuParticlePathScalar", 1),
                        "count" => ("CpuParticlePathScalar", 2),
                        "normalized" => ("CpuParticlePathScalar", 3),
                        "distance" => ("CpuParticlePathScalar", 4),
                        "length" => ("CpuParticlePathScalar", 5),
                        "previousId" => ("CpuParticlePathScalar", 6),
                        "nextId" => ("CpuParticlePathScalar", 7),
                        "segmentId" => ("CpuParticlePathScalar", 8),
                        _ => throw new InvalidDataException($"Unknown Particle Path Position output '{portId}'.")
                    };
                    var def = GraphNodeDefinition.Find(new(kindName))!;
                    var parameters = new[]
                    {
                        new NodeParameterSnapshot("kind", "int", JsonSerializer.SerializeToElement(resultKind))
                    };
                    nodes.Add(new GraphNodeSnapshot(readerId, def.Kind, def.Name, pathNode.X, pathNode.Y,
                        def.PortType, def.PortCategory, Parameters: parameters));
                }
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = readerId, SourcePortId = "value" };
            }
        }

        foreach (var (nodeId, inputNode) in inputStageNodes)
        {
            var outgoing = connections.Where(edge => edge.SourceNodeId == nodeId).ToArray();
            var portMap = new Dictionary<string, Guid>(StringComparer.Ordinal);
            foreach (var edge in outgoing)
            {
                var portId = edge.SourcePortId ?? "position";
                if (!portMap.TryGetValue(portId, out var readerId))
                {
                    readerId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.StageInput.v1:{nodeId:D}:{portId}")).AsSpan(0, 16), true);
                    portMap[portId] = readerId;
                    var (kindName, customSlot) = portId switch
                    {
                        "position" => ("CpuParticlePosition", -1),
                        "velocity" => ("CpuParticleVelocity", -1),
                        "color" => ("CpuParticleColor", -1),
                        "size" => ("CpuParticleSize", -1),
                        "life" => ("CpuParticleLife", -1),
                        "age" => ("CpuParticleAge", -1),
                        "stepDelta" => ("CpuParticleStepDelta", -1),
                        "id" => ("CpuParticleId", -1),
                        "seed" => ("CpuParticleSeed", -1),
                        _ when portId.StartsWith("custom", StringComparison.Ordinal) &&
                               int.TryParse(portId.AsSpan(6), out var customSlotIndex) &&
                               customSlotIndex >= 0
                            => ("CpuParticleCustomRead", customSlotIndex),
                        _ => throw new InvalidDataException($"Unknown CPU particle input attribute '{portId}'.")
                    };
                    var def = GraphNodeDefinition.Find(new(kindName))!;
                    var parameters = customSlot >= 0
                        ? new[] { new NodeParameterSnapshot("slot", "int", JsonSerializer.SerializeToElement(customSlot)) }
                        : null;
                    nodes.Add(new GraphNodeSnapshot(readerId, def.Kind, def.Name, inputNode.X, inputNode.Y,
                        def.PortType, def.PortCategory, Parameters: parameters));
                }
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = readerId, SourcePortId = "value" };
            }
        }

        var fixedOutputPins = new (string PortId, string KindName, int CustomSlot)[]
        {
            ("position", "CpuParticleSetPosition", -1),
            ("velocity", "CpuParticleSetVelocity", -1),
            ("color", "CpuParticleSetColor", -1),
            ("size", "CpuParticleSetSize", -1),
            ("life", "CpuParticleSetLife", -1),
            ("age", "CpuParticleSetAge", -1)
        };

        foreach (var (nodeId, outputNode) in outputStageNodes)
        {
            var customOutputPins = connections
                .Where(edge => edge.TargetNodeId == nodeId &&
                               edge.TargetPortId is { } pid &&
                               pid.StartsWith("custom", StringComparison.Ordinal) &&
                               int.TryParse(pid.AsSpan(6), out var slotIdx) &&
                               slotIdx >= 0)
                .Select(edge => (
                    PortId: edge.TargetPortId!,
                    KindName: "CpuParticleCustomWrite",
                    CustomSlot: int.Parse(edge.TargetPortId!.AsSpan(6), System.Globalization.CultureInfo.InvariantCulture)))
                .OrderBy(item => item.CustomSlot)
                .DistinctBy(item => item.CustomSlot);
            var outputPins = fixedOutputPins.Concat(customOutputPins).ToArray();
            var incomingSignals = connections
                .Where(edge => edge.TargetNodeId == nodeId && edge.TargetPortId == "signal")
                .ToArray();
            var outgoingSignals = connections
                .Where(edge => edge.SourceNodeId == nodeId && edge.SourcePortId == "then")
                .ToArray();
            connections.RemoveAll(edge =>
                edge.TargetNodeId == nodeId && edge.TargetPortId == "signal" ||
                edge.SourceNodeId == nodeId && edge.SourcePortId == "then");

            var chainIds = new List<Guid>();
            foreach (var (portId, kindName, customSlot) in outputPins)
            {
                var paramEdge = connections.SingleOrDefault(edge =>
                    edge.TargetNodeId == nodeId && edge.TargetPortId == portId);
                if (paramEdge is null) continue;
                var def = GraphNodeDefinition.Find(new(kindName))!;
                var setterId = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.StageOutput.v1:{nodeId:D}:{portId}")).AsSpan(0, 16), true);
                var parameters = customSlot >= 0
                    ? new[] { new NodeParameterSnapshot("slot", "int", JsonSerializer.SerializeToElement(customSlot)) }
                    : null;
                nodes.Add(new GraphNodeSnapshot(setterId, def.Kind, def.Name, outputNode.X, outputNode.Y,
                    def.PortType, def.PortCategory, Parameters: parameters));
                connections[connections.IndexOf(paramEdge)] = paramEdge with
                {
                    TargetNodeId = setterId,
                    TargetPortId = "value"
                };
                chainIds.Add(setterId);
            }

            if (chainIds.Count == 0)
            {
                foreach (var inSig in incomingSignals)
                {
                    foreach (var outSig in outgoingSignals)
                    {
                        connections.Add(new GraphConnectionSnapshot(
                            inSig.SourceNodeId, outSig.TargetNodeId, outSig.TargetPortId, inSig.SourcePortId));
                    }
                }
            }
            else
            {
                foreach (var inSig in incomingSignals)
                {
                    connections.Add(inSig with { TargetNodeId = chainIds[0], TargetPortId = "signal" });
                }
                for (var i = 0; i < chainIds.Count - 1; i++)
                {
                    connections.Add(new GraphConnectionSnapshot(chainIds[i], chainIds[i + 1], "signal", "then"));
                }
                foreach (var outSig in outgoingSignals)
                {
                    connections.Add(outSig with { SourceNodeId = chainIds[^1], SourcePortId = "then" });
                }
            }
        }

        return graph with { Nodes = nodes.ToArray(), Connections = connections.ToArray() };
    }

    private static GraphSnapshot LowerBoundaries(GraphSnapshot graph)
    {
        var boundaries = graph.Nodes.Where(node => CpuParticleSchema.IsBoundary(node.Kind) &&
            CpuParticleSchema.Name(node.Kind) != "CpuParticleInputMesh").Select(node => node.Id).ToHashSet();
        return graph with
        {
            Nodes = graph.Nodes.Select(node => boundaries.Contains(node.Id)
                ? ValueNode(node, node.PortCategory == GraphPortCategory.Signal ? GraphNodeKind.Signal : ValueKind(node.PortType))
                : node).ToArray(),
            Connections = graph.Connections.Select(edge => edge with
            {
                SourcePortId = boundaries.Contains(edge.SourceNodeId) ? null : edge.SourcePortId,
                TargetPortId = boundaries.Contains(edge.TargetNodeId) ? null : edge.TargetPortId
            }).ToArray()
        };
    }
    private static GraphNodeKind ValueKind(string type) => new(type);
    private static GraphNodeSnapshot ValueNode(GraphNodeSnapshot node, GraphNodeKind kind) =>
        node with { Kind = kind, ChildGraph = null };
    private static int Component(GraphSnapshot graph, GraphConnectionSnapshot edge)
    {
        var source = graph.Nodes.Single(node => node.Id == edge.SourceNodeId);
        var definition = GraphNodeDefinition.All.Single(item => item.Kind == source.Kind);
        if (!definition.TypeName.StartsWith("BreakVector", StringComparison.Ordinal))
        {
            return 0;
        }
        return definition.OutputPorts!.ToList().FindIndex(port => port.Id == edge.SourcePortId);
    }
    public static JsonElement Parameter(GraphNodeSnapshot node, string id) =>
        node.Parameters?.SingleOrDefault(parameter => parameter.Id == id)?.Value ??
        GraphNodeDefinition.All.Single(definition => definition.Kind == node.Kind).Parameters.Single(parameter => parameter.Id == id).DefaultValue;
    private static double Number(GraphNodeSnapshot node, string id)
    {
        var value = Parameter(node, id).GetDouble();
        if (!double.IsFinite(value))
        {
            throw new InvalidDataException($"CPU Particle '{id}' must be finite.");
        }
        return value;
    }
    private static int Integer(GraphNodeSnapshot node, string id, int minimum, int maximum)
    {
        var value = Parameter(node, id).GetInt32();
        if (value < minimum || value > maximum)
        {
            throw new InvalidDataException($"CPU Particle '{id}' must be {minimum}..{maximum}.");
        }
        return value;
    }
    private static void GuidId(BinaryWriter writer, Guid id)
    {
        Span<byte> bytes = stackalloc byte[16];
        id.TryWriteBytes(bytes, bigEndian: true, out _);
        writer.Write(bytes);
    }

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
                if (renderer is null || (renderer.TypeId != SpriteDrawTypeId && renderer.TypeId != SpriteAnimationDrawTypeId))
                {
                    var type = renderer?.QualifiedName ?? draw.Kind.Value;
                    throw new InvalidDataException(
                        $"CPU renderer '{type}' (node {draw.Id:D}) is not supported by this compiler. " +
                        "Replace it with CPU Particle Sprite Draw or CPU Particle Sprite Animation Draw.");
                }
            }
        }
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
            JsonElement? OptionalParam(string id) => draw.Parameters?.FirstOrDefault(p => p.Id == id)?.Value;
            var isSpriteAnim = GraphNodeDefinition.Find(draw.Kind)!.TypeId == SpriteAnimationDrawTypeId;
            var path = "builtin:white";
            var scope = resources?.GetInstancePath(draw.Id, item.Scope) ?? item.Scope;
            if (isSpriteAnim && OptionalParam("assetPath") is { ValueKind: JsonValueKind.String } spritePath)
            {
                path = spritePath.GetString() ?? "builtin:white";
                path = resources?.ResolvePath(draw.Id, "assetPath", "texture", path, scope) ?? path;
                if (path != "builtin:white") EngineAssetPath.Validate(path);
            }

            var materialEdge = system.ChildGraph.Connections.SingleOrDefault(e =>
                e.TargetNodeId == draw.Id && e.TargetPortId == "material");
            var outerPortId = materialEdge is not null
                ? CpuParticleSchema.PortId(materialEdge.SourceNodeId)
                : "proceduralMaterial";
            var outerMatEdge = flatIncoming[system.Id].FirstOrDefault(e => e.TargetPortId == outerPortId);
            var engineMaterialNode = outerMatEdge is not null &&
                flatNodes.TryGetValue(outerMatEdge.SourceNodeId, out var outerSrc) &&
                GraphNodeDefinition.Find(outerSrc.Kind)?.TypeName == "EngineMaterial"
                ? outerSrc
                : null;
            Guid? proceduralTexture = null;
            var proceduralMaterial = materialEdge is not null
                ? ProceduralProgramBindings.Source(system, CpuParticleSchema.PortId(materialEdge.SourceNodeId),
                    "ProceduralMaterial", flatNodes, flatIncoming, emptyScopes)
                : ProceduralProgramBindings.Source(system, "proceduralMaterial", "ProceduralMaterial",
                    flatNodes, flatIncoming, emptyScopes);

            var matSourceNode = engineMaterialNode ?? draw;
            var matScope = engineMaterialNode is not null
                ? (resources?.GetInstancePath(engineMaterialNode.Id, item.Scope) ?? item.Scope)
                : scope;
            var baseDrawDef = GraphNodeDefinition.All.Single(d => d.Kind == matSourceNode.Kind);
            var drawDef = RenderNodeSchema.Effective(baseDrawDef, matSourceNode.Parameters);
            var materialEntries = engineMaterialNode is null ? [] : RenderNodeSchema.Read(drawDef, matSourceNode.Parameters);
            var materialSlots = engineMaterialNode is null ? [] : RenderNodeSchema.ReadMaterials(drawDef, matSourceNode.Parameters);
            var materials = materialSlots
                .Where(slot => !string.IsNullOrEmpty(slot.Path) ||
                    resources?.HasResourceUse(matSourceNode.Id, $"material:{slot.Slot}", matScope) == true)
                .Select(slot => new
                {
                    slot = slot.Slot,
                    path = resources?.ResolvePath(matSourceNode.Id, $"material:{slot.Slot}", "material",
                        slot.Path, matScope) ?? slot.Path
                }).ToArray();
            var textures = materialEntries.Where(entry => entry.Kind == "texture")
                .Select(entry =>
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
                .Select(entry =>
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

            if (proceduralMaterial is not null) path = "builtin:procedural-material";
            var blend = OptionalParam("blendMode") is { ValueKind: JsonValueKind.String } bm ? bm.GetString() : "Alpha";
            var scale = OptionalParam("drawScale") is { ValueKind: JsonValueKind.Number } ds ? ds.GetDouble() : 1.0;
            var spriteAnimation = isSpriteAnim ? ParticleSpriteAnimation.Compile(
                SpriteAnimationData.Deserialize(OptionalParam("spriteData") ?? default),
                SpriteCompositionData.Deserialize(OptionalParam("compositionData") ?? default)) : null;
            if (path.Length == 0 || blend is not ("Alpha" or "Additive") || scale <= 0)
            {
                throw new InvalidDataException("CPU Sprite Draw needs Alpha/Additive blend and positive draw scale.");
            }
            var rows = flat.Connections.Any(e => e.TargetNodeId == system.Id && e.TargetPortId == "drawMatrix")
                ? CpuEmitterMatrixLowering.RowIds(system.Id, "draw") : null;
            var renderGraph = RenderGraphCompilation.Compile(draw, resources, options);
            return (object)new CpuParticleDrawDescriptor(
                system.Id, path, blend, scale, Convert.ToBase64String(renderGraph.Binary), rows,
                spriteAnimation,
                proceduralTexture,
                proceduralMaterial,
                materials.Length > 0 ? materials : null,
                textures.Length > 0 ? textures : null,
                inputs.Length > 0 ? inputs : null)
            {
                RendererId = draw.Id,
                AttributeBindings = ParticleMaterialBindings.Read(draw.Parameters)
            };
        })).ToArray();
    }

    private sealed record CpuParticleDrawDescriptor(
        [property: JsonPropertyName("nodeId")] Guid NodeId,
        [property: JsonPropertyName("assetPath")] string AssetPath,
        [property: JsonPropertyName("blendMode")] string BlendMode,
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
        [JsonIgnore] public Guid RendererId { get; init; }
        [JsonIgnore] public IReadOnlyList<ParticleMaterialBinding> AttributeBindings { get; init; } = [];
    }

    public static byte[] AddDraws(byte[] scene, GraphSnapshot graph, IRenderResourceBindingContext? resources, VfxCompileOptions? options = null)
    {
        ParticleTopology.RejectUnsupported(graph);
        if (!Contains(graph))
        {
            return scene;
        }
        var root = System.Text.Json.Nodes.JsonNode.Parse(scene)!.AsObject();
        var descriptors = CollectDraws(graph, resources, options).Cast<CpuParticleDrawDescriptor>().ToArray();
        var draws = JsonSerializer.SerializeToNode(descriptors);
        if (draws!.AsArray().Any(d => d?["proceduralMaterial"] is not null || d?["proceduralTexture"] is not null))
        {
            var flat = GroupBoundaryLowering.Lower(graph);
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
                    root["proceduralVersion"] = 1;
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
        for (var index = 0; index < descriptors.Length; ++index)
        {
            var descriptor = descriptors[index];
            if (descriptor.AttributeBindings.Count == 0) continue;
            if (descriptor.ProceduralMaterial is not { } material)
                throw new InvalidDataException("Particle material links require a Procedural Material.");
            var customSlots = new List<int>();
            draws![index]!["proceduralMaterial"] = JsonValue.Create(ParticleMaterialRenderCompilation.Specialize(
                root, material, descriptor.RendererId, null, descriptor.AttributeBindings, customSlots: customSlots,
                declaredParameters: ParticleMaterialRenderCompilation.DeclaredParameters(graph, material)));
            if (customSlots.Count > 0) draws[index]!["materialCustomSlots"] = JsonSerializer.SerializeToNode(customSlots);
        }
        root["cpuParticleVersion"] = draws!.AsArray().Any(d => d?["materialCustomSlots"] is not null) ? 6 : draws.AsArray().Any(d =>
            d?["proceduralMaterial"] is not null || d?["proceduralTexture"] is not null ||
            d?["materials"] is not null) ? 5 :
            draws.AsArray().Any(d => d?["spriteAnimation"] is not null) ? 4 :
            draws.AsArray().Any(d => d?["drawMatrixRowNodeIds"] is not null) ? 2 : 1;
        root["cpuParticles"] = draws;
        var result=JsonSerializer.SerializeToUtf8Bytes(root);
        if (result.Length>4*1024*1024) throw new InvalidDataException("CPU particle render configuration exceeds 4 MiB.");
        return result;
    }
}
