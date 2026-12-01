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
            experimentalDraft = new
            {
                editable = true, parameter = ParticleTopology.ParameterId, version = ParticleTopology.CurrentVersion,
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
                widthWave = "optional root-only amplitude/distanceCycles/cyclesPerSecond/phaseCycles; seek unsupported",
                materialDisplayed = false,
                trail = "optional root CPU per-particle actual capture history; maxParticles 1..64, maxPoints 2..8, minDistance 0.0001..10000; UE fixed budget may reject; death clears; reverse seek unsupported",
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

    [McpServerTool(Name = "libera_graph_get_cpu_sprite_topology", ReadOnly = true, OpenWorld = false)]
    [Description("Read the explicitly authored private Unreal CPU Sprite alpha topology, or null when disabled. Not a general topology capability.")]
    public static Task<string> GetCpuSpriteTopology(ActiveGraphProvider activeGraph,
        [Description("CPU Particle GUID in the current graph.")] string nodeId) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            var node = FindNode(activeGraph.Graph, nodeId);
            if (!CpuParticleSchema.IsContainer(node.Definition.Kind)) throw new McpException("Select a CPU Particle.");
            return JsonSerializer.Serialize(new { nodeId, settings = CpuSpriteTopology.Read(node.Parameters), verified = false }, JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_set_cpu_sprite_topology", Destructive = false, OpenWorld = false)]
    [Description("Explicitly opt in to unverified private Unreal CPU Sprite topology in one undoable edit. All settings are required. No normal export, GPU, warmup or general topology support.")]
    public static Task<string> SetCpuSpriteTopology(ActiveGraphProvider activeGraph,
        [Description("Root CPU Particle GUID.")] string nodeId,
        [Description("The sole Sprite Draw GUID inside this system.")] string rendererId,
        [Description("Exact value: Outgoing, Incoming or Either.")] string direction,
        [Description("Exact value: Sum, Average, Minimum or Maximum.")] string aggregate,
        [Description("Exact value: Error, KeepInput or Zero.")] string empty,
        [Description("Explicitly include the current particle.")] bool includeSelf,
        [Description("Explicit work budget from 1 to 65792.")] ulong budget) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            if (!Guid.TryParseExact(rendererId, "D", out var renderer) || renderer == Guid.Empty)
                throw new McpException("Supply the Sprite Draw GUID.");
            var renderers = node.ChildGraph?.Nodes.Where(n => CpuParticleSchema.IsRenderer(n.Kind)).ToArray();
            if (renderers is not { Length: 1 } || renderers[0].Id != renderer ||
                CpuParticleSchema.Name(renderers[0].Kind) != "CpuParticleSpriteDraw")
                throw new McpException("The selected CPU system must contain that single Sprite Draw.");
            try { graph.SetCpuSpriteTopology(node, new(renderer, direction, aggregate, empty, includeSelf, budget)); }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { throw new McpException(ex.Message); }
            return JsonSerializer.Serialize(new { nodeId, rendererId, verified = false, normalExport = false }, JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_remove_cpu_sprite_topology", Destructive = false, OpenWorld = false)]
    [Description("Remove the experimental CPU Sprite topology as one undoable edit.")]
    public static Task<string> RemoveCpuSpriteTopology(ActiveGraphProvider activeGraph,
        [Description("CPU Particle GUID.")] string nodeId) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            try { graph.SetCpuSpriteTopology(node, null); }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { throw new McpException(ex.Message); }
            return JsonSerializer.Serialize(new { nodeId, enabled = false }, JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_inspect_unreal_color_test", ReadOnly = true, OpenWorld = false)]
    [Description("Inspect an enabled CPU or GPU Ribbon for an experimental Unreal PIE color test before choosing an output file. Checks graph structure only, not a live Unreal peer, material binding, runtime or pixels.")]
    public static Task<string> InspectUnrealColorTest(ActiveGraphProvider activeGraph,
        [Description("Root CPU or GPU Particle GUID.")] string nodeId) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            var snapshot = graph.CreateSnapshot();
            var issues = new List<string>();
            var gpu = GpuParticleEditorService.IsGpu(node.Definition.Kind);
            string topology = "Chain", mode = "Single";
            try
            {
                if (!graph.IsRootGraph) throw new InvalidOperationException("Navigate to the root graph.");
                if (gpu)
                {
                    var state = ExperimentalGpuRibbonDiagnostic.ValidateGraphProfile(snapshot, node.Id);
                    if (state.Program.Version != 2)
                        throw new InvalidOperationException("Enable the GPU Ribbon source first.");
                    topology = state.RibbonTrail is null ? "Chain" : "Trail";
                    mode = state.RibbonMode ?? "Single";
                }
                else
                {
                    if (!MainViewModel.TryGetCpuDiagnosticSelection(snapshot, node.Id, out var renderer, out _))
                        throw new InvalidOperationException("Select one root CPU Particle with one Sprite renderer and one Engine Material.");
                    _ = ExperimentalCpuRibbonPackage.ValidateDiagnosticGraph(snapshot, node.Id, renderer);
                    var settings = ParticleTopology.Read(node.Parameters)!;
                    topology = settings.Topology == ParticleTopologyMode.Trail ? "Trail" : "Chain";
                    mode = settings.Ribbon.ToString();
                }
            }
            catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or ArgumentException)
            { issues.Add(ex.Message); }
            return JsonSerializer.Serialize(new
            {
                nodeId, backend = gpu ? "GPU" : "CPU", topology, mode, graphStructureReady = issues.Count == 0,
                issues, peerAndBindingChecked = false, verified = false,
                next = gpu ? "Connect one Unreal peer, then use libera_graph_export_gpu_ribbon_diagnostic." :
                    "Connect one Unreal peer and map the Engine Material, then use libera_graph_export_cpu_ribbon_diagnostic.",
                output = "Select the .lfxp in the matching Unreal diagnostic import; keep its same-stem .lfxribbon.json beside it.",
                limitations = "Unreal PIE vertex color only, no material or texture; normal export and seek unsupported; playback unverified."
            }, JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_set_cpu_ribbon_diagnostic", Destructive = false, OpenWorld = false)]
    [Description("Enable or remove the root CPU Ribbon diagnostic as one undoable edit. Experimental and unverified; Unreal PIE or separate Unity/Godot manual offscreen vertex color, no material or texture, no normal export or general Trail/Chain support.")]
    public static Task<string> SetCpuRibbonDiagnostic(ActiveGraphProvider activeGraph,
        [Description("Root CPU Particle node GUID.")] string nodeId,
        [Description("True enables the fixed diagnostic; false removes it.")] bool enabled) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            try { graph.SetCpuRibbonDiagnostic(node, enabled); }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { throw new McpException(ex.Message); }
            return JsonSerializer.Serialize(new
            {
                nodeId, enabled, verified = false, purpose = "Unreal PIE or Unity/Godot manual offscreen vertex-color diagnostic",
                normalExport = false, materialDisplayed = false
            }, JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_set_cpu_ribbon_mode", Destructive = false, OpenWorld = false)]
    [Description("Set an enabled root CPU experimental Ribbon source to Single or Cross as one undoable edit. Unreal PIE and Unity/Godot manual offscreen diagnostics or separately approved UE cooked material; unverified; preserves Chain or Trail; no normal export.")]
    public static Task<string> SetCpuRibbonMode(ActiveGraphProvider activeGraph,
        [Description("Root CPU Particle node GUID.")] string nodeId,
        [Description("Exact mode: Single or Cross.")] string mode) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            var parsed = mode switch
            {
                "Single" => ParticleRibbonMode.Single,
                "Cross" => ParticleRibbonMode.Cross,
                _ => throw new McpException("Ribbon mode must be Single or Cross.")
            };
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            try { graph.SetCpuRibbonMode(node, parsed); }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { throw new McpException(ex.Message); }
            return JsonSerializer.Serialize(new { nodeId, mode, verified = false, normalExport = false }, JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_set_cpu_ribbon_trail", Destructive = false, OpenWorld = false)]
    [Description("Switch the root CPU diagnostic Ribbon between sequential Chain and per-particle captured Trail, or update Trail limits, as one undoable edit. Unity/Godot are manual offscreen only; reverse seek and normal export unsupported; rendering unverified.")]
    public static Task<string> SetCpuRibbonTrail(ActiveGraphProvider activeGraph,
        [Description("Enabled root CPU Particle node GUID.")] string nodeId,
        [Description("True enables or updates Trail; false selects sequential Chain.")] bool enabled,
        [Description("Maximum live particles, 1..64.")] int maxParticles = 32,
        [Description("Maximum points per particle, 2..8.")] int maxPoints = 8,
        [Description("Minimum movement in effect-local units, 0.0001..10000.")] double minDistance = 0.1) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            try
            {
                var graph = activeGraph.Graph;
                var node = FindNode(graph, nodeId);
                graph.SetCpuRibbonTrail(node, enabled ? new(maxParticles, maxPoints, minDistance) : null);
                return JsonSerializer.Serialize(new { nodeId, settings = ParticleTopology.Read(node.Parameters), verified = false, seekSupported = false }, JsonOptions);
            }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_set_cpu_ribbon_width_profile", Destructive = false, OpenWorld = false)]
    [Description("Set the private CPU Ribbon width scale and normalized per-path distance curve as one undoable edit, preserving an enabled wave. Pass null keys only for an explicit constant identity curve; empty or invalid curves are rejected. Unity/Godot diagnostics are manual offscreen only; GPU nodes and normal export are unsupported.")]
    public static Task<string> SetCpuRibbonWidthProfile(ActiveGraphProvider activeGraph,
        [Description("Enabled root CPU Particle node GUID.")] string nodeId,
        [Description("Finite particle width multiplier in [0,10000].")] double widthScale,
        [Description("Null for identity, or 1..32 ordered keys with distance, value, inSlope, outSlope, inWeight, outWeight, and interpolation (Constant, Linear or Cubic).")] JsonElement? keys = null) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            var graph = activeGraph.Graph;
            var node = FindNode(graph, nodeId);
            try
            {
                FCurveSnapshot? curve = null;
                if (keys.HasValue && keys.Value.ValueKind != JsonValueKind.Null)
                {
                    var input = keys.Value;
                    if (input.ValueKind != JsonValueKind.Array || input.GetArrayLength() is < 1 or > 32)
                        throw new InvalidDataException("Width curve requires 1..32 keys.");
                    var parsed = new List<FCurveKey>();
                    foreach (var item in input.EnumerateArray())
                    {
                        if (item.ValueKind != JsonValueKind.Object || item.EnumerateObject().Count() != 7 ||
                            item.EnumerateObject().Select(p => p.Name).Distinct(StringComparer.Ordinal).Count() != 7)
                            throw new InvalidDataException("Each width key requires exactly seven fields.");
                        double Number(string name) =>
                            item.TryGetProperty(name, out var field) && field.ValueKind == JsonValueKind.Number &&
                            field.TryGetDouble(out var number) ? number : throw new InvalidDataException($"Invalid width key {name}.");
                        if (!item.TryGetProperty("interpolation", out var interpolation) || interpolation.ValueKind != JsonValueKind.String)
                            throw new InvalidDataException("Invalid width interpolation.");
                        var mode = interpolation.GetString() switch
                        {
                            "Constant" => CurveInterpolation.Constant,
                            "Linear" => CurveInterpolation.Linear,
                            "Cubic" => CurveInterpolation.Cubic,
                            _ => throw new InvalidDataException("Interpolation must be Constant, Linear or Cubic.")
                        };
                        parsed.Add(new(Guid.NewGuid(), Number("distance"), Number("value"), Number("inSlope"),
                            Number("outSlope"), mode, Number("inWeight"), Number("outWeight")));
                    }
                    curve = new(parsed);
                }
                graph.SetCpuRibbonWidthProfile(node, widthScale, curve);
                return JsonSerializer.Serialize(new { nodeId, profile = ParticleTopology.Read(node.Parameters), verified = false }, JsonOptions);
            }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_set_cpu_ribbon_width_wave", Destructive = false, OpenWorld = false)]
    [Description("Enable or remove the root CPU Ribbon width wave as one undoable edit. Null removes the wave; enabling without a width profile creates an explicit identity curve. Unity/Godot diagnostics are manual offscreen only; seek unsupported; unverified.")]
    public static Task<string> SetCpuRibbonWidthWave(ActiveGraphProvider activeGraph,
        [Description("Enabled root CPU Particle node GUID.")] string nodeId,
        [Description("Null or exactly {amplitude,distanceCycles,cyclesPerSecond,phaseCycles}.")] JsonElement? wave = null) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            try
            {
                CpuRibbonWidthWave? parsed = null;
                if (wave.HasValue && wave.Value.ValueKind != JsonValueKind.Null)
                {
                    var input = wave.Value;
                    if (input.ValueKind != JsonValueKind.Object)
                        throw new InvalidDataException("A width wave must be an object.");
                    var fields = input.EnumerateObject().ToArray();
                    if (fields.Length != 4 || fields.Select(field => field.Name).Distinct(StringComparer.Ordinal).Count() != 4 ||
                        fields.Any(field => field.Name is not ("amplitude" or "distanceCycles" or "cyclesPerSecond" or "phaseCycles") ||
                            field.Value.ValueKind != JsonValueKind.Number))
                        throw new InvalidDataException("A width wave requires exactly four numeric fields.");
                    double Number(string name) => input.TryGetProperty(name, out var item) && item.TryGetDouble(out var value)
                        ? value : throw new InvalidDataException("Invalid width wave value.");
                    parsed = new(Number("amplitude"), Number("distanceCycles"), Number("cyclesPerSecond"), Number("phaseCycles"));
                }
                var graph = activeGraph.Graph;
                var node = FindNode(graph, nodeId);
                graph.SetCpuRibbonWidthWave(node, parsed);
                return JsonSerializer.Serialize(new { nodeId, profile = ParticleTopology.Read(node.Parameters), verified = false, seekSupported = false }, JsonOptions);
            }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { throw new McpException(ex.Message); }
        });

    [McpServerTool(Name = "libera_graph_reset_cpu_ribbon_width_profile", Destructive = false, OpenWorld = false)]
    [Description("Remove the CPU Ribbon width profile and wave, restoring the legacy unit width in one undoable edit.")]
    public static Task<string> ResetCpuRibbonWidthProfile(ActiveGraphProvider activeGraph,
        [Description("Enabled root CPU Particle node GUID.")] string nodeId) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            try
            {
                var graph = activeGraph.Graph;
                var node = FindNode(graph, nodeId);
                graph.RemoveCpuRibbonWidthProfile(node);
                return JsonSerializer.Serialize(new { nodeId, profile = ParticleTopology.Read(node.Parameters), verified = false }, JsonOptions);
            }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { throw new McpException(ex.Message); }
        });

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
            AddPorts(result, node.Definition, node.HasPorts);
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
