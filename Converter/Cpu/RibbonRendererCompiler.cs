using System.Text.Json;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #155: compiles the Ribbon renderers (CPU / GPU / Direct Ribbon Renderer, RibbonRendererSchema) after the topology
/// lowering: a CPU draw for render_config.cpuParticles[] (kind "ribbon") or a GPU particles' topology draw for the GPU
/// program. Metadata lowering only: none of these nodes, nor the Ribbon Point List / Point History, is a numeric VM
/// instruction.
/// </summary>
public static class RibbonRendererCompiler
{
    public const string CpuTypeId = "864fea49-8719-4c36-a7d1-1f3000000004";
    public const string GpuTypeId = "864fea49-8719-4c36-a7d1-1f3000000005";
    public const string ListId = "864fea49-8719-4c36-a7d1-1f3000000002";
    public const string HistoryId = "864fea49-8719-4c36-a7d1-1f3000000003";
    /// <summary>#181: a ribbon with nothing on its Material pin draws the engine's built-in vertex-coloured ribbon.</summary>
    public const string DefaultMaterial = "builtin:default-ribbon";

    private static bool Is(GraphNodeKind kind, string id, string name) =>
        kind.Value == name || string.Equals(kind.Value, id, StringComparison.OrdinalIgnoreCase);

    public static bool IsNode(GraphNodeKind kind) => RibbonRendererSchema.Is(kind);
    public static bool IsHelper(GraphNodeKind kind) =>
        Is(kind, ListId, "RibbonPointList") || Is(kind, HistoryId, "RibbonPointHistory");
    public static bool IsMetadata(GraphNodeKind kind) => IsNode(kind) || IsHelper(kind);

    public sealed record Point(double[] Position, double Width, double[] Color);

    /// <summary>
    /// #89: a Ribbon renderer's U mapping (LiberaRibbonOptions, LbRibbonUv.h). Mode 0 Stretch, 1 Tile,
    /// 2 3-Slice (Length), 3 3-Slice (Ratio), 4 Tile (World) (#149: U pinned where the trail laid it down). Only the active mode's values are checked; the others
    /// are written as neutral values (repeat length 1, the rest 0) so a hidden stale value never fails.
    /// </summary>
    public sealed record UvSettings(int Mode, double RepeatLength, double HeadLength, double TailLength,
        double HeadRatio, double TailRatio, double HeadU, double TailU)
    {
        public static IReadOnlyList<string> Names { get; } = ["stretch", "tile", "threeSliceLength", "threeSliceRatio", "tileWorld"];
        public string Name => Names[Mode];

        /// <summary>
        /// The GPU topology's Uv constant (GpuShared/GpuRibbonUv.lsl): Tile (repeat length, 0, 0, 0);
        /// 3-Slice (head, tail, head U, tail U) with world lengths (Length) or fractions (Ratio); Stretch zeros.
        /// </summary>
        public double[] GpuParams => Mode switch
        {
            1 or 4 => [RepeatLength, 0, 0, 0],
            2 => [HeadLength, TailLength, HeadU, TailU],
            3 => [HeadRatio, TailRatio, HeadU, TailU],
            _ => [0, 0, 0, 0]
        };
    }

    private static UvSettings ReadUv(GraphNodeSnapshot node, GraphNodeDefinition definition)
    {
        var mode = Parameter(node, "uvMode", definition).GetInt32();
        if (mode is < 0 or > 4)
        {
            throw new InvalidDataException($"Ribbon renderer '{node.Name}' has an unknown UV mode {mode}.");
        }
        double Read(string id, bool active, double neutral) => active ? Number(Parameter(node, id, definition), id) : neutral;
        var repeatLength = Read("repeatLength", mode is 1 or 4, 1);
        var headLength = Read("headLength", mode == 2, 0);
        var tailLength = Read("tailLength", mode == 2, 0);
        var headRatio = Read("headRatio", mode == 3, 0);
        var tailRatio = Read("tailRatio", mode == 3, 0);
        var headU = Read("headU", mode is 2 or 3, 0);
        var tailU = Read("tailU", mode is 2 or 3, 0);
        if (repeatLength <= 0)
        {
            throw new InvalidDataException($"Ribbon renderer '{node.Name}': Tile needs a positive repeat length.");
        }
        if (headLength < 0 || tailLength < 0)
        {
            throw new InvalidDataException($"Ribbon renderer '{node.Name}': 3-Slice head and tail lengths must be 0 or more.");
        }
        if (headRatio is < 0 or > 1 || tailRatio is < 0 or > 1 || headRatio + tailRatio > 1 + 1e-6)
        {
            throw new InvalidDataException($"Ribbon renderer '{node.Name}': 3-Slice head and tail ratios must be 0..1 and add up to 1 or less.");
        }
        if (headU is < 0 or > 1 || tailU is < 0 or > 1 || headU + tailU > 1 + 1e-6)
        {
            throw new InvalidDataException($"Ribbon renderer '{node.Name}': 3-Slice head and tail U must be 0..1 and add up to 1 or less.");
        }
        return new(mode, repeatLength, headLength, tailLength, headRatio, tailRatio, headU, tailU);
    }

    private static JsonElement Parameter(GraphNodeSnapshot node, string id, GraphNodeDefinition? definition = null)
    {
        definition ??= GraphNodeDefinition.All.Single(item => item.Kind == node.Kind);
        var declared = definition.Parameters.Single(item => item.Id == id);
        var saved = node.Parameters?.SingleOrDefault(item => item.Id == id);
        if (saved is not null && saved.Type != declared.Type)
        {
            throw new InvalidDataException($"Invalid Ribbon parameter '{id}' type.");
        }
        var value = saved?.Value ?? declared.DefaultValue;
        if (!NodeParameter.IsValidValue(declared.Type, value))
        {
            throw new InvalidDataException($"Invalid Ribbon parameter '{id}'.");
        }
        return value;
    }

    private static double Number(JsonElement value, string label)
    {
        if (value.ValueKind != JsonValueKind.Number || !value.TryGetDouble(out var number) ||
            !double.IsFinite(number) || Math.Abs(number) > float.MaxValue)
        {
            throw new InvalidDataException($"Ribbon {label} must be a finite float.");
        }
        return number;
    }

    private static double[] Vector(JsonElement value, int width, string label)
    {
        if (value.ValueKind != JsonValueKind.Array || value.GetArrayLength() != width)
        {
            throw new InvalidDataException($"Ribbon {label} must have {width} components.");
        }
        return value.EnumerateArray().Select(item => Number(item, label)).ToArray();
    }

    public static Point[] ParsePoints(string json)
    {
        if (json.Length > 4096)
        {
            throw new InvalidDataException("Ribbon points JSON exceeds 4096 characters.");
        }
        try
        {
            using var document = JsonDocument.Parse(json);
            var root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Array || root.GetArrayLength() is < 2 or > 64)
            {
                throw new InvalidDataException("Ribbon point list must contain 2 to 64 points.");
            }
            return root.EnumerateArray().Select(item =>
            {
                if (item.ValueKind != JsonValueKind.Object ||
                    !item.TryGetProperty("position", out var position) ||
                    !item.TryGetProperty("width", out var width) ||
                    !item.TryGetProperty("color", out var color) ||
                    item.EnumerateObject().Count() != 3)
                {
                    throw new InvalidDataException("Each point requires only position, width and color.");
                }
                var w = Number(width, "point width");
                if (w < 0)
                {
                    throw new InvalidDataException("Point width must be nonnegative.");
                }
                return new Point(Vector(position, 3, "position"), w, Vector(color, 4, "color"));
            }).ToArray();
        }
        catch (JsonException exception)
        {
            throw new InvalidDataException("Invalid Ribbon points JSON.", exception);
        }
    }

    private static Point[] ResolveListPoints(GraphNodeSnapshot source)
    {
        var parsed = ParsePoints(Parameter(source, "pointData").GetString()!);
        var storedCount = source.Parameters?.FirstOrDefault(parameter => parameter.Id == "pointCount");
        if (storedCount is null) return parsed;
        if (storedCount.Type != "int" || storedCount.Value.ValueKind != JsonValueKind.Number ||
            !storedCount.Value.TryGetInt32(out var count) || count is < 2 or > 64)
            throw new InvalidDataException("Ribbon point count must be between 2 and 64.");
        if (count == parsed.Length) return parsed;
        if (count < parsed.Length) return parsed[..count];
        var extended = new Point[count];
        Array.Copy(parsed, extended, parsed.Length);
        for (var index = parsed.Length; index < count; index++)
            extended[index] = new([index, 0, 0], 1, [1, 1, 1, 1]);
        return extended;
    }

    /// <summary>
    /// Call after graph/group lowering, with nodes and target-indexed connections from
    /// the same instance scope. The caller adds the returned object to render_config.cpuParticles[].
    /// </summary>
    public static object CreateDraw(GraphNodeSnapshot node,
        IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes,
        ILookup<Guid, GraphConnectionSnapshot> connections,
        IRenderResourceBindingContext? resources = null, IReadOnlyList<Guid>? instancePath = null,
        IReadOnlyDictionary<Guid, IReadOnlyList<Guid>>? instanceScopes = null)
    {
        if (!IsNode(node.Kind))
        {
            throw new InvalidDataException("Expected a Ribbon renderer.");
        }
        var definition = RenderNodeSchema.Effective(GraphNodeDefinition.All.Single(item => item.Kind == node.Kind), node.Parameters);
        var scopes = instanceScopes ?? new Dictionary<Guid, IReadOnlyList<Guid>>();
        var proceduralMaterial = ProceduralProgramBindings.Source(node, RendererInputs.MaterialPort, "ProceduralMaterial", nodes, connections, scopes);
        var sources = connections[node.Id].Where(edge => edge.TargetPortId == "points").ToArray();
        // W3-2: a particle topology (set by TopologyLayer.Lower) instead of a wired point source.
        var particles = TopologyLayer.ParticleRoute.Decode(node);
        GraphNodeSnapshot? source = null;
        if (particles is not null)
        {
            // CPU particle systems compile into their own programs (not this render scope); Lower checked
            // that the system is in the draw's graph. The engine reads it by this id in the draw's scope.
            // W4: a Field topology reads the captured particles of Field `particles.Field` instead;
            // #103: a Point Set topology reads the points of Point Set `particles.PointSet`.
            if (sources.Length != 0 ||
                (particles.System != Guid.Empty ? 1 : 0) + (particles.Field >= 0 ? 1 : 0) + (particles.PointSet >= 0 ? 1 : 0) != 1)
                throw new InvalidDataException("Ribbon renderer of particles requires a CPU particle system in the same graph.");
        }
        else if (sources.Length != 1 || sources[0].SourcePortId is not null ||
            !nodes.TryGetValue(sources[0].SourceNodeId, out source) || !IsHelper(source.Kind))
        {
            throw new InvalidDataException("Ribbon renderer requires one connected point source.");
        }
        var isList = source is not null && Is(source.Kind, ListId, "RibbonPointList");
        var points = isList ? ResolveListPoints(source!) : Array.Empty<Point>();
        var inputs = new List<object>();
        void Input(GraphNodeSnapshot target, string port, string id, double[] defaults, object? materialParameter = null)
        {
            var matches = connections[target.Id].Where(edge => edge.TargetPortId == port).ToArray();
            if (matches.Length > 1)
            {
                throw new InvalidDataException($"Multiple sources on '{port}'.");
            }
            var edge = matches.SingleOrDefault();
            var component = 0;
            if (edge is not null)
            {
                if (!nodes.TryGetValue(edge.SourceNodeId, out var valueNode) || IsMetadata(valueNode.Kind))
                {
                    throw new InvalidDataException($"Ribbon '{port}' requires a numeric source.");
                }
                var valueDefinition = GraphNodeDefinition.All.Single(item => item.Kind == valueNode.Kind);
                var outputType = valueDefinition.GetOutputPortType(edge.SourcePortId);
                var expected = defaults.Length switch { 1 => "Float", 3 => "FloatX3", _ => "FloatX4" };
                if (outputType != expected)
                {
                    throw new InvalidDataException($"Ribbon '{port}' expects {expected}.");
                }
                if (valueDefinition.TypeName.StartsWith("BreakVector", StringComparison.Ordinal))
                {
                    component = valueDefinition.OutputPorts!.ToList().FindIndex(output => output.Id == edge.SourcePortId);
                    if (component < 0)
                    {
                        throw new InvalidDataException("Invalid source component.");
                    }
                }
            }
            inputs.Add(new { id, width = defaults.Length, sourceNodeId = edge?.SourceNodeId,
                sourceComponent = component, defaults, materialParameter });
        }

        var width = Number(Parameter(node, "width", definition), "width multiplier");
        if (width < 0)
        {
            throw new InvalidDataException("Width multiplier must be nonnegative.");
        }
        Input(node, "width", "width", [width]);
        Input(node, "tint", "tint", Vector(Parameter(node, "tint", definition), 4, "tint"));
        var capacity = 0;
        var maxAge = 0d;
        var maxLength = 0d;
        var minDistance = 0d;
        if (source is null)
        {
            // Particles: width and color per point come from the particles.
        }
        else if (isList)
        {
            for (var index = 0; index < points.Length; index++)
                Input(source, $"position{index}", $"position{index}", points[index].Position);
            foreach (var edge in connections[source.Id])
            {
                if (edge.TargetPortId is { } pin && pin.StartsWith("position", StringComparison.Ordinal) &&
                    int.TryParse(pin["position".Length..], out var index) && index >= points.Length)
                    throw new InvalidDataException($"{pin} has no corresponding list point.");
            }
        }
        else
        {
            capacity = Parameter(source, "capacity").GetInt32();
            maxAge = Number(Parameter(source, "maxAge"), "maximum age");
            var pointWidth = Number(Parameter(source, "width"), "point width");
            maxLength = Number(Parameter(source, "maxLength"), "maximum length");
            minDistance = Number(Parameter(source, "minDistance"), "point spacing");
            if (capacity is < 2 or > 4096 || maxAge <= 0 || pointWidth < 0)
            {
                throw new InvalidDataException("History capacity must be 2..4096, age positive and width nonnegative.");
            }
            if (maxLength is < 0 or > 1e15 || minDistance is < 0 or > 1e6)
            {
                throw new InvalidDataException("History maximum length and point spacing must be 0 or more (0 off).");
            }
            Input(source, "position", "position", Vector(Parameter(source, "position"), 3, "position"));
            Input(source, "width", "pointWidth", [pointWidth]);
            Input(source, "color", "pointColor", Vector(Parameter(source, "color"), 4, "color"));
        }
        var uv = ReadUv(node, definition);
        // #181: the card's Material pin (after Lift, wired straight from the scope): an Engine Material (its slot,
        // textures and parameter inputs) or a Procedural Material, which Lift gives to a card that has none (#647).
        var materialEdge = connections[node.Id].SingleOrDefault(edge => edge.TargetPortId == RendererInputs.MaterialPort);
        var engineMaterial = materialEdge is not null && nodes.TryGetValue(materialEdge.SourceNodeId, out var materialSource) &&
            GraphNodeDefinition.Find(materialSource.Kind)?.TypeName == "EngineMaterial" ? materialSource : null;
        object[] materials = [];
        object[] textures = [];
        if (engineMaterial is not null)
        {
            var scope = resources?.GetInstancePath(engineMaterial.Id, instancePath ?? []) ?? instancePath ?? [];
            var materialDefinition = RenderNodeSchema.Effective(GraphNodeDefinition.Find(engineMaterial.Kind)!, engineMaterial.Parameters);
            var entries = RenderNodeSchema.Read(materialDefinition, engineMaterial.Parameters);
            foreach (var entry in entries.Where(item => item.Kind is "scalar" or "vector"))
            {
                var value = Parameter(engineMaterial, entry.Id, materialDefinition);
                Input(engineMaterial, entry.Id, entry.Id, entry.Kind == "scalar" ? [Number(value, entry.Name)] : Vector(value, 4, entry.Name),
                    new { name = entry.Name, kind = entry.Kind, slot = entry.Slot, association = RenderNodeSchema.MaterialAssociation(entry), index = entry.Index });
            }
            textures = entries.Where(entry => entry.Kind == "texture").Select(object (entry) =>
            {
                var raw = Parameter(engineMaterial, entry.Id, materialDefinition).GetString() ?? "";
                return new
                {
                    name = entry.Name,
                    slot = entry.Slot,
                    path = resources?.ResolvePath(engineMaterial.Id, "texture:" + entry.Id, "texture", raw, scope) ?? raw,
                    association = RenderNodeSchema.MaterialAssociation(entry),
                    index = entry.Index
                };
            }).ToArray();
            materials = RenderNodeSchema.ReadMaterials(materialDefinition, engineMaterial.Parameters)
                .Where(slot => !string.IsNullOrEmpty(slot.Path) ||
                    resources?.HasResourceUse(engineMaterial.Id, $"material:{slot.Slot}", scope) == true)
                .Select(object (slot) => new
                {
                    slot = slot.Slot,
                    path = resources?.ResolvePath(engineMaterial.Id, $"material:{slot.Slot}", "material", slot.Path, scope) ?? slot.Path
                }).ToArray();
            if (materials.Length != 1)
                throw new InvalidDataException($"Ribbon renderer '{node.Name}': its Engine Material needs exactly one material (slot 0).");
        }
        var path = proceduralMaterial is not null ? SpriteMaterial.Procedural
            : engineMaterial is not null ? SpriteMaterial.Engine
            : throw new InvalidDataException($"Ribbon renderer '{node.Name}' has no material.");
        var crossRibbon = Parameter(node, "crossRibbon", definition).GetBoolean();
        var cameraFacing = Parameter(node, "cameraFacing", definition).GetBoolean();
        var ribbonMode = crossRibbon ? "cross" : "single";
        var facing = !crossRibbon && cameraFacing ? "camera" : "fixedUp";
        // #186 Loop: every strip drawn closed (Core: LIBERA_RIBBON_STRIP_CLOSED).
        var loop = Parameter(node, "loop", definition).GetBoolean();
        var up = Vector(Parameter(node, "up", definition), 3, "up");
        object plane = particles is null
            ? new
            {
                version = 1, sourceKind = isList ? "list" : "history", sourceNodeId = source!.Id,
                points, capacity, maxAge, maxLength, minDistance, ribbonMode, loop, facing, up, uvMode = uv.Name, repeatLength = uv.RepeatLength,
                headLength = uv.HeadLength, tailLength = uv.TailLength, headRatio = uv.HeadRatio,
                tailRatio = uv.TailRatio, headU = uv.HeadU, tailU = uv.TailU
            }
            : new
            {
                version = 1, sourceKind = particles.PointSet >= 0 ? "pointSet" : particles.Field >= 0 ? "field" : "particles",
                // A Field or Point Set topology has no system: the draw's own id keeps sourceNodeId nonzero.
                sourceNodeId = particles.Field >= 0 || particles.PointSet >= 0 ? node.Id : particles.System, field = particles.Field,
                pointSet = particles.PointSet,
                points, capacity, maxAge, ribbonMode, loop, facing, up, uvMode = uv.Name, repeatLength = uv.RepeatLength,
                headLength = uv.HeadLength, tailLength = uv.TailLength, headRatio = uv.HeadRatio,
                tailRatio = uv.TailRatio, headU = uv.HeadU, tailU = uv.TailU,
                topology = new
                {
                    rule = particles.Rule, trailPoints = particles.TrailPoints, maxAge = particles.MaxAge,
                    maxSegment = particles.MaxSegment, maxParticles = particles.MaxParticles,
                    tailWidth = particles.TailWidth, tailAlpha = particles.TailAlpha,
                    minDistance = particles.MinDistance, subdivisions = particles.Subdivisions,
                    center = new[] { particles.CenterX, particles.CenterY, particles.CenterZ },
                    // Restored DAG rules (topology-ops-restore): zero for chain, trail and radial.
                    radius = particles.Radius, maxNeighbors = particles.MaxNeighbors, maxDistance = particles.MaxDistance,
                    metric = particles.Metric, falloff = particles.Falloff, aggregate = particles.Aggregate,
                    passes = particles.Passes, blendWeight = particles.BlendWeight, includeSelf = particles.IncludeSelf ? 1 : 0,
                    filterLength = particles.FilterLength, maxLength = particles.MaxLength, closed = particles.Closed ? 1 : 0,
                    // Custom rule: the rule graph (LFTP, base64); empty for the built-in rules.
                    program = particles.Program ?? ""
                }
            };
        // #409: written only for a curve other than Catmull-Rom.
        if (particles is { Curve: not 0 })
        {
            var curved = System.Text.Json.JsonSerializer.SerializeToNode(plane)!;
            curved["topology"]!["curve"] = particles.Curve;
            plane = curved;
        }
        // #479: written only for Surface Edges.
        if (particles is { Surface: { } surface })
        {
            var joined = System.Text.Json.JsonSerializer.SerializeToNode(plane)!;
            joined["topology"]!["surface"] = surface;
            plane = joined;
        }
        // #524: written only for a neighbour rule with a Group.
        if (particles is { JoinGroup: not 0 })
        {
            var grouped = System.Text.Json.JsonSerializer.SerializeToNode(plane)!;
            grouped["topology"]!["joinGroup"] = particles.JoinGroup;
            grouped["topology"]!["joinSlot"] = particles.JoinSlot;
            plane = grouped;
        }
        // #193: written only for a topology whose Constraint can break links (the strips end there).
        if (particles is { Tear: not 0 })
        {
            var torn = System.Text.Json.JsonSerializer.SerializeToNode(plane)!;
            torn["topology"]!["tear"] = particles.Tear;
            plane = torn;
        }
        // A Ribbon with a Render Graph (Direct Draw's Ribbon card): each list or history point is evaluated as a
        // particle (position, size = width, color); the Draw Matrix (BindDrawMatrices) is its context.
        string? renderGraph = null;
        IrHead? renderGraphResults = null;
        Guid[]? drawMatrixRowNodeIds = null;
        // The Ribbon renderer's own Draw Matrix (BindDrawMatrices), when connected: the Render Graph context of a
        // list / history ribbon; on a particle or Field topology it applies on top of the producer's (#92).
        var drawRows = CpuEmitterMatrixLowering.RowIds(node.Id, "draw");
        var hasDrawMatrix = nodes.ContainsKey(drawRows[0]);
        // A plain list / history Ribbon renderer with a connected Draw Matrix gets the default Render Graph, whose
        // world-space point position is the Draw Matrix x the point: the matrix places the ribbon.
        // #127: a ribbon of CPU particles, a Field or a Point Set evaluates its Render Graph per strip point (Position,
        // Size = (width, width), Color of the point in effect world; Width, Color and Normal replace it).
        // #155: every card holds a Render Graph; a list / history ribbon whose graph is the default pass-through and has
        // no Draw Matrix draws its points as they are (no Render Graph to evaluate), as a plain point-list ribbon did.
        var customGraph = node.ChildGraph is { } own && !IsDefaultRenderGraph(node.Kind, own);
        if (particles is null && (customGraph || hasDrawMatrix) || particles is { Gpu: false })
        {
            var compiled = RenderGraphCompilation.Compile(
                node.ChildGraph is null ? node with { ChildGraph = DefaultRenderGraph(node) } : node, resources);
            renderGraph = Convert.ToBase64String(compiled.Binary);
            renderGraphResults = compiled.Results;
            // #494: the slots are places in the card's own particle, so no other points have them.
            if (compiled.Inputs.Any(input => input.Source == RenderGraphInputSource.ParticleCustom) &&
                (particles is null || particles.System == Guid.Empty || particles.System != RibbonRendererSchema.Owner(node)))
                throw new InvalidDataException($"The Render Graph of ribbon renderer '{node.Name}' reads custom attributes, but the ribbon does not join the " +
                    "particles of the CPU Particle that the card is in. Put the Ribbon card into the CPU Particle whose particles it joins.");
        }
        if ((renderGraph is not null || particles is not null) && hasDrawMatrix) drawMatrixRowNodeIds = drawRows;
        // #92: a particle topology is built in effect world: the producer CPU system's Draw Matrix rows (bound by
        // CpuParticleCompilation when its Draw Matrix is connected; identity otherwise) place its particles first.
        // #286: one Draw Matrix per point, the drawer's. A Direct Draw's card applies only its own Draw Matrix, so the
        // producer's simulation positions reach it without the producer's Draw Matrix (no double transform).
        Guid[]? sourceDrawMatrixRowNodeIds = null;
        if (particles is { Field: < 0, Gpu: false } && !RibbonRendererSchema.IsDirect(node))
        {
            var rows = CpuEmitterMatrixLowering.RowIds(particles.System, "draw");
            if (nodes.ContainsKey(rows[0])) sourceDrawMatrixRowNodeIds = rows;
        }
        return new { nodeId = node.Id, kind = "ribbon", assetPath = path,
            proceduralMaterial = proceduralMaterial is { } pixels && nodes.TryGetValue(pixels, out var pixelNode)
                ? ParticleMaterialRenderCompilation.RibbonMaterial(node, pixelNode) : proceduralMaterial,
            inputs, ribbon = plane, materials, textures,
            renderGraph, drawMatrixRowNodeIds, sourceDrawMatrixRowNodeIds,
            target = RenderTargets.Resolve(node), bounds = RendererBounds.Resolve(node, gpu: false),
            // #285 why the ribbon depends on the camera: its Render Graph's view inputs, and Camera facing.
            viewDependent = (uint)ViewDependenceRules.Of(renderGraphResults,
                ribbonCameraFacing: !crossRibbon && cameraFacing) };
    }

    /// <summary>
    /// A Ribbon renderer's Draw Matrix becomes four FloatX4 row values (as for CPU particles) that engines read
    /// for its Render Graph context. Run after Direct Draw lowering, before the render scope is compiled.
    /// </summary>
    public static GraphSnapshot BindDrawMatrices(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes.Where(item => IsNode(item.Kind)).ToArray())
            graph = BindLook(CpuEmitterMatrixLowering.Bind(graph, node, "draw").Graph, node);
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.ChildGraph is { } child && !RenderGraphSchema.IsRenderer(node.Kind)
                ? node with { ChildGraph = BindDrawMatrices(child) } : node).ToArray()
        };
    }

    // #562: a wire to Width or Tint of a ribbon of GPU particles ends at a node that the engines read in every frame, as they read the rows
    // of a matrix; the other pin gets a node with the card's own number. A CPU ribbon reads the source of the wire itself.
    private static GraphSnapshot BindLook(GraphSnapshot graph, GraphNodeSnapshot node)
    {
        var wires = graph.Connections.Where(edge => edge.TargetNodeId == node.Id && edge.TargetPortId is ("width" or "tint")).ToArray();
        if (wires.Length == 0 || !IsGpuTopology(node)) return graph;
        var definition = RenderNodeSchema.Effective(GraphNodeDefinition.All.Single(item => item.Kind == node.Kind), node.Parameters);
        var ids = CpuEmitterMatrixLowering.LookIds(node.Id);
        return graph with
        {
            Nodes = [.. graph.Nodes, CpuEmitterMatrixLowering.Node("Float", ids[0], ("value", "float", Parameter(node, "width", definition))),
                CpuEmitterMatrixLowering.Node("FloatX4", ids[1], ("value", "vector4", Parameter(node, "tint", definition)))],
            Connections = [.. graph.Connections.Except(wires), .. wires.Select(edge => edge with { TargetNodeId = ids[edge.TargetPortId == "width" ? 0 : 1], TargetPortId = null })]
        };
    }

    /// <summary>W6-2: a Ribbon renderer of GPU particles. It is drawn by the GPU program, not the render configuration.</summary>
    public static bool IsGpuTopology(GraphNodeSnapshot node) =>
        IsNode(node.Kind) && TopologyLayer.ParticleRoute.Decode(node) is { Gpu: true };

    /// <summary>#127: the default Render Graph of a ribbon without one, with node ids derived from the ribbon so
    /// the package stays byte-identical between compiles.</summary>
    public static GraphSnapshot DefaultRenderGraph(GraphNodeSnapshot node)
    {
        var graph = RenderGraphSchema.CreateDefault(node.Kind);
        var ids = graph.Nodes.Select((item, index) => (item.Id, Id: new Guid(System.Security.Cryptography.SHA256.HashData(
            System.Text.Encoding.UTF8.GetBytes($"LiberaFx.ribbon-render-graph.v1:{node.Id:D}:{index}")).AsSpan(0, 16), true)))
            .ToDictionary(item => item.Item1, item => item.Id);
        return graph with
        {
            Nodes = [.. graph.Nodes.Select(item => item with { Id = ids[item.Id] })],
            Connections = [.. graph.Connections.Select(edge => edge with { SourceNodeId = ids[edge.SourceNodeId], TargetNodeId = ids[edge.TargetNodeId] })]
        };
    }

    /// <summary>#127: true when a ribbon's Render Graph wires each output to its default (what GPU ribbons draw).</summary>
    public static bool IsDefaultRenderGraph(GraphNodeKind kind, GraphSnapshot graph)
    {
        var contract = GraphNodeDefinition.All.Single(item => item.Kind == kind).RenderGraph!;
        var output = graph.Nodes.SingleOrDefault(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        if (output is null) return false;
        var byId = graph.Nodes.ToDictionary(node => node.Id);
        foreach (var slot in contract.Outputs)
        {
            var edge = graph.Connections.SingleOrDefault(item => item.TargetNodeId == output.Id && item.TargetPortId == slot.Id);
            if (edge is null) continue;
            if (slot.Default.Particle is not { } attribute || edge.SourcePortId != attribute ||
                byId[edge.SourceNodeId].Kind.Value != RenderGraphSchema.ParticleKind) return false;
        }
        return true;
    }

    /// <summary>
    /// #128: a Render Graph other than the default runs on the GPU per built point (GpuTopologyRender); the default one is a
    /// pass-through and is not evaluated (null).
    /// </summary>
    public static Services.Gpu.GpuRenderProgram? CompileGpuRenderGraph(GraphNodeSnapshot node, GpuRibbonValues? values = null) =>
        node.ChildGraph is { } child && !IsDefaultRenderGraph(node.Kind, child) ? Services.Gpu.GpuRenderGraph.CompileRibbon(node, values) : null;

    /// <summary>
    /// The GPU program's copy of a Ribbon renderer of its particles (W6-2). The GPU builds the strips; with nothing on the
    /// Material pin it draws them with its fixed shader (white, blended as alpha), otherwise as a surface
    /// with the pin's material (GpuProgramDelivery.WithRibbonMaterial, #181).
    /// </summary>
    public static Services.Gpu.GpuTopologyDraw CreateGpuTopologyDraw(GraphNodeSnapshot node, ILookup<Guid, GraphConnectionSnapshot> connections,
        IRenderResourceBindingContext? resources, double sizeScale, Services.Gpu.GpuRenderProgram? renderGraph)
    {
        var route = TopologyLayer.ParticleRoute.Decode(node) is { Gpu: true } decoded ? decoded
            : throw new InvalidDataException("Expected a Ribbon renderer of GPU particles.");
        var definition = RenderNodeSchema.Effective(GraphNodeDefinition.All.Single(item => item.Kind == node.Kind), node.Parameters);
        var width = Number(Parameter(node, "width", definition), "width");
        var tint = Vector(Parameter(node, "tint", definition), 4, "tint");
        var uv = ReadUv(node, definition);
        if (width < 0 || !double.IsFinite(sizeScale) || sizeScale <= 0)
            throw new InvalidDataException($"Ribbon renderer '{node.Name}' needs a width of 0 or more.");
        // On the GPU card only: a Direct Ribbon Renderer (the CPU card) follows the camera's exposure, as its CPU strips do.
        var exposure = node.Kind == RibbonRendererSchema.GpuKind
            ? Number(Parameter(node, "exposureCompensation", definition), "exposureCompensation") : 0;
        if (exposure is < 0 or > 1)
            throw new InvalidDataException($"Ribbon renderer '{node.Name}' needs an exposure compensation of 0 to 1.");
        var crossRibbon = Parameter(node, "crossRibbon", definition).GetBoolean();
        var cameraFacing = !crossRibbon && Parameter(node, "cameraFacing", definition).GetBoolean();
        // #285 why the ribbon depends on the camera: its Render Graph's view inputs (the default graph reads none), and
        // Camera facing (the strip shader turns it to each camera).
        var viewBits = (uint)ViewDependenceRules.Of(renderGraph is null ? [] : RenderGraphCompilation.Lower(node).Inputs,
            ribbonCameraFacing: cameraFacing);
        return new(node.Id, route.Rule, route.TrailPoints, route.MaxAge, route.MaxSegment, route.TailWidth, route.TailAlpha,
            route.MinDistance, route.Subdivisions, [route.CenterX, route.CenterY, route.CenterZ],
            width, tint, cameraFacing, crossRibbon,
            Vector(Parameter(node, "up", definition), 3, "up"), uv.Mode, uv.GpuParams,
            sizeScale)
        {
            Surface = route.Surface,
            Radius = route.Radius, MaxNeighbors = route.MaxNeighbors, MaxDistance = route.MaxDistance, Metric = route.Metric,
            Falloff = route.Falloff, Aggregate = route.Aggregate,
            Passes = route.Passes,
            BlendWeight = route.BlendWeight, IncludeSelf = route.IncludeSelf, FilterLength = route.FilterLength,
            JoinGroup = route.JoinGroup, JoinAttribute = route.JoinAttribute,
            MaxLength = route.MaxLength, Curve = route.Curve,
            Custom = route.GpuProgram,
            Loop = Parameter(node, "loop", definition).GetBoolean(),
            ExposureCompensation = exposure,
            Target = RenderTargets.Resolve(node),
            Bounds = RendererBounds.Resolve(node, gpu: true),
            RenderGraph = renderGraph,
            ViewDependent = viewBits,
            // #92: the Ribbon renderer's own Draw Matrix (BindDrawMatrices made its rows when connected) on top.
            DrawMatrixRowNodeIds = connections[CpuEmitterMatrixLowering.RowIds(node.Id, "draw")[0]].Any()
                ? CpuEmitterMatrixLowering.RowIds(node.Id, "draw") : null,
            LookNodeIds = CpuEmitterMatrixLowering.LookIds(node.Id) is var look && look.Any(id => connections[id].Any()) ? look : null,
            // #286: a Direct Draw's card is built with its own Draw Matrix only (identity unconnected), not on top of the
            // system's.
            Direct = RibbonRendererSchema.IsDirect(node)
        };
    }
}
