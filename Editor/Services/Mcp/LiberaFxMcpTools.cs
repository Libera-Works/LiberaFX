using System.ComponentModel;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

public sealed record LiberaFxMcpPlanNode(string Key, string Kind, string Name, double? X = null, double? Y = null,
    bool? IsPolymorphic = null, string? Block = null, IReadOnlyDictionary<string, JsonElement>? Parameters = null,
    [property: Description("For kind GraphGroup: the text of a Code node (libera_graph_set_code). Connections name its pins as the text does.")] string? Code = null);
public sealed record LiberaFxMcpPlanChange(string NodeId, IReadOnlyDictionary<string, JsonElement> Parameters);
public sealed record LiberaFxMcpPlanBlock(string Key, string Title, string? Text = null);
public sealed record LiberaFxMcpGraphBlock(string Title, IReadOnlyList<string> NodeIds, string? Text = null);
public sealed record LiberaFxMcpPlanConnection(
    string SourceKey, string TargetKey, string? TargetPortId = null, string? SourcePortId = null);

[McpServerToolType]
public sealed partial class LiberaFxMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web)
    {
        Converters = { new JsonStringEnumConverter() }
    };
    private static readonly JsonSerializerOptions GraphOptions = new(JsonOptions) { DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull };

    [McpServerTool(Name = "libera_preview_clients", ReadOnly = true, OpenWorld = false)]
    [Description("List the connected preview peers: engine, role, capabilities (a role does not imply one), latest telemetry metadata, statistics with the warnings that the editor shows for them, failures (an error that stopped the effect there, and its node), replacedValues (values that a node does not take, so the effect plays on with 0 or the nearest one) and sentSignals. Full samples: libera_preview_telemetry. In the help: the counters and the fields of a failure.")]
    [McpToolHelp("List connected preview peers, protocol, explicit engine/role/capabilities and latest telemetry metadata. A role does not imply capabilities. Read full samples with libera_preview_telemetry. statistics: the previewed effect's counters a peer with the statistics capability sent (signalValueRejects = valued signal firings dropped over the per-frame limit) and its limits (signalValuesPerFrame), and groups: each Spawnable Group that left new instances out, with rejected and the limit it reached (live instances, or bytes when memory is true); statisticsWarning is the warnings the editor shows for them, one line each. failures: an error that stopped the previewed effect there: result, error (divideByZero, nonFinite, overflow, invalidArgument, tooManySteps, ...), and the node of the active graph it came from: nodeId, path (the ids of the groups around it), name, exact (false: in that node or beside it). sentSignals: the effect's Output Signals sent since it started there, with nodeId and count.")]
    public static async Task<string> PreviewClients(PreviewTelemetryStore telemetry, ActiveGraphProvider graphs)
    {
        var peers = telemetry.Clients();
        var graph = peers.Any(peer => peer.Failures.Count > 0 || peer.ValueNotes.Count > 0) ? await ChatMcpExecution.InvokeAsync(() => graphs.Graph.Document.CreateSnapshot()) : null;
        return JsonSerializer.Serialize(peers.Select(peer => new
        {
            peer.ClientId, peer.Protocol, peer.Engine, peer.Role, helloVersion = peer.Engine is null ? (int?)null : 1,
            peer.ViewerName, peer.EngineVersion, peer.Platform, peer.Renderer, peer.RendererWarning, peer.RemoteAddress, peer.ConnectedAt, peer.LastReceivedAt,
            peer.Capabilities, peer.ProfilePending, peer.RequestedProfile, peer.WatchedNodes,
            profile = peer.Profile is { } profile ? new
            { profile.ProgramSequence, profile.SnapshotId, profile.Dropped, metricCount = profile.Metrics.Count } : null,
            values = peer.Values is { } values ? new
            { values.ProgramSequence, values.EvaluationTime, valueCount = values.Values.Count } : null,
            statistics = peer.Statistics is { } statistics ? new
            { statistics.ProgramSequence, statistics.Counters, statistics.Limits, statistics.Groups, statistics.Boxes } : null,
            peer.StatisticsWarning,
            failures = peer.Failures.Select(failure => failure.Describe(graph!)),
            replacedValues = peer.ValueNotes.Select(note => note.Describe(graph!)),
            sentSignals = peer.SentSignals.Select(signal => new { nodeId = signal.Node, signal.Count })
        }), JsonOptions);
    }

    [McpServerTool(Name = "libera_preview_telemetry", ReadOnly = true, OpenWorld = false)]
    [Description("Read complete profile snapshots and latest native values with exact program sequence/evaluation time. Ns and explicitly converted Ms are included. ProfilePending never marks a partial snapshot complete.")]
    public static string PreviewTelemetry(PreviewTelemetryStore telemetry,
        [Description("Optional peer GUID; omit to read every peer.")] string? clientId = null)
    {
        try { return JsonSerializer.Serialize(telemetry.Clients(PreviewClientId(clientId)), JsonOptions); }
        catch (InvalidOperationException ex) { throw new McpException(ex.Message); }
    }

    [McpServerTool(Name = "libera_preview_profile_control", Destructive = false, OpenWorld = false)]
    [Description("Send native profile capture control to a peer advertising profiling. intervalMs is 100..5000. Omit clientId only when exactly one peer is connected. Success means sent, not acknowledged or a completed capture.")]
    public static async Task<string> PreviewProfileControl(PreviewTelemetryStore telemetry,
        [Description("True enables capture and false disables it.")] bool enabled,
        [Description("Record per-node timing.")] bool nodes = true,
        [Description("Record native accessor timing.")] bool accessors = false,
        [Description("Minimum interval between snapshots, 100–5000 milliseconds.")] int intervalMs = 500,
        [Description("Peer GUID; omit only if exactly one peer is connected.")] string? clientId = null)
    {
        try
        {
            await telemetry.ProfileControlAsync(enabled, nodes, accessors, intervalMs, PreviewClientId(clientId));
            return """{"sent":true}""";
        }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or
            OperationCanceledException or System.Net.WebSockets.WebSocketException)
        { throw new McpException(ex is ArgumentException or InvalidOperationException ? ex.Message : "Preview control delivery failed."); }
    }

    [McpServerTool(Name = "libera_preview_watch_values", Destructive = false, OpenWorld = false)]
    [Description("Watch up to 64 distinct node GUIDs on a peer advertising values; an empty list clears watches. Omit clientId only with exactly one connected peer. Success means sent, not acknowledged.")]
    public static async Task<string> PreviewWatchValues(PreviewTelemetryStore telemetry,
        [Description("Up to 64 node GUIDs, or an empty array to clear watches.")] string[] nodeIds,
        [Description("Peer GUID; omit only if exactly one peer is connected.")] string? clientId = null)
    {
        try
        {
            if (nodeIds is null || nodeIds.Length > 64) throw new ArgumentException("Watch at most 64 nodes.");
            var ids = nodeIds.Select(value =>
                Guid.TryParseExact(value, "D", out var id) && id != Guid.Empty ? id :
                    throw new ArgumentException("Invalid node GUID.")).ToArray();
            await telemetry.WatchValuesAsync(ids, PreviewClientId(clientId));
            return """{"sent":true}""";
        }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or
            OperationCanceledException or System.Net.WebSockets.WebSocketException)
        { throw new McpException(ex is ArgumentException or InvalidOperationException ? ex.Message : "Preview control delivery failed."); }
    }

    private static Guid? PreviewClientId(string? value) => value is null ? null :
        Guid.TryParseExact(value, "D", out var id) ? id : throw new McpException("Invalid clientId GUID.");

    [McpServerTool(Name = "libera_graph_read", ReadOnly = true, OpenWorld = false)]
    [Description("Read the active graph, including stable node IDs, typeName, positions, parameters and connections. A childGraph with short=true lists only ID, kind and name of the nodes inside: libera_graph_enter opens it. Use libera_graph_status for document, graph path and diagnostics. Each Signal output has at most one destination; Signal inputs execute on every arrival, without synchronization. Sequence executes outputs top to bottom, without waiting for Delay or Spawnable completion.")]
    public static async Task<string> GetGraph(ActiveGraphProvider activeGraph,
        [Description("True reads the child graphs whole too, at every level; that can be very long.")] bool childGraphs = false) =>
        await ChatMcpExecution.InvokeAsync(
            () => EncodeGraph(activeGraph.Graph.CreateCurrentSnapshot(), childGraphs, activeGraph.Graph.CurrentOuterNames()).ToJsonString(JsonOptions));

    [McpServerTool(Name = "libera_graph_enter", Destructive = false, OpenWorld = false)]
    [Description("Open a child graph for editing: a Graph Group, a Spawnable Group, a particle or its stages, a layer container (FieldLayer, TopologyLayer, AttributeLayer), a card that owns a graph (material, texture, model, Custom Topology, Point Attributes), or by name \"localField\", \"localTopology\" or \"constraint\". Returns the graph like libera_graph_read. In the help: which nodes belong into the Local Field and Local Topology graphs.")]
    [McpToolHelp("Navigate into an existing editable child graph: a Graph Group, a Spawnable Group, a layer container (FieldLayer, TopologyLayer, AttributeLayer), the scope's Local Field graph (nodeId \"localField\": the Effect Graph root's or the current Spawnable Group's, created when missing; it holds Primitive, Procedural, Composite, SDF, Derived, Line Velocity and Particle Fields without tags, read by name with World Field nodes in that scope and the scopes below, and the scope's Fluid2D, Fluid3D and FlowMapField nodes with the Owner Matrix / Transform / Matrix Compose / Matrix Multiply nodes that place them; fluids and Flow Map Fields can be added only there; both Field graphs also hold value nodes, wired into the number pins of the cards (radius, strength, delay ...), and a NamedRerouteUsage there reads a NamedRerouteDeclaration of the graph around; a Local Field Collect Libera Particles collects only this effect's own tagged Point Sets and particle systems and pulls toward them), the scope's Local Topology graph (nodeId \"localTopology\": the Effect Graph root's or the current Spawnable Group's, created when missing; Topology Source / rules / Topology Output like World Topology, Sources naming Point Sets, remembering Fields the scope can read or particle systems; its ◆ names are drawn only in that scope and the scopes below, and Topology Points in the Attribute Graph read only the root's) or a card that owns a graph (Custom Topology, Point Attributes: its per-point value graph, with Point Set Point, Point Noise and Point Texture (the colour of a Procedural Texture wired into it, or of an engine texture, at the point's UV); its Render Output's pointAttributes text declares your own columns, e.g. Glow:Float, each an attr_<Name> pin, read on particles by Read Point Attribute). This changes editor navigation only; it creates no runtime instance.")]
    public static async Task<string> EnterGraph(ActiveGraphProvider activeGraph,
        [Description("Group or Spawnable Group node GUID in the current graph, \"localField\" for the scope's Local Field graph, \"localTopology\" for its Local Topology graph, a cardId of the stage Connect of the particle the open graph belongs to (libera_graph_particle_connect), or \"constraint\" for its first Constraint (created when missing).")] string nodeId) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            if (nodeId == "localField")
            {
                if (!graph.EnterCurrentLocalFieldGraph()) throw new McpException("The Local Field graph cannot be opened (read-only document?).");
                return EncodeGraph(graph.CreateCurrentSnapshot(), outer: graph.CurrentOuterNames()).ToJsonString(JsonOptions);
            }
            if (nodeId == "localTopology")
            {
                if (!graph.EnterCurrentLocalTopologyGraph()) throw new McpException("The Local Topology graph cannot be opened (read-only document?).");
                return EncodeGraph(graph.CreateCurrentSnapshot(), outer: graph.CurrentOuterNames()).ToJsonString(JsonOptions);
            }
            if (nodeId == "constraint")
            {
                if (!graph.EnterCurrentParticleConstraint()) throw new McpException("The Constraint cannot be opened (read-only document?).");
                return EncodeGraph(graph.CreateCurrentSnapshot(), outer: graph.CurrentOuterNames()).ToJsonString(JsonOptions);
            }
            if (ConnectCard(graph, nodeId) is { } card && graph.CurrentParticle() is { } particle)
            {
                graph.EnterConnectCard(particle.ParentPath, particle.Particle.Id, card);
                return EncodeGraph(graph.CreateCurrentSnapshot(), outer: graph.CurrentOuterNames()).ToJsonString(JsonOptions);
            }
            var node = FindNode(graph, nodeId);
            if (!graph.EnterGraph(node)) throw new McpException(WhyNotEntered(graph, node));
            return EncodeGraph(graph.CreateCurrentSnapshot(), outer: graph.CurrentOuterNames()).ToJsonString(JsonOptions);
        });

    private static string WhyNotEntered(GraphWorkspaceViewModel graph, GraphNodeViewModel node)
    {
        var what = $"'{node.Name}' ({node.Definition.Kind}) cannot be entered: ";
        if (node.IsComment) return what + "it is a comment. A block title of libera_graph_apply_plan becomes a comment too; look for the node by its kind and name.";
        if (node.ChildGraph is null) return what + "this node has no graph inside.";
        if (node.GroupAsset is not null)
            return what + "it is a module from the library that is locked or cannot be read. libera_graph_describe_group lists its pins and its settings; libera_graph_set_group_instance_value changes a setting.";
        return what + graph.ConnectionStatus;
    }

    [McpServerTool(Name = "libera_graph_up", Destructive = false, OpenWorld = false)]
    [Description("Navigate to the parent editable graph without creating or changing runtime instances. Returns the graph like libera_graph_read.")]
    public static async Task<string> ParentGraph(ActiveGraphProvider activeGraph) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            if (graph.GraphPath.Count == 0)
            {
                throw new McpException("Already at the root graph.");
            }
            graph.NavigateToGraph(graph.GraphPath.Count - 1);
            return EncodeGraph(graph.CreateCurrentSnapshot(), outer: graph.CurrentOuterNames()).ToJsonString(JsonOptions);
        });

    // #398: the package goes to a game, so Core loads it once, as in every export, and counts the graphics memory of its scopes.
    private static (byte[] Bytes, IEnumerable<string> LargeScopes) Checked(SpawnableGroupPackage package)
    {
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        try
        {
            Services.Native.PackageLoadCheck.Require(bytes, "The current graph", "the game");
            return (bytes, Services.Native.GpuMemoryCheck.Require(bytes, package, "The current graph").Select(scope => scope.Warning));
        }
        catch (Exception refused) when (refused is Services.Native.PackageRefusedException or Services.Native.GpuMemoryException) { throw new McpException(refused.Message); }
    }

    [McpServerTool(Name = "libera_graph_compile", ReadOnly = true, OpenWorld = false)]
    [Description("Compile the current graph to an LFXP effect package. notDrawn has one line per target renderer of the project that leaves something out. gameIoPorts lists the named Game I/O ports the game can use; a signal with a Value Type is followed by its value port with the same name. In the help: ports inside Spawnable Groups, signalPosition, the limit of valued firings a frame, and effects that many game objects share.")]
    [McpToolHelp("Compile the current graph to an LFXP effect package. largeGpuMemory has a line for each scope that needs more than half of the graphics memory of an effect. gameIoPorts lists the named Game I/O ports (nodes in the root, a Graph Group or a Spawnable Group; one name is one port. In a Spawnable Group inputs reach every running instance, an Output Signal sends one event per instance that fires, and an Output Property has the value of the youngest running instance); a signal with a Value Type (valueType on Input/Output Signal and Instance Input/Output Signal: Float, Vector2-4, Color, Matrix, World Position) is followed by its value port with the same name and isSignalValue true. An Output Signal with a place of its own (its Position input is wired, or it is in a Spawnable Group with a wired Instance Matrix) is followed by one more port of that name, signalPosition Always or Travelling; every other event has the effect's place. The game fires such a signal with exactly that many values; each firing keeps its own value. An effect accepts 256 valued firings a frame unless the platform profile's signalValuesPerFrame (1-65536) sets another limit; one more returns QueueRejected and is counted (counter signalValueRejects). Launchers (#257: place once, emit through valued signals into Spawnable Groups) need autoDestroyWhenIdle false, else the effect ends when nothing is alive; for hundreds of game objects a frame send points (External Points) instead; see docs emit-without-new-effects.")]
    public static async Task<string> CompileGraph(ActiveGraphProvider activeGraph)
    {
        var (snapshot, options) = await ChatMcpExecution.InvokeAsync(() => (activeGraph.Graph.CreateCompileSnapshot(), VfxCompileOptions.Distribution));
        try
        {
            var package = SpawnableGroupPackage.Compile(snapshot, options: options);
            var (bytes, largeScopes) = Checked(package);
            return JsonSerializer.Serialize(new
            {
                format = "LFXP", version = package.Version, byteOrder = "little-endian",
                gameIoPorts = package.GameIoPorts, globalGameIo = package.GlobalGameIo,
                notDrawn = RendererReport.Of(snapshot).Select(line => line.English),
                largeGpuMemory = largeScopes,
                packageBase64 = Convert.ToBase64String(bytes)
            }, JsonOptions);
        }
        catch (InvalidDataException ex) { throw new McpException(ex.Message); }
    }

    [McpServerTool(Name = "libera_graph_create_node", Destructive = false, OpenWorld = false)]
    [Description("Create one node: kind, and if you want name, parameters (parameter ID to JSON value), x and y; without a place it stands to the right of the others. One undo step; a wrong value creates nothing. For several nodes with wires use libera_graph_apply_plan. A childGraph with short=true lists only ID, kind and name of what is inside: libera_graph_enter opens it. A type that is not usable in the active graph is refused with the reason; libera_graph_list_node_types lists the usable ones.")]
    public static async Task<string> CreateNode(
        ActiveGraphProvider activeGraph,
        [Description("Copy the exact kind field from libera_graph_list_node_types (either a name like Float or a UUID). The qualifiedName is also accepted; typeName alone is not a general identifier.")] string kind,
        [Description("Optional horizontal position.")] double? x = null,
        [Description("Optional vertical position.")] double? y = null,
        [Description("Override the family default; false creates an explicitly typed node.")] bool? isPolymorphic = null,
        [Description("flow (default), compact, or manual.")] string layout = "flow",
        [Description("Default: the name of the type.")] string? name = null,
        [Description("Values by parameter ID.")] IReadOnlyDictionary<string, JsonElement>? parameters = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            ValidatePosition(x, y);
            var graph = activeGraph.Graph;
            GraphLayoutMode mode;
            try { mode = GraphFlowLayout.ParseMode(layout); }
            catch (ArgumentException ex) { throw new McpException(ex.Message); }
            if (mode == GraphLayoutMode.Flow && x is null && y is null)
            {
                x = graph.Nodes.Select(node => GraphFlowLayout.Bounds(node).Right + 160).DefaultIfEmpty(80).Max();
                y = graph.Nodes.Select(node => node.Y).DefaultIfEmpty(80).Min();
            }
            var parsed = ParseKind(kind, graph);
            var polymorphic = isPolymorphic ?? GraphPolymorphism.TryFamily(parsed, out _);
            if (name is null && parameters is not { Count: > 0 }) return WithDivideHint(graph, SerializeNode(graph, graph.CreateNode(parsed, x, y, polymorphic).Id));
            try { return WithDivideHint(graph, SerializeNode(graph, graph.CreateNodeWithValues(parsed, x, y, polymorphic, name, parameters))); }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException) { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_compile_spawnable", ReadOnly = true, OpenWorld = false)]
    [Description("Compile Signal or Spawnable graphs to an LFXP package and inspect its templates, per-pin CaptureAtSpawn/Live mappings, render configurations, GPU snapshots and executable GPU payloads. This also supports Signal graphs without Spawnable Groups. Signals connected to a Spawnable enqueue runtime instances, not editor graph copies. Engine adapters consume lifecycle events; no engine objects are created by this tool.")]
    public static async Task<string> CompileSpawnable(ActiveGraphProvider activeGraph)
    {
        var (snapshot, options, document) = await ChatMcpExecution.InvokeAsync(() =>
            (activeGraph.Graph.CreateCompileSnapshot(), VfxCompileOptions.Distribution, activeGraph.Graph.CreateSnapshot()));
        try
        {
            var package = SpawnableGroupPackage.Compile(snapshot, options: options);
            var (bytes, _) = Checked(package);
            return JsonSerializer.Serialize(new
            {
                format = "LFXP",
                version = package.Version,
                packageBase64 = Convert.ToBase64String(bytes),
                signalPassthroughTypeId = SpawnableGroupPackage.SignalPassthroughTypeId,
                package.AutoDestroyWhenIdle,
                package.FixedStepRate,
                package.FixedStepMaxSteps,
                gameIoPorts = package.GameIoPorts, globalGameIo = package.GlobalGameIo,
                rootRenderConfigurationBase64 = Convert.ToBase64String(package.RootRenderConfiguration),
                rootGpuProgramsBase64 = Convert.ToBase64String(package.RootGpuPrograms),
                cpuProgramsBase64 = Convert.ToBase64String(package.CpuPrograms),
                package.RootGpuContainers,
                // #290: what Finish without a time waits for, for GPU particles at the effect root.
                rootGpuLifetime = GpuRootLifetime.Of(Converter.Cpu.RunsOnLowering.InEditor(snapshot), Converter.Cpu.RunsOnLowering.InEditor(document)) is { } gpuLife ? new
                {
                    seconds = gpuLife.FinishSeconds,
                    automaticEndSeconds = gpuLife.Seconds, // with the children of GPU events still to come
                    withoutLongestLifetime = gpuLife.Unbounded,
                    note = gpuLife.Unbounded.Count == 0 ? null
                        : "Finish without a time does not wait for these (give Finish a time, or write a Lifetime with an upper limit), and engines do not play the effect with End automatically when idle on."
                } : null,
                package.OnStartNodeId,
                package.OnDestroyNodeId,
                package.HasDeferredSignals,
                package.HasChildDeferredSignals,
                package.HasLiveInputs,
                package.DestroyRoutes,
                package.SignalRoutes,
                templates = package.Templates.Select(template => new
                {
                    template.ContainerId,
                    template.SignalTypeId,
                    gpuProgramsBase64 = Convert.ToBase64String(template.GpuPrograms),
                    cpuProgramsBase64 = Convert.ToBase64String(template.CpuPrograms),
                    capturePolicy = template.Inputs.Any(input => input.IsLive) ? "PerPin" : "CaptureAtSpawn",
                    template.Inputs,
                    template.CapturedInputs,
                    template.LiveInputs,
                    template.PausedBy,
                    template.Outputs,
                    template.SignalInputs,
                    template.SignalOutputs,
                    template.Lifecycle,
                    renderConfigurationBase64 = Convert.ToBase64String(template.RenderConfiguration),
                    template.GpuContainers
                }),
                lifecycle = new { life = "directly at the effect root or inside a Spawnable Group, one in each; absent means that instance is infinite",
                    root = "a Life Time ends the effect when it is over, whatever AutoDestroyWhenIdle says; without one AutoDestroyWhenIdle starts the end once root-local work drains; otherwise the host calls Finish (natural end: Owner Destroy, On Destroy; optional time) or Stop (immediate, no On Destroy)",
                    destroy = "natural expiry only; frozen outputs routed before finalize",
                    stop = "no Destroy", reset = "no Destroy", instanceIdScope = "pool" }
            }, JsonOptions);
        }
        catch (InvalidDataException ex) { throw new McpException(ex.Message); }
    }

    [McpServerTool(Name = "libera_spawnable_runtime_capabilities", ReadOnly = true, OpenWorld = false)]
    [Description("Describe Spawnable Group runtime identity and capture semantics. Runtime instance value telemetry is not yet exposed to MCP; unscoped preview watches must not be interpreted as instance values.")]
    public static string SpawnableRuntimeCapabilities() => JsonSerializer.Serialize(new
    {
        instanceIdentity = new[] { "containerId", "instanceId" },
        valueIdentity = new[] { "containerId", "templateNodeId", "instanceId" },
        capturePolicy = "PerPin",
        defaultCapturePolicy = "CaptureAtSpawn",
        supportedCapturePolicies = new[] { "CaptureAtSpawn", "Live" },
        lifecycle = new[] { "onStartOnce", "spawn", "capturedLifeTime", "naturalDestroy", "manualStop", "reset" },
        localDestroyRouting = "root sibling Spawnables directly or via one Delay; frozen child outputs captured before finalize",
        localSignalRouting = "incoming local signals broadcast to active child instances; Spawn creates a new instance and natural Destroy remains per-instance; output signals preserve their source instance",
        deferredSignals = "Signal Delay uses the owning root or Spawnable local time; pending continuations retain the owner past Life Time",
        engineLifecyclePreviewAvailable = false,
        editorNativeLifecyclePreviewAvailable = true,
        previewExecutionOwner = "editor-native (requires matching LIBERAFX_PREVIEW_NATIVE_LIBRARY); UE renders evaluated defaults only",
        runtimeValueTelemetryAvailable = false,
        editorNodesAreRuntimeInstances = false
    }, JsonOptions);

    [McpServerTool(Name = "libera_graph_describe_runtime_outputs", ReadOnly = true, OpenWorld = false)]
    [Description("Which runtime nodes hold the values of a node's output pins: runtimeNodeId for value watching, sourceComponent for scalar Break outputs. A Matrix of the game has four FloatX4 rows; any other is one value that cannot be watched: watch a Break Matrix. Evaluates nothing.")]
    public static async Task<string> DescribeRuntimeOutputs(ActiveGraphProvider activeGraph,
        [Description("GUID of the node whose runtime outputs should be described.")] string nodeId) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var workspace = activeGraph.Graph;
            var node = FindNode(workspace, nodeId);
            var snapshot = workspace.CreateCurrentSnapshot();
            workspace.ValidateLevel(snapshot);
            var names = workspace.CurrentOuterNames();
            var problems = GraphTypeDiagnostics.Analyze(snapshot, outer: names);
            if (problems.Count != 0) throw new McpException("Fix graph type mismatches before resolving runtime outputs.");
            // The program that plays: matrices are typed values in it, and only the ones of the host are rows.
            var expanded = Converter.Cpu.NodeContent.Expand(snapshot, node.Id, out var lines);
            var program = GraphPolymorphism.LowerWithOutputs(GroupBoundaryLowering.LowerGroupContents(expanded), typedMatrices: true);
            object Output(string? portId, Guid source, string? sourcePort, string? type)
            {
                // The card of a content is gone: one of its lines gives the value.
                if (lines.TryGetValue(sourcePort ?? "", out var line)) (source, sourcePort) = line;
                var rows = program.Outputs.TryGetValue((source, sourcePort), out var made) ? made : [new(source, sourcePort)];
                return new
                {
                    portId,
                    type,
                    bindings = rows.Select((binding, index) =>
                    {
                        var runtime = program.Graph.Nodes.FirstOrDefault(item => item.Id == binding.NodeId) is { } lowered ? GraphNodeDefinition.Find(lowered.Kind) : null;
                        var component = runtime?.TypeName.StartsWith("BreakVector", StringComparison.Ordinal) == true
                            ? runtime.OutputPorts!.ToList().FindIndex(output => output.Id == binding.PortId) : 0;
                        return new { row = rows.Count == 4 ? (int?)index : null, runtimeNodeId = binding.NodeId, runtimePortId = binding.PortId, sourceComponent = component };
                    }).ToArray()
                };
            }
            if (node.Definition.Kind == GraphNodeKind.GraphGroup && node.ChildGraph is { } child)
            {
                var outputs = child.Nodes.Where(item => GroupBoundarySchema.IsOutput(item.Kind) &&
                    item.PortCategory == GraphPortCategory.Parameter).ToArray();
                if (outputs.Length == 0) throw new McpException("This group has no numeric output pins.");
                return JsonSerializer.Serialize(new
                {
                    authoringNodeId = node.Id,
                    outputs = outputs.Select(item => Output(GroupBoundarySchema.OutputPortId(item.Id), item.Id,
                        GraphMatrixTypes.IsMatrix(item.PortType) ? "value" : null, item.PortType))
                }, JsonOptions);
            }
            var definition = GraphPolymorphism.Resolve(snapshot, names)[node.Id];
            var ports = definition.OutputPorts?.Select(port => (string?)port.Id).ToArray() ?? [null];
            if (ports.Any(port => definition.GetOutputPortType(port) is not ("Float" or "FloatX2" or "FloatX3" or "FloatX4" or "Color" or "Matrix" or "Matrix3x3" or "Matrix3x4" or "Matrix4x4")))
                throw new McpException("Runtime value bindings are available only for numeric and Matrix output pins.");
            return JsonSerializer.Serialize(new
            {
                authoringNodeId = node.Id,
                outputs = ports.Select(port => Output(port, node.Id,
                    GroupBoundarySchema.IsInput(node.Definition.Kind) && GraphMatrixTypes.IsMatrix(node.PortType) ? "value" : port, definition.GetOutputPortType(port)))
            }, JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_describe_spawnable", ReadOnly = true, OpenWorld = false)]
    [Description("Describe an editable Spawnable Group's synchronized signal and typed capture-at-spawn ports and child template. No runtime instance is created.")]
    public static async Task<string> DescribeSpawnable(ActiveGraphProvider activeGraph,
        [Description("Spawnable Group node GUID.")] string nodeId) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var group = FindNode(activeGraph.Graph, nodeId);
            if (!group.IsSpawnableGroup || group.ChildGraph is null) throw new McpException("Node is not a Spawnable Group.");
            return JsonSerializer.Serialize(new
            {
                containerId = group.Id,
                capturePolicy = "CaptureAtSpawn",
                signalInput = "spawn",
                ports = group.ChildGraph.Nodes.Where(node => SpawnableGroupSchema.IsInput(node.Kind))
                    .Select(node => new { portId = SpawnableGroupSchema.PortId(node.Id), templateNodeId = node.Id,
                        node.Name, node.PortType }),
                maxInputLanes = SpawnableGroupSchema.MaxInputLanes,
                childGraph = group.ChildGraph
            }, JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_describe_group", ReadOnly = true, OpenWorld = false)]
    [Description("Describe an ordinary Group's (or module's, also a locked one's) scoped Property and Signal pins, and in settings its exposed items: exposedItemId, editor type, limits and present value, for libera_graph_set_group_instance_value. Port IDs are stable within this instance and are used by libera_graph_connect_nodes. Name is the boundary node's authored name; displayName is the label shown on the group pin.")]
    public static async Task<string> DescribeGroup(ActiveGraphProvider activeGraph,
        [Description("Group node GUID in the current graph.")] string nodeId) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var group = FindNode(activeGraph.Graph, nodeId);
            if (group.Definition.Kind != GraphNodeKind.GraphGroup || group.ChildGraph is null)
                throw new McpException("Node is not an ordinary Graph Group.");
            return JsonSerializer.Serialize(new
            {
                containerId = group.Id,
                inputs = group.ChildGraph.Nodes.Where(node => GroupBoundarySchema.IsInput(node.Kind))
                    .Select(node => new { portId = GroupBoundarySchema.InputPortId(node.Id),
                        boundaryNodeId = node.Id, node.Name,
                        displayName = group.InputPorts.Single(port => port.Id == GroupBoundarySchema.InputPortId(node.Id)).Name,
                        node.PortType, node.PortCategory }),
                outputs = group.ChildGraph.Nodes.Where(node => GroupBoundarySchema.IsOutput(node.Kind))
                    .Select(node => new { portId = GroupBoundarySchema.OutputPortId(node.Id),
                        boundaryNodeId = node.Id, node.Name,
                        displayName = group.OutputPorts.Single(port => port.Id == GroupBoundarySchema.OutputPortId(node.Id)).Name,
                        node.PortType, node.PortCategory }),
                settings = GroupSettings(group)
            }, JsonOptions);
        });

    // The exposed items of a group with the value that this instance uses: its own, or the one inside the shared group.
    private static object[] GroupSettings(GraphNodeViewModel group)
    {
        var inside = group.ChildGraph!.Nodes.ToDictionary(node => node.Id);
        var own = (group.GroupOverrides ?? []).ToDictionary(value => value.ItemId, value => value.Components);
        return (group.ChildGraph.ExposedItems ?? []).OrderBy(item => item.Order).Select(item =>
        {
            var values = own.GetValueOrDefault(item.Id)?.Select(part => part.Curve is { } curve ? (object?)curve : part.Value).ToArray() ??
                item.Targets.Select(target => inside.GetValueOrDefault(target.NodeId) is not { } node ? null
                    : target.ParameterId is null ? node.Curve : node.Parameters?.FirstOrDefault(parameter => parameter.Id == target.ParameterId)?.Value ??
                        (object?)GraphNodeDefinition.Find(node.Kind)?.Parameters.FirstOrDefault(parameter => parameter.Id == target.ParameterId)?.DefaultValue).ToArray();
            return (object)new
            {
                exposedItemId = item.Id, item.Name, item.Description, item.Category, item.Editor, item.Minimum, item.Maximum,
                value = values.Length == 1 ? values[0] : values, isOwnValue = own.ContainsKey(item.Id)
            };
        }).ToArray();
    }

    [McpServerTool(Name = "libera_graph_connect_nodes", Destructive = false, OpenWorld = false)]
    [Description("Connect two pins: sourceId, sourcePortId, targetId, targetPortId. An input takes one wire (Signal inputs take several): remove the old wire first with libera_graph_disconnect_nodes. A Group Input or another input or output card without a wire takes the type of this one. In a Procedural Texture or Material an input for a direction (FloatX3) refuses a number and a UV; the others take every width. A refusal names the ports that exist.")]
    public static async Task<string> ConnectNodes(
        ActiveGraphProvider activeGraph,
        [Description("Source node ID.")] string sourceId,
        [Description("Target node ID.")] string targetId,
        [Description("Optional input port ID; defaults to the first input, or, when only one of it and the value is a matrix, to the first input of that type.")] string? targetPortId = null,
        [Description("Output port ID. Needed when the node has more than one output (for example BreakVector4.w); the only output is taken by itself.")] string? sourcePortId = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var source = FindNode(graph, sourceId);
            var target = FindNode(graph, targetId);
            if (!graph.TryConnectNodes(source, target, out var error, targetPortId, sourcePortId, takeType: true))
            {
                var taken = error == GraphWorkspaceViewModel.InputTaken ? graph.Connections.FirstOrDefault(edge => edge.Target == target &&
                    edge.TargetPortId == GraphWorkspaceViewModel.NamedInput(source, sourcePortId, target, targetPortId)) : null;
                throw new McpException(GraphPortMessages.Explain(error ?? "The connection could not be created.", source, sourcePortId, target, targetPortId,
                    taken is null ? null : $"'{taken.Source.Name}' ({taken.Source.Id}) {GraphPortMessages.Port(taken.SourcePortId)}; remove that wire first (libera_graph_disconnect_nodes)"));
            }
            var connection = graph.Connections.Last();
            return JsonSerializer.Serialize(new GraphConnectionSnapshot(source.Id, target.Id,
                connection.TargetPortId, connection.SourcePortId), JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_insert_reroute", Destructive = false, OpenWorld = false)]
    [Description("Insert a reroute on an existing exact connection as one undoable edit. Read port IDs with libera_graph_read; null denotes an unnamed port.")]
    public static async Task<string> InsertReroute(ActiveGraphProvider activeGraph,
        [Description("Source node GUID.")] string sourceId,
        [Description("Destination node GUID.")] string targetId,
        [Description("Horizontal graph position.")] double x,
        [Description("Vertical graph position.")] double y,
        [Description("Exact source port ID, or null for an unnamed port.")] string? sourcePortId = null,
        [Description("Exact destination port ID, or null for an unnamed port.")] string? targetPortId = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            ValidatePosition(x, y);
            var graph = activeGraph.Graph;
            var source = FindNode(graph, sourceId);
            var target = FindNode(graph, targetId);
            var connection = graph.Connections.SingleOrDefault(edge => edge.Source == source && edge.Target == target &&
                edge.SourcePortId == sourcePortId && edge.TargetPortId == targetPortId);
            if (connection is null)
            {
                throw new McpException("The specified connection does not exist; read the graph for exact port IDs.");
            }
            var reroute = graph.InsertRerouteOnConnection(connection, x, y);
            if (reroute is null)
            {
                throw new McpException("The reroute could not be inserted in this graph.");
            }
            return SerializeNode(graph, reroute.Id);
        });

    [McpServerTool(Name = "libera_graph_remove_reroute", OpenWorld = false)]
    [Description("Remove a connected reroute and reconnect its upstream source to its destinations in one undoable edit.")]
    public static async Task<string> RemoveReroute(ActiveGraphProvider activeGraph,
        [Description("Reroute node GUID in the current graph.")] string nodeId) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            try
            {
                graph.RemoveRerouteAndReconnect(node);
            }
            catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException or ArgumentException)
            {
                throw new McpException(ex.Message);
            }
            return JsonSerializer.Serialize(new { removedNodeId = node.Id }, JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_rename_node", OpenWorld = false)]
    [Description("Rename a node in the active graph.")]
    public static async Task<string> RenameNode(
        ActiveGraphProvider activeGraph,
        [Description("Node ID.")] string nodeId,
        [Description("New non-empty node name.")] string name) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            if (string.IsNullOrWhiteSpace(name))
                throw new McpException("The node name must not be empty.");
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            graph.RenameNode(node, name);
            return SerializeNode(graph, node.Id);
        });

    [McpServerTool(Name = "libera_graph_replace_unknown_node", Destructive = true, OpenWorld = false)]
    [Description("Replace an unknown node (its definition is missing, shown as 'Unknown node') in the active graph with an installed node type. Keeps the id, name, position and parameters with the same id and type; wires follow ports with the same id or name. Returns the node and the wires that found no port (removed). One undoable edit.")]
    public static async Task<string> ReplaceUnknownNode(
        ActiveGraphProvider activeGraph,
        [Description("Node ID of the unknown node.")] string nodeId,
        [Description("Replacement node type: kind, qualified name or type UUID from libera_graph_list_node_types.")] string nodeType) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            if (!GraphNodeDefinition.TryFind(nodeType, out var definition) || UnknownNodes.IsUnknown(definition!))
                throw new McpException("Unknown replacement node type.");
            try
            {
                var dropped = graph.ReplaceUnknownNode(node, definition!.Kind);
                return JsonSerializer.Serialize(new
                {
                    node = JsonDocument.Parse(SerializeNode(graph, node.Id)).RootElement,
                    droppedConnections = dropped.Select(edge => new
                    {
                        source = edge.SourceNodeId, sourcePort = edge.SourcePortId,
                        target = edge.TargetNodeId, targetPort = edge.TargetPortId
                    })
                });
            }
            catch (Exception ex) when (ex is InvalidOperationException or InvalidDataException)
            {
                throw new McpException(ex.Message);
            }
        });

    [McpServerTool(Name = "libera_graph_move_node", OpenWorld = false)]
    [Description("Move a node to an absolute position in the active graph.")]
    public static async Task<string> MoveNode(
        ActiveGraphProvider activeGraph,
        [Description("Node ID.")] string nodeId,
        [Description("Horizontal position.")] double x,
        [Description("Vertical position.")] double y) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            ValidatePosition(x, y);
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            graph.MoveNode(node, x, y);
            return SerializeNode(graph, node.Id);
        });

    [McpServerTool(Name = "libera_graph_set_parameter", Destructive = false, OpenWorld = false)]
    [Description("Set one parameter of a node as JSON (undoable). IDs, types, defaults: libera_graph_list_node_types, summaryOnly=false; enums: libera_graph_list_enums. Several values at once: libera_graph_apply_plan. Numbers and vectors take a formula: =time * 2. A 'curve': an array of {time, value, interpolation: cubic, linear or constant, in, out}. In the help: hidden renderer parameters (renderTarget, targetBlend, sortGroup, sortOrder, boundsMode, boundsPadding, boundsCenter, boundsExtent), Sequence outputs, colorKeys.")]
    [McpToolHelp("Set one existing node parameter as a JSON value using undo history. Read IDs/types/defaults with libera_graph_list_node_types using summaryOnly=false. Use libera_graph_list_enums for enum values. A formula ('=' and Carina text: + - * /, calls such as sin(time) or clamp(noise1.value, 0, 1), names of other nodes in this graph, name.parameter for a number of another node) becomes one ordinary node for each calculation, hidden behind the field; libera_graph_read shows them with 'expressionOwner'. A vector takes vector3(x, y, z). A mistake changes nothing and is said with its column. For Sequence, parameterId='outputs', value=1..32; shrinking removes trailing pins and their connections in the same undo step. Sequence output IDs then_0, then_1, etc. remain stable. Renderer cards (CPU, GPU and Direct Draw renderers, including the Ribbon renderers) have a hidden 'renderTarget' string: '' draws into the Framebuffer, a project render target slot name (for example Distortion) puts the renderer under that Render Texture target, where it writes its material's RGBA (Sprite, Model, Metaball and Ribbon cards all take a slot; an unknown slot fails to compile). They also have 'targetBlend': '' uses the slot's blend, or Add, Max, Alpha or Multiply overrides it for this renderer (ignored under the Framebuffer). Their place in the Draw Stack is 'sortGroup' (string: a Sort Group name of the renderer's scope, '' = the first group; an unknown name compiles into the first group) and 'sortOrder' (int: lower draws first inside its scope, Target and group; ties keep graph order); prefer libera_draw_order_move, which renumbers the section. Bounds (Advanced, metres in the scope owner's space): 'boundsMode' string Auto (the engine measures the drawn instances) or Fixed (the box below); GPU renderers and a Ribbon renderer that draws GPU particles' topology must be Fixed. 'boundsPadding' float >= 0 added on every side (default 0.5 CPU/Direct, 0 GPU). 'boundsCenter' and 'boundsExtent' vector3 (centre and half size, every half size > 0; default [0,0,0] and [5,5,5]) are used only when Fixed. Invalid bounds fail to compile, naming the renderer. A 'curve' parameter is an array of keys {time, value, interpolation: cubic, linear or constant, in, out}, any number of them. A 'colorKeys' parameter (keys of ImageColorRamp) is an array of {position, color: [r, g, b, a]}: only the keys between the first and the last, which are the parameters lower, startRed.. and upper, endRed.. (of ColorRamp: start and end).")]
    public static async Task<string> SetParameter(
        ActiveGraphProvider activeGraph,
        [Description("Existing node GUID.")] string nodeId,
        [Description("Parameter ID from the node definition, for example value.")] string parameterId,
        [Description("Actual JSON value, not JSON encoded as a string: a number, boolean, string, or component array matching the parameter type.")] JsonElement value) =>
        await await ChatMcpExecution.InvokeAsync(async () =>
        {
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            try
            {
                if (graph.IsPointFileSetting(node, parameterId)) await graph.SetPointFileSettingAsync(node, parameterId, value); // #115: it reads the file
                else if (!graph.SetFormulaOrNumber(node, parameterId, value)) graph.SetParameter(node, parameterId, value);
            }
            catch (Converter.Language.LineSyntaxException error) { throw new McpException($"The formula is wrong at column {error.Column}: {error.Message}"); }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException)
            { throw new McpException(ex.Message); }
            return WithLostWires(graph, parameterId == RunsOnSetting.ParameterId ? WithNotRunning(graph, node.Id, SerializeNode(graph, node.Id)) : SerializeNode(graph, node.Id));
        });

    // #562: a card that is switched to the GPU says what does not run there. The nodes and wires stay.
    private static string WithNotRunning(GraphWorkspaceViewModel graph, Guid card, string answer)
    {
        var root = graph.DocumentSnapshot();
        var result = JsonNode.Parse(answer)!.AsObject();
        result["notRunning"] = new JsonArray([.. RunsOnProblems.All(root).Where(item => item.Problem.Node.Id == card || item.Problem.Path.Contains(card)).Select(item => (JsonNode)new JsonObject
        {
            ["nodeId"] = item.Problem.Node.Id.ToString("D"), ["name"] = item.Problem.Node.Name, ["place"] = NodeAvailability.OwnerNames(root, item.Problem.Path),
            ["reason"] = NodeAvailability.Describe(item.Problem), ["effectStillPlays"] = item.Problem.Plays,
            ["line"] = CodeText.Find(root, item.Problem.Node.Id)?.Place.Line // of the text, when it stands in a Code node
        })]);
        return result.ToJsonString(JsonOptions);
    }

    // An edit inside a material, texture or model can take a pin away from the owner; the wire to it goes too, in a graph that the caller does not see.
    private static string WithLostWires(GraphWorkspaceViewModel graph, string answer)
    {
        if (graph.LostOuterWires.Count == 0) return answer;
        var result = JsonNode.Parse(answer)!.AsObject();
        result["removedOuterWires"] = JsonSerializer.SerializeToNode(graph.LostOuterWires, JsonOptions);
        return result.ToJsonString(JsonOptions);
    }

    [McpServerTool(Name = "libera_graph_expose_parameter", Destructive = false, OpenWorld = false)]
    [Description("Expose a direct child node parameter on its containing group. The active graph must be inside an editable group. Uses the same validation and undo history as the inspector.")]
    public static async Task<string> ExposeParameter(ActiveGraphProvider activeGraph,
        [Description("GUID of a direct child node in the group being edited.")] string nodeId,
        [Description("Parameter ID from the node's parameters.")] string parameterId) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            try
            {
                var id = graph.PublishGroupParameter(FindNode(graph, nodeId), parameterId);
                return JsonSerializer.Serialize(new { exposedItemId = id }, JsonOptions);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or
                                       InvalidOperationException or ArgumentException)
            { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_expose_curves", Destructive = false, OpenWorld = false)]
    [Description("Expose one to four Scalar F-Curves in component order on the containing group. The active graph must be inside an editable group.")]
    public static async Task<string> ExposeCurves(ActiveGraphProvider activeGraph,
        [Description("One to four FloatFCurve GUIDs in X/Y/Z/W order.")] string[] nodeIds) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            try
            {
                if (nodeIds is null || nodeIds.Length is < 1 or > 4)
                {
                    throw new ArgumentException("Supply one to four curve node IDs.");
                }
                var id = graph.PublishGroupCurves(nodeIds.Select(nodeId => FindNode(graph, nodeId)).ToArray());
                return JsonSerializer.Serialize(new { exposedItemId = id }, JsonOptions);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or
                                       InvalidOperationException or ArgumentException)
            { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_set_group_instance_value", Destructive = false, OpenWorld = false)]
    [Description("Set an exposed setting of a module or group on this instance only; the shared group does not change. libera_graph_describe_group lists the settings with IDs, editor types and present values. Editor 'parameter' takes the JSON value, 'curve' one object {\"keys\": [{\"timeSeconds\": 0, \"value\": 1, \"interpolation\": \"Linear\"}]}. In the help: vector and colour curves, slopes.")]
    [McpToolHelp("Set an exposed group item (a setting of a module) on this instance without changing the shared group. libera_graph_describe_group lists the items with their IDs, editor types and present values. For editor 'parameter' pass the JSON value. The Color Keys of Color over Life are an array of {position, color: [r, g, b, a]}: only the keys between Start Color (0) and End Color (1), at most 14. For 'curve' pass one F-Curve object {\"keys\": [{\"timeSeconds\": 0, \"value\": 1, \"interpolation\": \"Linear\"}]}; for vector2Curve, vector3Curve, vector4Curve and colorCurve an array of 2, 3, 4 and 4 such objects. Per key inSlope and outSlope (0) and id are optional; interpolation is Constant, Linear or Cubic. This is not the format of an Image Curve, whose parameter 'curve' is [{time, value, interpolation, in, out}] (libera_graph_set_parameter).")]
    public static async Task<string> SetGroupInstanceValue(
        ActiveGraphProvider activeGraph,
        [Description("GUID of the group instance in the active graph.")] string nodeId,
        [Description("Stable exposed-item GUID: exposedItemId in the settings of libera_graph_describe_group.")] string exposedItemId,
        [Description("JSON parameter value, an object with a keys array for a curve, or a matching array for vector and color curves.")] JsonElement value) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            try
            {
                if (!Guid.TryParse(exposedItemId, out var itemId) || itemId == Guid.Empty)
                    throw new ArgumentException("Invalid exposed item GUID.");
                var item = node.ChildGraph?.ExposedItems?.SingleOrDefault(candidate => candidate.Id == itemId)
                    ?? throw new InvalidOperationException($"'{node.Name}' has no exposed item {itemId}. libera_graph_describe_group lists its settings with their IDs.");
                GroupInstanceComponent[] components = item.Editor switch
                {
                    "parameter" => [new(value.Clone())],
                    "curve" => [new(Curve: JsonSerializer.Deserialize<FCurveSnapshot>(CompleteKeys(value), JsonOptions)
                        ?? throw new ArgumentException("An F-Curve is required."))],
                    "vector2Curve" or "vector3Curve" or "vector4Curve" or "colorCurve" =>
                        (JsonSerializer.Deserialize<FCurveSnapshot[]>(CompleteKeys(value), JsonOptions)
                        ?? throw new ArgumentException("An array of F-Curves is required."))
                        .Select(curve => new GroupInstanceComponent(Curve: curve)).ToArray(),
                    _ => throw new InvalidOperationException("The exposed editor type is unsupported.")
                };
                graph.SetGroupInstanceValue(node, new(itemId, components));
                return SerializeNode(graph, node.Id);
            }
            catch (Exception ex) when (ex is JsonException or InvalidDataException or InvalidOperationException or ArgumentException)
            { throw new McpException(ex.Message); }
        });

    // A curve key without an ID or slopes gets a new ID and flat slopes, as in libera_graph_set_curve.
    private static JsonNode? CompleteKeys(JsonElement value)
    {
        var node = JsonNode.Parse(value.GetRawText());
        foreach (var curve in node is JsonArray curves ? curves.AsEnumerable() : [node])
            if (curve is JsonObject parts && parts.FirstOrDefault(part => part.Key.Equals("keys", StringComparison.OrdinalIgnoreCase)).Value is JsonArray keys)
                foreach (var key in keys.OfType<JsonObject>())
                    foreach (var (name, missing) in new (string, Func<JsonNode>)[] { ("Id", () => Guid.NewGuid()), ("InSlope", () => 0), ("OutSlope", () => 0) })
                        if (!key.Any(part => part.Key.Equals(name, StringComparison.OrdinalIgnoreCase))) key[name] = missing();
        return node;
    }

    [McpServerTool(Name = "libera_graph_configure_group_item", Destructive = false, OpenWorld = false)]
    [Description("Configure an exposed item on an editable group. Supply the complete item from the graph snapshot; its ID, editor type and targets cannot be changed. Uses the same validation, asset lock and undo history as the inspector.")]
    public static async Task<string> ConfigureGroupItem(
        ActiveGraphProvider activeGraph,
        [Description("Group node GUID in the current graph.")] string nodeId,
        [Description("Complete exposed item from childGraph.exposedItems; keep the id, editor and targets.")] GroupExposedItem item) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            try { graph.UpdateGroupExposedItem(node, item); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or
                                       InvalidOperationException or ArgumentException)
            { throw new McpException(ex.Message); }
            return SerializeNode(graph, node.Id);
        });

    [McpServerTool(Name = "libera_graph_reset_group_instance_value", Destructive = false, OpenWorld = false)]
    [Description("Remove one exposed-item instance override, restoring the shared group default. Uses the editor's undo history.")]
    public static async Task<string> ResetGroupInstanceValue(ActiveGraphProvider activeGraph,
        [Description("Group instance GUID in the current graph.")] string nodeId,
        [Description("Stable exposed-item GUID: exposedItemId in the settings of libera_graph_describe_group.")] string exposedItemId) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            if (!Guid.TryParse(exposedItemId, out var itemId) || itemId == Guid.Empty)
                throw new McpException("Invalid exposed item GUID.");
            try { graph.ResetGroupInstanceValue(node, itemId); }
            catch (InvalidOperationException ex) { throw new McpException(ex.Message); }
            return SerializeNode(graph, node.Id);
        });

    [McpServerTool(Name = "libera_graph_delete_node", OpenWorld = false)]
    [Description("Delete a node and its connections from the active graph. A Named Reroute Declaration is refused while usages read it. Inside a material, texture or model, a pin of the owner can go with the node: removedOuterWires then lists the wires that went with it in the parent graph.")]
    public static async Task<string> DeleteNode(
        ActiveGraphProvider activeGraph,
        [Description("Node ID.")] string nodeId) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            var id = node.Id;
            if (node.IsNamedRerouteDeclaration && GraphWorkspaceViewModel.GetNamedRerouteName(node) is { Length: > 0 } name &&
                graph.Nodes.Where(other => other.IsNamedRerouteUsage && GraphWorkspaceViewModel.GetNamedRerouteName(other) == name).ToArray() is { Length: > 0 } usages)
                throw new McpException($"Named Reroute '{name}' is still read by {usages.Length} usage nodes: {string.Join(", ", usages.Select(usage => usage.Id))}. Delete them first.");
            graph.DeleteNode(node);
            return WithLostWires(graph, JsonSerializer.Serialize(new { deletedNodeId = id }, JsonOptions));
        });

    [McpServerTool(Name = "libera_graph_apply_plan", Destructive = false, OpenWorld = false)]
    [Description("Add nodes with their values and wires, and change values of existing nodes, in one undoable edit: all of it, or nothing when one value or wire is wrong. layout='flow' places the nodes; the default manual needs x/y. From about 15 nodes on divide the graph into blocks, one task each (a plan of 40 nodes or more needs them). Existing nodes never move. connections join nodes of this plan by their keys (sourceKey, targetKey), not by IDs; [] when there are none. Returns the added nodes with key and new ID. In the help: layouts, and how blocks are drawn.")]
    [McpToolHelp("All or nothing: nodes, values, wires and changes are one undoable edit, and a plan with a wrong value or wire changes nothing; the answer names every wrong value. layout='flow' uses dependency order, node dimensions and ports without viewport wrapping; omit x/y for automatic positions. Explicit x/y pairs are fixed. compact is an explicit four-column alternative. Default manual requires x/y and preserves existing behavior. Existing nodes never move; connection keys refer only to this plan. Divide every graph of about 15 nodes or more into blocks, one task each: a block becomes a comment frame with a title and a text around its nodes, blocks stand from top to bottom in the given order, and values between blocks become Named Reroutes by themselves. A plan of 40 nodes or more without blocks is refused. The answer has the added nodes with the key of the plan and their new IDs, the changed nodes and the wires of the added ones; libera_graph_read reads the whole graph.")]
    public static async Task<string> ApplyGraphPlan(
        ActiveGraphProvider activeGraph,
        [Description("Nodes with unique keys, kind and name, and their values in parameters (parameter ID to JSON value). Omit x/y for automatic flow/compact layout; provide both to fix a position.")] IReadOnlyList<LiberaFxMcpPlanNode> nodes,
        [Description("Connections between sourceKey and targetKey from this plan; use an empty array for none.")] IReadOnlyList<LiberaFxMcpPlanConnection> connections,
        [Description("manual, flow, or compact. Manual requires an explicit x/y pair for every node.")] string layout = "manual",
        [Description("The blocks of the graph, in the order in which the effect shows them: key, title and a text of one or two lines that says what the block does. Every node then names its block and omits x/y; layout is not used.")] IReadOnlyList<LiberaFxMcpPlanBlock>? blocks = null,
        [Description("New values for nodes that the active graph has already: nodeId and parameters (parameter ID to JSON value). nodes may then be empty.")] IReadOnlyList<LiberaFxMcpPlanChange>? changes = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            if (nodes is null || connections is null)
                throw new McpException("Both nodes and connections arrays are required.");
            if (nodes.Any(node => node is null) || connections.Any(connection => connection is null))
                throw new McpException("Plan arrays must not contain null entries.");

            if (changes?.Any(change => change is null) == true) throw new McpException("Plan arrays must not contain null entries.");
            var ids = nodes.Select(_ => Guid.NewGuid()).ToArray();
            var divided = blocks is { Count: > 0 };
            if (!divided && nodes.Count >= GraphPlanBlocks.Required)
                throw new McpException($"A plan of {nodes.Count} nodes needs blocks: give blocks (key, title, text), one for each task, and the block key of every node. See the operator skill.");
            if (!divided && nodes.Any(node => node.Block is not null))
                throw new McpException("A node names a block, but the plan has no blocks.");
            GraphLayoutMode mode;
            try { mode = GraphFlowLayout.ParseMode(layout); }
            catch (ArgumentException ex) { throw new McpException(ex.Message); }
            var codes = new Dictionary<string, GraphSnapshot>(StringComparer.Ordinal);
            for (var index = 0; index < nodes.Count; index++)
            {
                if (nodes[index].Code is not { } code) continue;
                if (ParseKind(nodes[index].Kind, activeGraph.Graph) != GraphNodeKind.GraphGroup) throw new McpException($"'{nodes[index].Key}' has code, so its kind has to be GraphGroup.");
                codes[nodes[index].Key] = RequireCode(code, ids[index], null, activeGraph.Graph.CurrentPlace, $"'{nodes[index].Key}': ").Graph;
            }
            var plan = new LiberaGraphEditPlan(
                nodes.Select((node, index) =>
                {
                    var kind = ParseKind(node.Kind, activeGraph.Graph);
                    if (node.X.HasValue != node.Y.HasValue ||
                        !divided && mode == GraphLayoutMode.Manual && node.X is null)
                        throw new McpException("Provide both x/y, or omit both with layout='flow' or 'compact'.");
                    return new LiberaGraphNodeSpec(node.Key, kind, node.Name, node.X ?? 0, node.Y ?? 0,
                        IsPolymorphic: node.IsPolymorphic ?? GraphPolymorphism.TryFamily(kind, out _),
                        IsPositionFixed: node.X is not null, Block: node.Block, Id: ids[index], ChildGraph: codes.GetValueOrDefault(node.Key)) { Values = node.Parameters };
                }).ToArray(),
                connections.Select(connection => new LiberaGraphConnectionSpec(
                    connection.SourceKey, connection.TargetKey, CodePort(codes.GetValueOrDefault(connection.TargetKey ?? ""), connection.TargetPortId, true),
                    CodePort(codes.GetValueOrDefault(connection.SourceKey ?? ""), connection.SourcePortId, false))).ToArray(), divided ? GraphLayoutMode.Manual : mode,
                blocks?.Select(block => block is null ? throw new McpException("Plan arrays must not contain null entries.")
                    : new LiberaGraphBlockSpec(block.Key, block.Title, block.Text)).ToArray(),
                changes?.Select(change => new LiberaGraphNodeValues(FindNode(activeGraph.Graph, change.NodeId).Id,
                    change.Parameters ?? throw new McpException("Each change needs parameters."))).ToArray());
            try
            {
                var graph = activeGraph.Graph;
                var before = graph.Nodes.Select(node => node.Id).ToHashSet();
                return EncodePlan(graph.ApplyPlan(plan), before, nodes.Select((node, index) => (ids[index], node.Key)).ToDictionary(item => item.Item1, item => item.Key),
                    plan.Changes?.Select(change => change.NodeId).ToHashSet() ?? []);
            }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            {
                throw new McpException(ex.Message);
            }
        });

    [McpServerTool(Name = "libera_graph_divide", Destructive = false, OpenWorld = false)]
    [Description("Divide the open graph into named parts, for a graph that has grown large: each block becomes a comment frame around its cards, a value that another frame uses goes there by name (a Named Reroute) and not by a wire, and all cards are placed anew. One undoable edit; what the graph calculates stays the same. Without blocks the frames that the graph has already are the parts.")]
    public static async Task<string> DivideGraph(
        ActiveGraphProvider activeGraph,
        [Description("The parts, in the order in which the effect shows them: title, a text of one or two lines that says what the part does, and the IDs of its cards. A card that is in no block stays in the frame it is in; without one it keeps its wires.")] IReadOnlyList<LiberaFxMcpGraphBlock>? blocks = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            if (blocks?.Any(block => block?.NodeIds is null) == true) throw new McpException("Every block needs nodeIds.");
            var graph = activeGraph.Graph;
            try
            {
                var made = graph.DivideIntoBlocks(blocks?.Select(block => new GraphWorkspaceViewModel.GraphBlock(block.Title, block.Text ?? "",
                    block.NodeIds.Select(id => FindNode(graph, id).Id).ToArray())).ToArray());
                return JsonSerializer.Serialize(new { frames = made.Frames.Select(id => new { id, title = graph.GetNode(id).Name }), values = made.Names, outside = made.Outside }, JsonOptions);
            }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException) { throw new McpException(ex.Message); }
        });

    // #358: a graph that grows card by card is never refused, so it is told. Once at 15 cards, then every 10.
    private static string WithDivideHint(GraphWorkspaceViewModel graph, string answer)
    {
        var cards = graph.Nodes.Count(node => !node.IsComment && !node.IsExpressionNode);
        if (cards < 15 || cards % 10 != 5 || graph.Nodes.Any(node => node.IsComment) || !graph.CanCreateNode(new("NamedRerouteUsage"), out _)) return answer;
        var node = System.Text.Json.Nodes.JsonNode.Parse(answer)!.AsObject();
        node["hint"] = $"The graph has {cards} cards in one piece. libera_graph_divide puts them into named blocks, one task each, so that a person can read it.";
        return node.ToJsonString(JsonOptions);
    }

    private static GraphNodeKind ParseKind(string kind, GraphWorkspaceViewModel graph)
    {
        return GraphNodeDefinition.TryFind(kind, out var definition, graph.AvailableNodeDefinitions)
            ? definition!.Kind != GpuParticleEditorService.Kind ? definition.Kind
                : throw new McpException("GPU particles are a CpuParticle node whose parameter runsOn is 1 (GPU).")
            : throw new McpException($"Unknown node kind '{kind}'. Use libera_graph_list_node_types for available kinds.");
    }

    private static GraphNodeViewModel FindNode(GraphWorkspaceViewModel graph, string id)
    {
        if (!Guid.TryParse(id, out var parsed))
            throw new McpException($"Invalid node ID '{id}'; expected a GUID.");
        try
        {
            return graph.GetNode(parsed);
        }
        catch (KeyNotFoundException)
        {
            throw new McpException($"Graph node '{id}' was not found in the open graph; libera_graph_status names the graph that is open.");
        }
    }

    private static void ValidatePosition(double? x, double? y)
    {
        if ((x.HasValue && !double.IsFinite(x.Value)) || (y.HasValue && !double.IsFinite(y.Value)))
            throw new McpException("Node coordinates must be finite numbers.");
    }

    private static string SerializeNode(GraphWorkspaceViewModel graph, Guid id)
    {
        var snapshot = graph.CreateCurrentSnapshot();
        var specification = snapshot.Nodes.Single(node => node.Id == id);
        var node = EncodeNode(specification);
        if (specification.Kind.Value == "Reroute")
        {
            AddRerouteType(specification, node, GraphPolymorphism.Resolve(snapshot, graph.CurrentOuterNames()));
        }
        return node.ToJsonString(JsonOptions);
    }
}
