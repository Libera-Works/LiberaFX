using System.ComponentModel;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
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
    [Description("General rules, without arguments, not about one particle: how particle lines (topologies) and Constraints are made, in the Topology Graph of a CPU/GPU Particle and in the World Topology graph, the node kinds and how ◆ names are drawn.")]
    public static string ParticleCapabilities() =>
        JsonSerializer.Serialize(new
        {
            topologyGraph = new
            {
                where = "Each CPU or GPU Particle has a stage Connect after Update with any number of Topology cards (libera_graph_particle_connect lists, adds, moves and removes them; libera_graph_enter with the cardId opens one). The Source in it means this particle. The document root's TopologyLayer container is the World Topology graph, whose Sources name World Fields or Point Sets.",
                nodeKinds = new[]
                {
                    TopologyLayer.SourceKind.Value, TopologyLayer.TrailKind.Value, TopologyLayer.ChainKind.Value,
                    TopologyLayer.RadialKind.Value, TopologyLayer.SpatialKind.Value, TopologyLayer.ShortestPathKind.Value,
                    TopologyLayer.PropagationKind.Value, TopologyLayer.SequentialKind.Value, TopologyLayer.MergeKind.Value,
                    TopologyLayer.FilterKind.Value, TopologyLayer.InterpolateKind.Value, TopologyLayer.CustomKind.Value, TopologyLayer.PointOrderKind.Value, TopologyLayer.SurfaceEdgesKind.Value, TopologyLayer.OutputKind.Value
                },
                wiring = "Create the nodes with libera_graph_create_node or libera_graph_apply_plan and connect Source -> rules -> Topology Output through their '" + TopologyLayer.DrawPort + "' ports. The graph flows top to bottom. Set the Topology Output's '" + TopologyLayer.OutputParameter + "' parameter: that is the ◆ name.",
                pointSets = "A World Topology Source that names a Point Set joins its points with a rule; " + TopologyLayer.PointOrderKind.Value + " (Point Set sources only) joins them in the set's own order, one strip for each strip of a Sort Points card (PointSetSort, between the Attribute Graph source and its Point Set Output). Such a topology needs no particle system: a Direct Draw's Direct Ribbon Renderer draws it, built once while the set does not change and moved by the Direct Draw's Matrix. Its closed parameter makes every strip a ring (a last point at the first one's place is the seam). " + TopologyLayer.SurfaceEdgesKind.Value + " joins points where the surface of a Point Set has an edge: its pointSet names the surface (empty: the Source itself, when that is a Point Set). With a CPU or GPU particle as the Source the particle that was born k-th sits on point k, so emit as many as the set has points; a Shape Even Sphere or Even Hemisphere gives points that are spread evenly. An effect whose root holds only Direct Draws has no end of its own: it keeps playing until stopped, with AutoDestroyWhenIdle on or off.",
                draw = "Draw a ◆ name with a Ribbon renderer card: " + RibbonRendererSchema.CpuKindName + " in a CPU Particle, " + RibbonRendererSchema.GpuKindName + " in a GPU Particle, or a Direct Draw's Direct Ribbon Renderer (" + RibbonRendererSchema.CpuKindName + " in the Direct Draw) in the Effect Graph; set the card's '" + TopologyLayer.DrawParameter + "' parameter. One Draw Matrix per point, the drawer's: a particle's own card uses that system's Draw Matrix; a Direct Draw uses only its own (a particle ◆ arrives in the system's simulation space, so wire the system's Draw Matrix to the Direct Draw to match; particles emitted from Owner Matrix are already in the world, leave it unconnected). Read the node list for each rule's parameters."
            },
            constraintGraph = new
            {
                where = "A CPU or GPU Particle's Connect also takes any number of Constraint cards (libera_graph_particle_connect; libera_graph_enter nodeId \"constraint\" opens the first one, created when missing). The cards run from top to bottom, each once a step for all particles together. A Constraint links with a ◆ of a Topology card above it; a lower Constraint wins where two disagree.",
                nodeKinds = new[] { "CpuParticleConstraintShape", "CpuParticleConstraintSolver" },
                wiring = "The cards flow top to bottom: up to 8 Constraint Shapes, each connected to the 'shapes' port of the next card, down to the one Constraint Solver of the card. To hold a floor for good, give every Constraint the same shapes. Nothing is wired from Update. On a CPU Particle InvMass and RestScale are pins of Particle Stage Output in Spawn or Update; on a GPU Particle they are attributes of these names (gpu_describe, constraints)."
            }
        }, JsonOptions);

    [McpServerTool(Name = "libera_graph_list_node_types", ReadOnly = true, OpenWorld = false)]
    [Description("Browse the node types, by default a sorted summary page of those that can be added to the active graph (usableHereOnly=false for every type). summaryOnly=false adds descriptions, ports, parameters and conversions: read it before setting values. Use the returned kind or qualifiedName to create nodes. A pin with id=null is the default pin. A row with types is one card for all of them: create one of its kinds. In the help: places, renderer cards of the project, Sequence outputs.")]
    [McpToolHelp("Browse the active project's authoring types. Returns a sorted summary page by default. Without kinds, lists only the types that can be added to the active graph (its place: Effect Graph, Spawnable, CPU stage, CPU/GPU Render Graph, Custom Topology, ...); set usableHereOnly=false for every type. Each row has usableHere and places (the places where the type is usable, from its node definition). Set summaryOnly=false for descriptions, ports, parameters and explicit conversions. A project's own renderer card has renderer (the name its drawing code registers in the engine) and, when an effect with it cannot be converted, conversionProblem. Port arrays are empty when there are no pins; a pin with id=null is the default pin. Use libera_graph_describe_node_ports for effective instance pins. Sequence outputs then_0, then_1, etc. execute in order. An input or output card (Group Input, Spawn Input, Particle Output, ...) and a math node are one row for all their types; types gives the kind of each type of an input or output card, and libera_graph_set_node_type changes it later. Use the returned kind or qualifiedName to create nodes; libera_graph_create_node refuses a type that is not usable in the active graph.")]
    public static Task<string> ListNodeTypes(ActiveGraphProvider activeGraph,
        [Description("Optional substring of kind, type name, display name, qualified name, group or enum name.")] string? query = null,
        [Description("Optional exact catalog group (original or localized name).")] string? group = null,
        [Description("Return brief entries only (default). Set false for full details.")] bool summaryOnly = true,
        [Description("Optional exact list of kind IDs returned by this tool. Listed kinds are returned even when they are not usable here.")] string[]? kinds = null,
        [Description("Number of matching rows to skip, starting at zero.")] int offset = 0,
        [Description("Maximum rows per page, 1–100. A shorter page means there are no more matches.")] int limit = 50,
        [Description("Only types that can be added to the active graph (default true; ignored when kinds is given).")] bool usableHereOnly = true) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            if (offset < 0 || limit is < 1 or > 100)
            {
                throw new McpException("offset must be nonnegative and limit must be between 1 and 100.");
            }

            var requested = kinds?.ToHashSet(StringComparer.OrdinalIgnoreCase);
            var graph = activeGraph.Graph;
            var creatable = graph.CreatableNodeKinds();
            var rows = graph.AvailableNodeDefinitions
                .Where(definition => requested is null ? !GraphConversionRegistry.IsNeverListed(definition.Kind) && (!usableHereOnly || creatable.Contains(definition.Kind))
                    : requested.Contains(definition.Kind.Value))
                .Select(definition => (Definition: definition, Entry: new NodeCatalogEntryViewModel(definition)))
                .Where(row => MatchesGroup(row.Definition, group) &&
                    (string.IsNullOrWhiteSpace(query) || new[] { row.Definition.Kind.Value, row.Definition.TypeName,
                        row.Definition.Name, row.Entry.Name, row.Definition.QualifiedName, row.Entry.SearchTerms,
                        row.Entry.Group }.Any(text => text.Contains(query, StringComparison.OrdinalIgnoreCase))))
                .OrderBy(row => row.Definition.QualifiedName, StringComparer.OrdinalIgnoreCase)
                .Skip(offset).Take(limit)
                .Select(row =>
                {
                    var encoded = EncodeDefinition(row.Definition, row.Entry.Name, summaryOnly);
                    encoded["usableHere"] = creatable.Contains(row.Definition.Kind);
                    // #391: by the kind alone; libera_graph_not_drawn judges the nodes of the effect.
                    if (graph.RendererJudge?.Of(row.Definition.Kind) is { IsNotDrawn: true } verdict)
                        encoded["notDrawnIn"] = JsonSerializer.SerializeToNode(TargetRendererMcpTools.Answers(verdict), JsonOptions);
                    return encoded;
                });
            return JsonSerializer.Serialize(rows, JsonOptions);
        });

    [McpServerTool(Name = "libera_graph_describe_node_ports", ReadOnly = true, OpenWorld = false)]
    [Description("Read all effective input/output pins and non-hidden parameter definitions, including advanced items, regardless of UI expansion. Connect using port IDs, not display names; labels can differ from the editor language. An empty array means no pins; a null id denotes the default pin. In a Procedural Texture or Material the type of a pin says which of the four channels of its value count.")]
    public static Task<string> DescribeNodePorts(ActiveGraphProvider activeGraph,
        [Description("GUID of the node in the current graph.")] string nodeId) =>
        ChatMcpExecution.InvokeAsync(() =>
        {
            var node = FindNode(activeGraph.Graph, nodeId);
            var result = new JsonObject();
            var definition = node.Definition;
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
        // #121: the places where the type is usable (node JSON "places"), as place ids.
        result.Remove("Places");
        result["places"] = new JsonArray(NodeAvailability.UsablePlaces(definition)
            .Select(place => (JsonNode)JsonValue.Create(NodePlaces.Id(place))).ToArray());
        if (GraphEnumBranchSchema.TryGetEnumDefinition(definition.Kind, out var enumeration))
        {
            result["enumType"] = $"enum:{enumeration.TypeId:D}";
            result["enumName"] = enumeration.QualifiedName;
        }

        // #361: one row for all the types of an input or output card; each has a kind of its own.
        if (BoundaryTypes.TryFamily(definition.Kind, out var boundary) && boundary.Base == definition.Kind)
        {
            result["types"] = JsonSerializer.SerializeToNode(boundary.Variants.Where(item => !GraphEnumBranchSchema.IsEnumPort(item.PortType))
                .Select(item => new { type = item.PortType, kind = item.Kind.Value }), JsonOptions);
            if (boundary.Variants.Any(item => GraphEnumBranchSchema.IsEnumPort(item.PortType)))
                result["enumTypes"] = "enum:<GUID> of libera_graph_list_enums, with libera_graph_set_node_type";
        }

        // #302: a project's own renderer: the name its drawing code registers, and why no effect with the card can be converted.
        if (ProjectRenderers.Is(definition))
        {
            if (summaryOnly && definition.Renderer is { } renderer) result["renderer"] = renderer;
            if (ProjectRenderers.Problem(definition, LiberaFx.Converter.Gpu.ProjectNodePacks.Owner) is { } problem) result["conversionProblem"] = problem;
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
                (port.Id, port.Name, port.Hint, port.DefaultValue, definition.IsAdvancedInput(port.Id))),
            definition.GetInputPortType, definition.GetInputPortCategory, definition.IsAdvancedInput(null));
        result["outputPorts"] = EncodePorts(hasPorts, definition.OutputPorts?.Select(port =>
                (port.Id, port.Name, port.Hint, (JsonElement?)null, definition.IsAdvancedOutput(port.Id))),
            definition.GetOutputPortType, definition.GetOutputPortCategory, false);
    }

    private static JsonNode? EncodePorts(bool hasPorts, IEnumerable<(string Id, string Name, string? Hint, JsonElement? DefaultValue, bool Advanced)>? namedPorts,
        Func<string?, string?> getType, Func<string?, GraphPortCategory> getCategory, bool defaultAdvanced)
    {
        IEnumerable<(string? Id, string Name, string? Hint, JsonElement? DefaultValue, bool Advanced)> ports = !hasPorts ? [] :
            namedPorts is null ? [(null, "Default", null, null, defaultAdvanced)] :
            namedPorts.Select(port => ((string?)port.Id, port.Name, port.Hint, port.DefaultValue, port.Advanced));
        return new JsonArray(ports.Select(port =>
        {
            var type = getType(port.Id);
            var result = JsonSerializer.SerializeToNode(new
            {
                port.Id, port.Name, port.DefaultValue, port.Advanced, portType = type, category = getCategory(port.Id),
                enumName = EnumName(type)
            }, JsonOptions);
            // #599: the type or the range that the name does not say.
            if (port.Hint is { } hint) result!["hint"] = hint;
            return result;
        }).ToArray());
    }

    private static string? EnumName(string? type) =>
        type is not null && GraphEnumDefinition.TryGetTypeId(type, out var enumId)
            ? GraphEnumDefinition.All.GetValueOrDefault(enumId)?.QualifiedName : null;

    // #466: a value that is not set is left out, and a child graph is only named: most answers are read for the graph that is open.
    private static JsonObject EncodeGraph(GraphSnapshot snapshot, bool childGraphs = false, OuterNames? outer = null)
    {
        if (snapshot.Code is not null) return EncodeCode(snapshot);
        var graph = JsonSerializer.SerializeToNode(childGraphs ? snapshot : snapshot with { Nodes = [.. snapshot.Nodes.Select(WithoutChild)] }, GraphOptions)!.AsObject();
        AddTypes(snapshot, graph["nodes"]!.AsArray(), childGraphs, outer);
        return graph;
    }

    private static JsonObject EncodeNode(GraphNodeSnapshot snapshot)
    {
        var node = JsonSerializer.SerializeToNode(WithoutChild(snapshot), GraphOptions)!.AsObject();
        AddType(snapshot, node, childGraphs: false);
        return node;
    }

    // What a plan made: the caller knows the rest of the graph.
    private static string EncodePlan(GraphSnapshot graph, IReadOnlySet<Guid> before, IReadOnlyDictionary<Guid, string> keys, IReadOnlySet<Guid> changed)
    {
        var added = graph.Nodes.Where(node => !before.Contains(node.Id)).Select(node => node.Id).ToHashSet();
        var whole = EncodeGraph(graph)["nodes"]!.AsArray();
        var nodes = new JsonArray();
        for (var index = 0; index < graph.Nodes.Count; index++)
        {
            var id = graph.Nodes[index].Id;
            if (!added.Contains(id) && !changed.Contains(id)) continue;
            var node = whole[index]!.DeepClone();
            if (keys.TryGetValue(id, out var key)) node["key"] = key;
            nodes.Add(node);
        }
        return new JsonObject
        {
            ["nodes"] = nodes,
            ["connections"] = JsonSerializer.SerializeToNode(graph.Connections.Where(wire => added.Contains(wire.SourceNodeId) || added.Contains(wire.TargetNodeId)), GraphOptions)
        }.ToJsonString(JsonOptions);
    }

    private static GraphNodeSnapshot WithoutChild(GraphNodeSnapshot node) => node.ChildGraph is null ? node : node with { ChildGraph = null };

    private static JsonObject ShortGraph(GraphSnapshot graph, bool isOutermost = true)
    {
        if (graph.Code is not null) return EncodeCode(graph);
        var nodes = new JsonArray();
        foreach (var node in graph.Nodes)
        {
            var named = new JsonObject { ["id"] = node.Id, ["kind"] = node.Kind.Value };
            var type = GraphNodeDefinition.TryFind(node.Kind.Value, out var definition) ? definition!.TypeName : node.Kind.Value;
            if (type != node.Kind.Value) named["typeName"] = type;
            named["name"] = node.Name;
            if (node.ChildGraph is { } child) named["childGraph"] = ShortGraph(child, isOutermost: false);
            nodes.Add(named);
        }
        return isOutermost ? new() { ["short"] = true, ["nodes"] = nodes } : new() { ["nodes"] = nodes };
    }

    private static void AddTypes(GraphSnapshot graph, JsonArray nodes, bool childGraphs, OuterNames? outer)
    {
        var resolved = GraphPolymorphism.Resolve(graph, outer);
        for (var index = 0; index < graph.Nodes.Count; index++)
        {
            var snapshot = graph.Nodes[index];
            var node = nodes[index]!.AsObject();
            AddType(snapshot, node, childGraphs, graph);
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

    private static void AddType(GraphNodeSnapshot snapshot, JsonObject node, bool childGraphs, GraphSnapshot? around = null)
    {
        node["typeName"] = GraphNodeDefinition.TryFind(snapshot.Kind.Value, out var definition)
            ? definition!.TypeName : snapshot.Kind.Value;
        // Baked points and grids are megabytes that no client can read: only their size is told.
        for (var index = 0; index < (snapshot.Parameters?.Count ?? 0); index++)
            if (snapshot.Parameters![index] is { Type: NodeParameter.BakedDataType, Value.ValueKind: JsonValueKind.String } baked && baked.Value.GetRawText().Length > 256)
                node["parameters"]![index]!["value"] = $"({baked.Value.GetRawText().Length} characters of baked data, not shown)";
        if (snapshot.ChildGraph is { } child)
        {
            if (child.Code is not null) node["childGraph"] = EncodeCode(child);
            else if (childGraphs) AddTypes(child, node["childGraph"]!["nodes"]!.AsArray(), childGraphs, around is null ? null : OuterNames.Of(around, snapshot.Kind));
            else node["childGraph"] = ShortGraph(child);
        }
    }
}
