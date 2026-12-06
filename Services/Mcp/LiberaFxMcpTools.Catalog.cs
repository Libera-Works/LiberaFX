using System.ComponentModel;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

public sealed partial class LiberaFxMcpTools
{
    [McpServerTool(Name = "libera_graph_particle_capabilities", ReadOnly = true, OpenWorld = false)]
    [Description("Report particle authoring capabilities shared by CPU and GPU. False means no supported editor, compilation, or playback path; it does not describe experimental runtime prototypes.")]
    public static string ParticleCapabilities() =>
        JsonSerializer.Serialize(new
        {
            trailChain = ParticleAuthoringCapabilities.TrailChain,
            experimentalCpuSpriteAlpha = new
            {
                verified = false, normalExport = false, engine = "Unreal only",
                configure = "libera_graph_set_cpu_sprite_topology", inspect = "libera_graph_get_cpu_sprite_topology",
                export = "libera_graph_export_cpu_sprite_topology",
                limitations = "One root CPU system and one Sprite Draw; no warmup, GPU, nested systems or stage I/O. CPU events and GPU rendering are not atomic; material opacity is not guaranteed."
            },
            experimentalCpuSharedRibbonSprite = new
            {
                experimental = true, available = CpuParticleSchema.SharedRendererRolesAvailable,
                verified = false, normalExport = false, engine = "Unreal only",
                roleNode = CpuParticleSchema.SharedRendererRolesKind,
                roleInputs = new[] { "ribbon", "sprite" },
                rendererOutput = "cpu-renderer:{Sprite Draw GUID}; use libera_graph_describe_node_ports on the CPU Particle",
                add = "libera_graph_add_shared_cpu_ribbon", remove = "libera_graph_remove_shared_cpu_ribbon",
                export = "libera_graph_export_cpu_ribbon_sprite",
                limitations = "One CPU system, two distinct Sprite Draws, Chain or Trail, Single or Cross, optional width profile and wave, capacity 1–256 and builtin:white Sprite texture. Spawnable Max Active Per Template is 1–32; Unreal checks its preallocated stream against a 32 MiB budget and stops both renderers if the frame exceeds capacity. Unreal explicit PIE authored-material preview or separately approved cooked Game only. No Unity/Godot, visual atomicity or verified rendering."
            },
            experimentalSpawnableCpuRibbon = new
            {
                experimental = true, verified = false, normalExport = false, engine = "Unreal only",
                export = "libera_graph_export_spawnable_cpu_ribbon",
                limitations = "One CPU Chain or Trail, Single/Cross, in a Spawnable-only hierarchy, optionally with a width profile and wave, including shared Sprite. Shared Sprite stream capacity is preallocated and budget-checked at play. Capture/Live stage values support Float, Bool, Vector3 and Vector4. Other particle systems, Graph Groups and Game I/O are rejected. PIE and cooked playback require separate authority."
            },
            experimentalSpawnableGpuRibbon = new
            {
                experimental = true, verified = false, normalExport = false, engine = "Unreal 5.8 DX12 cooked Game only",
                export = "libera_graph_export_spawnable_gpu_ribbon",
                limitations = "World/native axes, finite transforms and static emission. Unconnected Emitter Position defaults to Actor world translation; connected position is absolute. Rotation and scale are not automatically applied. World Origin changes fail closed; GPU float/LWC precision is not guaranteed. Local space and PIE material unavailable. One prototype per authored system serves all spawned instances; each has separate runtime ownership and resource budgets.",
                topology = "Experimental shared GPU topology supports one Ribbon and builtin-white Sprite consumer; reusable topology across systems is not supported. Shared Chain/Trail cooked output is unverified."
            },
            experimentalDraft = new
            {
                editable = true, parameter = ParticleTopology.ParameterId, version = ParticleTopology.CurrentVersion,
                create = "libera_graph_create_topology", rename = "libera_graph_rename_topology_draft",
                remove = "libera_graph_delete_topology_draft",
                attach = new[] { "libera_graph_add_shared_cpu_ribbon", "gpu_add_shared_ribbon_sprite" },
                retainedCpuSettings = "A removed shared CPU Ribbon retains its profile, wave and Trail in suspendedRibbon. Re-adding restores them; generic edits cannot discard them except by explicitly deleting the draft.",
                topology = new[] { "Trail", "Chain" }, ribbon = new[] { "Single", "Cross" },
                width = "finite particle-size width multiplier in [0, 10000]; null removes the draft",
                warning = ParticleTopology.UnsupportedMessage
            },
            cpuSequentialDiagnostic = new
            {
                experimental = true, verified = false, editor = "Unreal PIE only",
                topology = "SequentialDiagnostic", version = ParticleTopology.DiagnosticVersion,
                ribbon = new[] { "Single", "Cross" }, widthScale = "0..10000",
                distanceCurve = "1..32 keys; normalized path distance 0..1; Constant, Linear or Cubic; private CPU diagnostics only",
                widthWave = "optional amplitude/distanceCycles/cyclesPerSecond/phaseCycles; Spawnable waves use per-instance age; seek unsupported",
                materialDisplayed = false,
                trail = "optional CPU per-particle actual capture history; Spawnable history is per instance; maxParticles 1..64, maxPoints 2..8, minDistance 0.0001..10000; UE fixed budget may reject; death clears; reverse seek unsupported",
                warning = "Unverified Unreal PIE and separate Unity/Godot manual offscreen CPU diagnostics; cooked material remains Unreal-only. Ordinary export unsupported."
            },
            privateCpuOffscreenColorTest = new
            {
                verified = false, engine = new[] { "Unity", "Godot" },
                output = "Engine-owned vertex color only, manual offscreen pixels; no authored material, normal Scene or GPU playback.",
                unity = "Standalone with experimental native and managed options; manual advance and pixel copy, bounded fence retirement.",
                godot = "Test hooks, isolated mode and Godot 4.7.0 stable only; manual advance and per-frame blocking readback.",
                export = "Use libera_graph_export_cpu_ribbon_diagnostic with the exact engine and a matching connected project and material provenance mapping. Companion is not consumed by these entries or an approval."
            },
            unrealColorTest = new
            {
                verified = false, output = "PIE vertex color only; no material, texture or shipping playback",
                topology = new[] { "Chain: living particles in birth order", "Trail: actual per-particle position history" },
                ribbon = new[] { "Single", "Cross" },
                cpu = "Enable CPU Ribbon, then use CPU mode, Trail, width profile and wave tools as needed. One root CPU system, one Sprite renderer and one connected Engine Material with a real Unreal binding.",
                gpu = "Set explicit spawn rate and capacity, enable GPU Ribbon, then use GPU mode, Trail and width tools as needed. Diagnostic root contains one GPU particle alone. Trail capacity equals maxParticles and is at most 64.",
                next = "Export the matching CPU or GPU diagnostic as .lfxp and keep its same-stem .lfxribbon.json beside it. In Unreal select the .lfxp only using the matching CPU or GPU diagnostic import.",
                restrictions = "Unreal only; GPU requires UE 5.8 DX12 single GPU and identity placement. No normal export, Unity, Godot or seeking; actual playback and performance unverified."
            }
        }, JsonOptions);

    [McpServerTool(Name = "libera_graph_create_topology", Destructive = false, OpenWorld = false)]
    [Description("Create one undoable, system-scoped CPU or GPU topology draft. Attach the missing Ribbon or Sprite before export; topologies cannot be shared across systems.")]
    public static Task<string> CreateTopology(ActiveGraphProvider activeGraph,
        [Description("Particle system GUID in the current root or Spawnable-only graph, or its CPU Flow.")] string nodeId) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            if (!Guid.TryParse(nodeId, out var id) || id == Guid.Empty) throw new McpException("Supply the particle system GUID.");
            try
            {
                var graph = SharedCpuRibbonGraph(activeGraph.Graph, id);
                var node = graph.GetNode(id);
                graph.CreateParticleTopologyDraft(node);
                return JsonSerializer.Serialize(new { nodeId, topology = ParticleTopology.Read(node.Parameters), exportable = false }, JsonOptions);
            }
            catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException or KeyNotFoundException)
            { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_rename_topology_draft", Destructive = false, OpenWorld = false)]
    [Description("Rename or clear a system-scoped topology draft without changing its UUID.")]
    public static Task<string> RenameTopologyDraft(ActiveGraphProvider activeGraph,
        [Description("Particle system GUID in the current scope or its CPU Flow.")] string nodeId,
        [Description("Display name, 1..128 non-control characters; null resets the default.")] string? name) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            if (!Guid.TryParse(nodeId, out var id) || id == Guid.Empty) throw new McpException("Supply the particle system GUID.");
            try
            {
                var graph = SharedCpuRibbonGraph(activeGraph.Graph, id);
                var node = graph.GetNode(id);
                graph.SetParticleTopologyDraftName(node, name);
                return JsonSerializer.Serialize(new { nodeId, topology = ParticleTopology.Read(node.Parameters) }, JsonOptions);
            }
            catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException or KeyNotFoundException)
            { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_delete_topology_draft", Destructive = true, OpenWorld = false)]
    [Description("Delete only a topology draft in the selected system; attached renderers and topologies are not deleted.")]
    public static Task<string> DeleteTopologyDraft(ActiveGraphProvider activeGraph,
        [Description("Particle system GUID in the current scope or its CPU Flow.")] string nodeId) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            if (!Guid.TryParse(nodeId, out var id) || id == Guid.Empty) throw new McpException("Supply the particle system GUID.");
            try
            {
                var graph = SharedCpuRibbonGraph(activeGraph.Graph, id);
                var node = graph.GetNode(id);
                if (!graph.IsRibbonAuthoringScope || ParticleTopology.Read(node.Parameters)?.Version != ParticleTopology.CurrentVersion)
                    throw new InvalidOperationException("The selected system has no topology draft.");
                graph.SetParticleTopology(node, ParticleTopology.Encode(null));
                return JsonSerializer.Serialize(new { nodeId, deleted = true }, JsonOptions);
            }
            catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException or KeyNotFoundException)
            { throw new McpException(ex.Message); }
        });

    private static GraphWorkspaceViewModel SharedCpuRibbonGraph(GraphWorkspaceViewModel graph, Guid id)
    {
        var path = graph.CurrentGraphPath;
        return graph.IsCpuParticleOverview && path.Count > 0 && path[^1] == id
            ? graph.WorkspaceAtPath(path.Take(path.Count - 1).ToArray()) : graph;
    }

    [McpServerTool(Name = "libera_graph_inspect_particle_topology", ReadOnly = true, OpenWorld = false)]
    [Description("Inspect unsupported topology drafts in the current graph and descendant graphs. Container paths are relative to the current graph. This is diagnostic only; it does not produce a runtime payload.")]
    public static Task<string> InspectParticleTopology(ActiveGraphProvider activeGraph) =>
        ChatMcpExecution.InvokeAsync(() => JsonSerializer.Serialize(new
        {
            schemaVersion = 1,
            runtimePayloadProduced = false,
            warning = ParticleTopology.UnsupportedMessage,
            drafts = ParticleTopology.DescribeDrafts(activeGraph.Graph.CreateCurrentSnapshot())
        }, JsonOptions));

    [McpServerTool(Name = "libera_graph_read_particle_topology", ReadOnly = true, OpenWorld = false)]
    [Description("Read particle topology metadata in the current graph. No draft supports normal compilation or playback; the distinct root CPU source has unverified UE PIE and Unity/Godot manual offscreen diagnostic exports.")]
    public static Task<string> ReadParticleTopology(ActiveGraphProvider activeGraph,
        [Description("Particle container GUID in the current graph.")] string nodeId) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            var node = FindNode(activeGraph.Graph, nodeId);
            if (!ParticleTopology.IsContainer(node.Definition.Kind))
                throw new McpException("Select a CPU or GPU Particle container.");
            return JsonSerializer.Serialize(new { nodeId, draft = ParticleTopology.Read(node.Parameters) }, JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_set_particle_topology", Destructive = false, OpenWorld = false)]
    [Description("Set or remove an experimental Trail/Chain Ribbon draft as one undoable edit. This does not enable compilation or playback. Inspect libera_graph_particle_capabilities for the exact schema.")]
    public static Task<string> SetParticleTopology(ActiveGraphProvider activeGraph,
        [Description("Particle container GUID in the current graph.")] string nodeId,
        [Description("null, or {version:1,topology:'Trail'|'Chain',ribbon:'Single'|'Cross',width:number}.")] JsonElement draft) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            try { graph.SetParticleTopology(node, draft); }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { throw new McpException(ex.Message); }
            return JsonSerializer.Serialize(new { nodeId, draft = ParticleTopology.Read(node.Parameters), warning = ParticleTopology.UnsupportedMessage }, JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_get_topology_dag", Destructive = false, OpenWorld = false)]
    [Description("Read the multi-topology DAG (nodes, parent links, topological schedule) for a CPU or GPU Particle system.")]
    public static Task<string> GetTopologyDag(ActiveGraphProvider activeGraph,
        [Description("Particle system GUID in the current scope or its Flow.")] string nodeId) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            if (!Guid.TryParse(nodeId, out var id) || id == Guid.Empty) throw new McpException("Supply the particle system GUID.");
            try
            {
                var graph = SharedCpuRibbonGraph(activeGraph.Graph, id);
                var node = graph.GetNode(id);
                var dag = ParticleTopologyGraph.ReadEffective(node.Parameters);
                var schedule = dag is null ? [] : ParticleTopologyGraph.Schedule(dag).Select(n => n.TopologyId).ToArray();
                return JsonSerializer.Serialize(new { nodeId, dag, schedule }, JsonOptions);
            }
            catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException or KeyNotFoundException)
            { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_add_topology_node", Destructive = false, OpenWorld = false)]
    [Description("Add a topology node (Chain, Trail, Spatial, ShortestPath, NeighborPropagation, Merge, Filter) to a particle system's DAG.")]
    public static Task<string> AddTopologyNode(ActiveGraphProvider activeGraph,
        [Description("Particle system GUID in the current scope or its Flow.")] string nodeId,
        [Description("Node kind: Chain, Trail, Spatial, ShortestPath, NeighborPropagation, Merge, or Filter.")] string kind,
        [Description("Optional display name.")] string? name = null,
        [Description("Optional parent topology GUIDs.")] string[]? parentTopologyIds = null) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            if (!Guid.TryParse(nodeId, out var id) || id == Guid.Empty) throw new McpException("Supply the particle system GUID.");
            if (!Enum.TryParse<ParticleTopologyGraphNodeKind>(kind, ignoreCase: true, out var parsedKind))
                throw new McpException($"Unsupported topology node kind '{kind}'.");
            try
            {
                var parents = (parentTopologyIds ?? []).Select(s => Guid.TryParse(s, out var g) && g != Guid.Empty
                    ? g : throw new McpException($"Invalid parent topology GUID '{s}'.")).ToArray();
                var graph = SharedCpuRibbonGraph(activeGraph.Graph, id);
                var node = graph.GetNode(id);
                var created = graph.AddTopologyGraphNode(node, parsedKind, name, parents);
                return JsonSerializer.Serialize(new { nodeId, created, dag = ParticleTopologyGraph.ReadEffective(node.Parameters) }, JsonOptions);
            }
            catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException or KeyNotFoundException)
            { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_connect_topology_nodes", Destructive = false, OpenWorld = false)]
    [Description("Connect a parent topology node to a child topology node in a particle system's DAG.")]
    public static Task<string> ConnectTopologyNodes(ActiveGraphProvider activeGraph,
        [Description("Particle system GUID.")] string nodeId,
        [Description("Parent topology GUID.")] string parentTopologyId,
        [Description("Child topology GUID.")] string childTopologyId) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            if (!Guid.TryParse(nodeId, out var id) || !Guid.TryParse(parentTopologyId, out var pId) || !Guid.TryParse(childTopologyId, out var cId))
                throw new McpException("Supply valid system, parent, and child GUIDs.");
            try
            {
                var graph = SharedCpuRibbonGraph(activeGraph.Graph, id);
                var node = graph.GetNode(id);
                graph.ConnectTopologyGraphNodes(node, pId, cId);
                return JsonSerializer.Serialize(new { nodeId, dag = ParticleTopologyGraph.ReadEffective(node.Parameters) }, JsonOptions);
            }
            catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException or KeyNotFoundException)
            { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_disconnect_topology_nodes", Destructive = false, OpenWorld = false)]
    [Description("Disconnect a parent topology node from a child topology node in a particle system's DAG.")]
    public static Task<string> DisconnectTopologyNodes(ActiveGraphProvider activeGraph,
        [Description("Particle system GUID.")] string nodeId,
        [Description("Parent topology GUID.")] string parentTopologyId,
        [Description("Child topology GUID.")] string childTopologyId) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            if (!Guid.TryParse(nodeId, out var id) || !Guid.TryParse(parentTopologyId, out var pId) || !Guid.TryParse(childTopologyId, out var cId))
                throw new McpException("Supply valid system, parent, and child GUIDs.");
            try
            {
                var graph = SharedCpuRibbonGraph(activeGraph.Graph, id);
                var node = graph.GetNode(id);
                graph.DisconnectTopologyGraphNodes(node, pId, cId);
                return JsonSerializer.Serialize(new { nodeId, dag = ParticleTopologyGraph.ReadEffective(node.Parameters) }, JsonOptions);
            }
            catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException or KeyNotFoundException)
            { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_remove_topology_node", Destructive = true, OpenWorld = false)]
    [Description("Remove a topology node from a particle system's DAG.")]
    public static Task<string> RemoveTopologyNode(ActiveGraphProvider activeGraph,
        [Description("Particle system GUID.")] string nodeId,
        [Description("Topology node GUID to remove.")] string topologyId) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            if (!Guid.TryParse(nodeId, out var id) || !Guid.TryParse(topologyId, out var tId))
                throw new McpException("Supply valid system and topology GUIDs.");
            try
            {
                var graph = SharedCpuRibbonGraph(activeGraph.Graph, id);
                var node = graph.GetNode(id);
                graph.RemoveTopologyGraphNode(node, tId);
                return JsonSerializer.Serialize(new { nodeId, dag = ParticleTopologyGraph.ReadEffective(node.Parameters) }, JsonOptions);
            }
            catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException or KeyNotFoundException)
            { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_bind_renderer_topology", Destructive = false, OpenWorld = false)]
    [Description("Bind a CPU Particle Sprite Draw renderer to a Topology GUID, or null to unbind to ordinary Sprite. Works from either inside the CPU Particle scope or its parent scope.")]
    public static Task<string> BindRendererTopology(ActiveGraphProvider activeGraph,
        [Description("CpuParticleSpriteDraw renderer GUID.")] string rendererId,
        [Description("Topology GUID to bind, or null to unbind.")] string? topologyId = null,
        [Description("Optional CPU Particle system GUID when calling from the parent scope.")] string? systemId = null) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            if (!Guid.TryParse(rendererId, out var rId) || rId == Guid.Empty)
                throw new McpException("Supply the renderer GUID.");
            Guid? tId = null;
            if (!string.IsNullOrWhiteSpace(topologyId))
            {
                if (!Guid.TryParse(topologyId, out var parsed) || parsed == Guid.Empty)
                    throw new McpException("Invalid topology GUID.");
                tId = parsed;
            }
            try
            {
                var targetGraph = activeGraph.Graph;
                var renderer = targetGraph.Nodes.FirstOrDefault(n => n.Id == rId);
                if (renderer is null)
                {
                    if (Guid.TryParse(systemId, out var sId) && sId != Guid.Empty)
                    {
                        var ownerGraph = SharedCpuRibbonGraph(targetGraph, sId);
                        var path = ownerGraph.CurrentGraphPath.Append(sId).ToArray();
                        targetGraph = ownerGraph.WorkspaceAtPath(path);
                        renderer = targetGraph.GetNode(rId);
                    }
                    else
                    {
                        var cpuOwner = targetGraph.Nodes.FirstOrDefault(n =>
                            CpuParticleSchema.IsContainer(n.Definition.Kind) &&
                            n.ChildGraph?.Nodes.Any(c => c.Id == rId) == true);
                        if (cpuOwner is null)
                            throw new KeyNotFoundException($"Renderer '{rendererId}' was not found in the active scope.");
                        targetGraph = targetGraph.WorkspaceAtPath(targetGraph.CurrentGraphPath.Append(cpuOwner.Id).ToArray());
                        renderer = targetGraph.GetNode(rId);
                    }
                }
                targetGraph.SetRendererTopologyId(renderer, tId);
                return JsonSerializer.Serialize(new { rendererId, topologyId = ParticleTopology.ReadRendererTopologyId(renderer.Parameters) }, JsonOptions);
            }
            catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or InvalidDataException or KeyNotFoundException)
            { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_list_node_types", ReadOnly = true, OpenWorld = false)]
    [Description("Browse the active project's authoring types. Returns a sorted summary page by default. Set summaryOnly=false for descriptions, ports, parameters and explicit conversions. Port arrays are empty when there are no pins; a pin with id=null is the default pin. Use libera_graph_describe_node_ports for effective instance pins. Sequence outputs then_0, then_1, etc. execute in order. Use the returned kind or qualifiedName to create nodes.")]
    public static Task<string> ListNodeTypes(ActiveGraphProvider activeGraph,
        [Description("Optional substring of kind, type name, display name, qualified name, group or enum name.")] string? query = null,
        [Description("Optional exact catalog group (original or localized name).")] string? group = null,
        [Description("Return brief entries only (default). Set false for full details.")] bool summaryOnly = true,
        [Description("Optional exact list of kind IDs returned by this tool.")] string[]? kinds = null,
        [Description("Number of matching rows to skip, starting at zero.")] int offset = 0,
        [Description("Maximum rows per page, 1–100. A shorter page means there are no more matches.")] int limit = 50) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            if (offset < 0 || limit is < 1 or > 100)
            {
                throw new McpException("offset must be nonnegative and limit must be between 1 and 100.");
            }

            var requested = kinds?.ToHashSet(StringComparer.OrdinalIgnoreCase);
            var rows = activeGraph.Graph.AvailableNodeDefinitions
                .Where(definition => requested is null || requested.Contains(definition.Kind.Value))
                .Select(definition => (Definition: definition, Entry: new NodeCatalogEntryViewModel(definition)))
                .Where(row => MatchesGroup(row.Definition, group) &&
                    (string.IsNullOrWhiteSpace(query) || new[] { row.Definition.Kind.Value, row.Definition.TypeName,
                        row.Definition.Name, row.Entry.Name, row.Definition.QualifiedName, row.Entry.SearchTerms,
                        row.Entry.Group }.Any(text => text.Contains(query, StringComparison.OrdinalIgnoreCase))))
                .OrderBy(row => row.Definition.QualifiedName, StringComparer.OrdinalIgnoreCase)
                .Skip(offset).Take(limit)
                .Select(row => EncodeDefinition(row.Definition, row.Entry.Name, summaryOnly));
            return JsonSerializer.Serialize(rows, JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_describe_node_ports", ReadOnly = true, OpenWorld = false)]
    [Description("Read all effective input/output pins and non-hidden parameter definitions, including advanced items, regardless of UI expansion. Connect using port IDs, not display names; labels can differ from the editor language. An empty array means no pins; a null id denotes the default pin.")]
    public static Task<string> DescribeNodePorts(ActiveGraphProvider activeGraph,
        [Description("GUID of the node in the current graph.")] string nodeId) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            var node = FindNode(activeGraph.Graph, nodeId);
            var result = new JsonObject();
            var definition = node.Definition;
            if (!CpuParticleSchema.SharedRendererRolesAvailable && CpuParticleSchema.IsContainer(definition.Kind))
            {
                var visible = node.OutputPorts.Select(port => port.Id).ToHashSet(StringComparer.Ordinal);
                definition = definition with
                {
                    OutputPorts = definition.OutputPorts?.Where(port =>
                        !port.Id.StartsWith(CpuParticleSchema.RendererReferencePrefix, StringComparison.Ordinal) ||
                        visible.Contains(port.Id)).ToArray()
                };
            }
            AddPorts(result, definition, node.HasPorts);
            result["parameters"] = JsonSerializer.SerializeToNode(node.Definition.Parameters.Where(parameter => !parameter.Hidden), JsonOptions);
            return result.ToJsonString(JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_list_enums", ReadOnly = true, OpenWorld = false)]
    [Description("List enum names, stable enum:<GUID> port/parameter types, and integer values. Use the numeric value when editing an enum parameter.")]
    public static Task<string> ListEnums(
        [Description("Optional enum:<GUID>, GUID, enum name or qualified enum name.")] string? query = null) =>
        ChatMcpExecution.InvokeAsync(() => JsonSerializer.Serialize(GraphEnumDefinition.All.Values
            .Where(item => string.IsNullOrWhiteSpace(query) ||
                string.Equals(query, item.Name, StringComparison.OrdinalIgnoreCase) ||
                string.Equals(query, item.QualifiedName, StringComparison.OrdinalIgnoreCase) ||
                (Guid.TryParse(query, out var guid) || GraphEnumDefinition.TryGetTypeId(query, out guid)) && guid == item.TypeId)
            .OrderBy(item => item.QualifiedName, StringComparer.OrdinalIgnoreCase)
            .Select(item => new
            {
                item.TypeId, item.Name, item.QualifiedName, type = $"enum:{item.TypeId:D}",
                options = item.Values.Select(option => new
                {
                    option.Value, option.Name,
                    displayName = LocalizationService.Shared.GetOrDefault(option.DisplayNameKey, option.Name)
                })
            }), JsonOptions));

    private static bool MatchesGroup(GraphNodeDefinition definition, string? group) =>
        string.IsNullOrWhiteSpace(group) || string.Equals(definition.Group, group, StringComparison.OrdinalIgnoreCase) ||
        string.Equals(LocalizationService.Shared.GetOrDefault(definition.GroupNameKey, definition.Group), group,
            StringComparison.OrdinalIgnoreCase);

    private static JsonObject EncodeDefinition(GraphNodeDefinition definition, string displayName, bool summaryOnly)
    {
        var result = summaryOnly
            ? JsonSerializer.SerializeToNode(new
            {
                definition.Kind, definition.TypeId, definition.TypeName, definition.QualifiedName,
                definition.Group, definition.PortType, definition.KindDomain
            }, JsonOptions)!.AsObject()
            : JsonSerializer.SerializeToNode(definition, JsonOptions)!.AsObject();
        result["name"] = displayName;
        if (GraphEnumBranchSchema.TryGetEnumDefinition(definition.Kind, out var enumeration))
        {
            result["enumType"] = $"enum:{enumeration.TypeId:D}";
            result["enumName"] = enumeration.QualifiedName;
        }

        if (summaryOnly)
        {
            return result;
        }

        result["description"] = LocalizationService.Shared.GetOrDefault(definition.DescriptionKey, "");
        foreach (var (parameter, index) in definition.Parameters.Select((parameter, index) => (parameter, index)))
        {
            if (EnumName(parameter.Type) is { } enumName)
            {
                result["parameters"]![index]!["enumName"] = enumName;
            }
        }

        var ports = GraphNodeViewModel.EffectiveDefinition(definition, null, null);
        var hasPorts = definition.Kind != GraphNodeKind.Comment && definition.Kind != GraphNodeKind.GraphGroup;
        var family = GraphPolymorphism.TryFamily(definition.Kind, out var polymorphic) ? polymorphic : null;
        if (family is not null)
        {
            result["polymorphism"] = JsonSerializer.SerializeToNode(new
            {
                types = family.Variants.Keys.Order(StringComparer.Ordinal),
                domainInputIds = family.DomainInputs.Order(StringComparer.Ordinal),
                scalarBroadcastInputIds = family.BroadcastInputs.Order(StringComparer.Ordinal),
                family.FallbackType
            }, JsonOptions);
        }

        AddPorts(result, ports, hasPorts);
        return result;
    }

    private static void AddPorts(JsonObject result, GraphNodeDefinition definition, bool hasPorts)
    {
        result["inputPorts"] = EncodePorts(hasPorts, definition.InputPorts?.Select(port =>
                (port.Id, port.Name, port.DefaultValue, definition.IsAdvancedInput(port.Id))),
            definition.GetInputPortType, definition.GetInputPortCategory, definition.IsAdvancedInput(null));
        result["outputPorts"] = EncodePorts(hasPorts, definition.OutputPorts?.Select(port =>
                (port.Id, port.Name, (JsonElement?)null, definition.IsAdvancedOutput(port.Id))),
            definition.GetOutputPortType, definition.GetOutputPortCategory, false);
    }

    private static JsonNode? EncodePorts(bool hasPorts, IEnumerable<(string Id, string Name, JsonElement? DefaultValue, bool Advanced)>? namedPorts,
        Func<string?, string?> getType, Func<string?, GraphPortCategory> getCategory, bool defaultAdvanced)
    {
        IEnumerable<(string? Id, string Name, JsonElement? DefaultValue, bool Advanced)> ports = !hasPorts ? [] :
            namedPorts is null ? [(null, "Default", null, defaultAdvanced)] :
            namedPorts.Select(port => ((string?)port.Id, port.Name, port.DefaultValue, port.Advanced));
        return JsonSerializer.SerializeToNode(ports.Select(port =>
        {
            var type = getType(port.Id);
            return new
            {
                port.Id, port.Name, port.DefaultValue, port.Advanced, portType = type, category = getCategory(port.Id),
                enumName = EnumName(type)
            };
        }), JsonOptions);
    }

    private static string? EnumName(string? type) =>
        type is not null && GraphEnumDefinition.TryGetTypeId(type, out var enumId)
            ? GraphEnumDefinition.All.GetValueOrDefault(enumId)?.QualifiedName : null;

    private static JsonObject EncodeGraph(GraphSnapshot snapshot)
    {
        var graph = JsonSerializer.SerializeToNode(snapshot, JsonOptions)!.AsObject();
        AddTypes(snapshot, graph["nodes"]!.AsArray());
        return graph;
    }

    private static JsonObject EncodeNode(GraphNodeSnapshot snapshot)
    {
        var node = JsonSerializer.SerializeToNode(snapshot, JsonOptions)!.AsObject();
        AddType(snapshot, node);
        return node;
    }

    private static void AddTypes(GraphSnapshot graph, JsonArray nodes)
    {
        var resolved = GraphPolymorphism.Resolve(graph);
        for (var index = 0; index < graph.Nodes.Count; index++)
        {
            var snapshot = graph.Nodes[index];
            var node = nodes[index]!.AsObject();
            AddType(snapshot, node);
            AddRerouteType(snapshot, node, resolved);
        }
    }

    private static void AddRerouteType(GraphNodeSnapshot snapshot, JsonObject node,
        IReadOnlyDictionary<Guid, GraphNodeDefinition> resolved)
    {
        if (snapshot.Kind.Value != "Reroute")
        {
            return;
        }
        var definition = resolved[snapshot.Id];
        node["effectivePortType"] = definition.PortType;
        node["effectivePortCategory"] = definition.PortCategory.ToString();
    }

    private static void AddType(GraphNodeSnapshot snapshot, JsonObject node)
    {
        node["typeName"] = GraphNodeDefinition.TryFind(snapshot.Kind.Value, out var definition)
            ? definition!.TypeName : snapshot.Kind.Value;
        if (snapshot.ChildGraph is { } child)
        {
            AddTypes(child, node["childGraph"]!["nodes"]!.AsArray());
        }
    }
}
