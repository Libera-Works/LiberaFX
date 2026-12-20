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

/// <summary>Compiles normal CPU VM programs, not the GPU language. Stage UUIDs remain document state.</summary>
public static partial class CpuParticleCompilation
{
    private static readonly Guid SpriteDrawTypeId = new("7c7e1000-2521-4bdb-b8a0-210000000004");
    private static readonly Guid ModelDrawTypeId = new("7c7e1000-2521-4bdb-b8a0-210000000080");
    private static readonly Guid MetaballDrawTypeId = new("7c7e1000-2521-4bdb-b8a0-210000000081");
    private static readonly Guid DecalDrawTypeId = new("7c7e1000-2521-4bdb-b8a0-210000000082");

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
        var graph = TemporalValueSchema.Lower(HostReadOutputLowering.Lower(
            ParticleEmissionLowering.Lower(GroupBoundaryLowering.Lower(original), gpu: false)));
        var systems = graph.Nodes.Where(node => CpuParticleSchema.IsContainer(node.Kind)).ToArray();
        // Point Sets: one table per scope, read by its CPU systems and packed for its GPU particles.
        var pointSetTable = options?.PointSets ?? PointSetTable.Empty;
        var gpuPointSets = Services.Gpu.GpuPointSetBinding.Reads(graph);
        // A Ribbon renderer of a Point Set topology reads the set through this scope's CPU world.
        var topologyPointSets = graph.Nodes.Any(node => RibbonRendererSchema.Is(node.Kind) && TopologyLayer.ParticleRoute.Decode(node)?.PointSet >= 0);
        // #101: an Emission graph's Point Set Count reads the counts the CPU world publishes, also for GPU systems.
        var countPointSets = GraphLayers.ContainsPointSets(graph) && ContainsPointSetCount(graph);
        // #192: a Procedural Model that copies to a Point Set gets its points from the CPU world.
        var geometryPointSets = GeometryPointSetBinding.ReadsPointSets(graph);
        var pointSets = gpuPointSets || topologyPointSets || countPointSets || geometryPointSets || pointSetTable.PublishesToWorldField ||
            systems.Any(system => system.ChildGraph is { } child && GraphLayers.ContainsPointSets(child));
        var pointSetsUsed = new HashSet<string>(StringComparer.Ordinal);
        // #193: each Constraint Solver's shapes, by the name of the hidden set that builds its first Stretch links.
        var solverShapes = new Dictionary<string, IReadOnlyList<LiberaFx.Converter.Gpu.ConstraintShape>>(StringComparer.Ordinal);
        // A GPU-only effect still needs the CPU world, which collects and packs the Fields and Point Sets its GPU particles read.
        if (systems.Length == 0 && options?.WorldFields?.NeedsWorld != true && !gpuPointSets && !topologyPointSets && !countPointSets && !geometryPointSets && !pointSetTable.PublishesToWorldField)
        {
            return (graph, [], new Dictionary<Guid, Guid>());
        }
        // Tagged Point Sets publish into the World Field placed by the Owner Matrix; a Constraint reads its Field there.
        Guid[] pointSetOwnerRows = [];
        if (pointSetTable.PublishesToWorldField || pointSets && pointSetTable.ReadsField)
        {
            var owner = CpuEmitterMatrixLowering.BindOwner(graph, PointSetOwnerKey);
            graph = owner.Graph;
            pointSetOwnerRows = owner.Rows;
        }
        var emitterRows = new Dictionary<Guid, Guid[]>();
        var drawRows = new Dictionary<Guid, Guid[]>();
        foreach (var system in systems)
        {
            var binding = CpuEmitterMatrixLowering.Bind(graph, system);
            graph = binding.Graph;
            emitterRows[system.Id] = binding.Rows;
            var draw = CpuEmitterMatrixLowering.Bind(graph, system, "draw");
            graph = draw.Graph;
            drawRows[system.Id] = draw.Rows;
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
        var world = options?.WorldFields ?? WorldFieldTable.Empty;
        // One layout (LbCpuParticlePackage.cpp parse): per system the rate source, the emission byte, tags and the
        // Draw Matrix rows (World Fields map the system's space by its Draw Matrix, #92) and the Rotation / Orientation
        // channels (#127); then the scope's Field
        // table and its Point Set table, each empty when unused.
        writer.Write((uint)LiberaFx.Models.FormatVersions.CpuParticlePackage);
        writer.Write(systems.Length);
        foreach (var system in systems)
        {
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
            var stageGraphs = new[] { "CpuParticleSpawn", "CpuParticleUpdate" }.Select(stageName =>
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
                // #172: unconnected Random Seeds read the particle's Seed.
                var flattened = ParticleRandomLowering.Lower(GroupBoundaryLowering.Lower(stageGraph), NodePlace.CpuStage);
                if (stageName == "CpuParticleSpawn" && flattened.Nodes.Any(node =>
                        CpuParticleSchema.Name(node.Kind) is "CpuParticlePathPosition" or "CpuParticlePathScalar" or "CpuParticlePathBool"))
                {
                    // A spawning particle is not on the start-of-step path yet.
                    throw new InvalidDataException("Particle Path Position is available only in the CPU Update stage; a particle joins the path in the step after its birth.");
                }
                return (Stage: stage, StageGraph: stageGraph, Entry: entry, Flattened: flattened);
            }).ToArray();
            // Constraint Solver (#108): Update only, one per system, wired into the chain; InvMass needs it.
            ValidateConstraints(stageGraphs[0].Flattened, stageGraphs[1].Flattened);
            stageGraphs[1].Flattened = LowerConstraintShapes(stageGraphs[1].Flattened, system.Name, solverShapes);
            // Particle Goal: Home records the Spawn position when a stage reads it and Spawn does not write it.
            var recordHome = stageGraphs.Any(item => GoalReadsHome(item.Flattened)) && !GoalWritesHome(stageGraphs[0].Flattened);
            // #102 Source Color likewise records the colour Spawn leaves.
            var recordSourceColor = stageGraphs.Any(item => GoalReadsSourceColor(item.Flattened)) && !GoalWritesSourceColor(stageGraphs[0].Flattened);
            var stageEntries = stageGraphs.Select((item, index) =>
            {
                var spawnGraph = recordHome && index == 0 ? RecordGoalHome(item.Flattened) : item.Flattened;
                if (recordSourceColor && index == 0) spawnGraph = RecordGoalSourceColor(spawnGraph);
                var goals = LowerGoalNodes(spawnGraph);
                var loweredAttrs = LowerAttributeStageNodes(LowerPointSets(LowerWorldFields(goals, world), pointSetTable, pointSetsUsed));
                return (item.Stage, item.StageGraph, item.Entry, LoweredAttrs: loweredAttrs);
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
            // A Location takes four custom channels after the user's.
            if (stageEntries.Any(entry => entry.LoweredAttrs.Nodes.Any(IsLocationNode)))
            {
                stageEntries = stageEntries.Select(entry => entry with { LoweredAttrs = AssignLocationSlots(entry.LoweredAttrs, customCount) }).ToArray();
                customCount += 4;
            }
            // Particle Goal channels follow the Location's (Target 3, Target Color 4, Home 3, Source Color 4; only those used).
            var goalGraphs = AssignGoalSlots(stageEntries.Select(entry => entry.LoweredAttrs).ToArray(), ref customCount);
            stageEntries = stageEntries.Select((entry, index) => entry with { LoweredAttrs = goalGraphs[index] }).ToArray();
            // #127: Rotation and Orientation channels follow the goals' (Rotation 1, Orientation 4; only those used).
            var renderGraphs = AssignRenderAttributeSlots(stageEntries.Select(entry => entry.LoweredAttrs).ToArray(), ref customCount,
                out var renderChannels);
            stageEntries = stageEntries.Select((entry, index) => entry with { LoweredAttrs = renderGraphs[index] }).ToArray();
            // Constraint Solver channels come last (RestScale 1 when used, PrevPosition 3, InvMass 1, Tension 1); the runtime finds them there.
            var constraintGraphs = AssignConstraintSlots(stageEntries.Select(entry => entry.LoweredAttrs).ToArray(), ref customCount,
                system.Id, pointSetTable, pointSetsUsed);
            stageEntries = stageEntries.Select((entry, index) => entry with { LoweredAttrs = constraintGraphs[index] }).ToArray();
            writer.Write((uint)customCount);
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
            // 0 / 1: whether emission can continue; 2: a Direct Draw item that never holds its scope's end.
            writer.Write(system.Parameters?.Any(p => p.Id == DirectDrawSchema.DirectDrawParameter) == true ? (byte)2
                : (system.Parameters?.SingleOrDefault(p => p.Id == "liberafxEmissionCanContinue")?.Value.GetBoolean() ?? true) ? (byte)1 : (byte)0);
            foreach (var (stage, stageGraph, entry, loweredAttrs) in stageEntries)
            {
                var io = new List<Io>();
                foreach (var boundary in stageGraph.Nodes.Where(node => CpuParticleSchema.IsBoundary(node.Kind)))
                {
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
                        // Many particles write one outer Property: the particle with the highest ID wins.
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
                var optimize = io.Count == 0 && options?.OptimizeCpuParticleKernels != false && options?.IncludePreviewDebugDraw != true;
                if (optimize) program = program.OptimizeCpuKernel();
                // #144: optimized (non-live, non-debug) stage programs share value words between temporaries.
                // #270: distribution builds (bound inputs included: their nodes are pinned) run the converter IR passes.
                var irPasses = options?.OptimizeCpuParticleKernels != false && options?.IncludePreviewDebugDraw != true;
                var bytes = program.ToPackageBinary(new VfxEncodeOptions(ShareValues: optimize,
                    PinnedNodes: io.Select(port => port.NodeId).ToHashSet(), Optimize: irPasses));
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
            {
                WorldFieldTable.WriteTags(writer, world.SystemTags(system));
                var rows = drawRows[system.Id];
                writer.Write((byte)(rows.Length == 4 ? 1 : 0));
                if (rows.Length == 4) foreach (var row in rows) GuidId(writer, row);
                // #127: the custom channels of Rotation and Orientation (0xffffffff when unused).
                writer.Write(renderChannels[RenderRotation]);
                writer.Write(renderChannels[RenderOrientation]);
            }
        }
        world.WriteFields(writer);
        WritePointSetTable(writer, pointSetTable, pointSets, gpuPointSets, systems, pointSetOwnerRows, graph, solverShapes, world);
        world.WriteLocalFields(writer, options?.FieldScopes);
        writer.Flush();
        return (graph with { Nodes = nodes, Connections = edges }, stream.ToArray(), types);
    }

    private static bool ContainsPointSetCount(GraphSnapshot graph) => graph.Nodes.Any(node =>
        node.Kind.Value == PointSetCountBinding.Kind || node.ChildGraph is { } child && ContainsPointSetCount(child));

    // World Field (#82 W2): reads a Field of this effect's World Field graph by name.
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
        var color = GraphNodeDefinition.Find(new("CpuParticleWorldFieldColor"))!;
        var toVector4 = GraphNodeDefinition.Find(new("ColorToVector4"))!;
        foreach (var field in fields)
        {
            var name = field.Parameters?.FirstOrDefault(parameter => parameter.Id == "field")?.Value is { ValueKind: JsonValueKind.String } value
                ? value.GetString()?.Trim() ?? "" : "";
            if (name.Length == 0) throw new InvalidDataException($"World Field '{field.Name}' needs the name of a Field from this effect's World Field graph.");
            var index = world.IndexOf(name, field.Name);
            var readers = new Dictionary<string, Guid>(StringComparer.Ordinal);
            foreach (var edge in connections.Where(edge => edge.SourceNodeId == field.Id).ToArray())
            {
                var port = edge.SourcePortId ?? "influence";
                if (!readers.TryGetValue(port, out var reader))
                {
                    // Color (#103) and Channels (#100) use the four-lane Color read; Channels then becomes a Vector4.
                    var (kind, isVector) = port == "color" ? (23, true) : port == "channels" ? (27, true) : port switch
                    {
                        "influence" => (0, false), "inside" => (1, false), "distance" => (2, false), "count" => (3, false),
                        "direction" => (4, true), "nearest" => (7, true), "force" => (10, true),
                        "along" => (13, false), "tangent" => (14, true),
                        "captured" => (17, false), "sinceCaptured" => (18, false), "captureOrder" => (19, false),
                        "velocity" => (20, true),
                        _ => throw new InvalidDataException($"Unknown World Field output '{port}'.")
                    };
                    var definition = port is "color" or "channels" ? color : isVector ? vector : scalar;
                    reader = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.WorldField.v1:{field.Id:D}:{port}")).AsSpan(0, 16), true);
                    nodes.Add(new GraphNodeSnapshot(reader, definition.Kind, definition.Name, field.X, field.Y,
                        definition.PortType, definition.PortCategory, Parameters:
                        [
                            new("kind", "int", JsonSerializer.SerializeToElement(kind)),
                            new("field", "int", JsonSerializer.SerializeToElement(index))
                        ]));
                    if (port == "channels")
                    {
                        var conversion = new Guid(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.WorldField.v1:{field.Id:D}:channels-vector")).AsSpan(0, 16), true);
                        nodes.Add(new GraphNodeSnapshot(conversion, toVector4.Kind, toVector4.Name, field.X, field.Y, toVector4.PortType, toVector4.PortCategory));
                        connections.Add(new GraphConnectionSnapshot(reader, conversion, "a", "value"));
                        reader = conversion;
                    }
                    readers[port] = reader;
                }
                connections[connections.IndexOf(edge)] = edge with { SourceNodeId = reader, SourcePortId = port == "channels" ? null : "value" };
            }
            connections.RemoveAll(edge => edge.SourceNodeId == field.Id || edge.TargetNodeId == field.Id);
        }
        return graph with { Nodes = nodes, Connections = connections };
    }

    private static GraphSnapshot LowerBoundaries(GraphSnapshot graph)
    {
        var boundaries = graph.Nodes.Where(node => CpuParticleSchema.IsBoundary(node.Kind)).Select(node => node.Id).ToHashSet();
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
}
