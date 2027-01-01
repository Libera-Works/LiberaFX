using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Models.Project;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Assets;

/// <summary>Builds a graph card by card, for tests that need one of their own.</summary>
internal sealed class GraphBuilder
{
    private readonly List<GraphNodeSnapshot> _nodes = [];
    private readonly List<GraphConnectionSnapshot> _edges = [];
    public GraphSnapshot Graph => new(SnapshotLayout.Arrange(_nodes, _edges), [.. _edges]);
    public Guid Add(string kind, string name, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(item =>
            item.Kind.Value == kind || (item.TypeName == kind && item.Namespace == "LiberaFx"));
        var id = Guid.NewGuid(); var index = _nodes.Count;
        _nodes.Add(RenderGraphSchema.WithDefault(new(id, definition.Kind, name, index % 4 * 300, index / 4 * 210,
            definition.PortType, definition.PortCategory, Parameters: values.Select(value =>
                new NodeParameterSnapshot(value.Id, value.Type, value.Value is JsonElement element
                    ? element.Clone() : JsonSerializer.SerializeToElement(value.Value))).ToArray())));
        return id;
    }
    // #192: Emit from Shape with a shape of its own, called shapeName (ShapePlacing.Emit). The place is its "position" output.
    public Guid Emit(string name, string shapeName, string shape, double[] half, double[]? offset = null, bool follow = false, bool standing = false) =>
        Add(EmitShapes.NodeKind, name, ShapePlacing.Emit(shapeName, shape, half, offset, follow, standing));
    // A random place in the ball of radius 1, as a direction; output "value". The Sample Index is typed so that the samples,
    // whose node ids are new each time, compile the same.
    public Guid RandomInBall(string name) => Add("RandomInSphere", name, ("sampleIndex", "float", 21d));
    // In a stage: the point where the emitter places it, turned and scaled with the owner; output "value".
    public Guid AtEmitter(Guid point, string? port = null)
    {
        var placed = Add("TransformPoint", "Place with the emitter");
        Wire(point, placed, "point", port);
        Wire(Add("CpuParticleEmitterInput", "Emitter input"), placed, "matrix", "matrix");
        return placed;
    }
    // A Procedural Texture, Material or Model with the graph of a recipe.
    public Guid AddProcedural(string kind, string name, ProceduralRecipe recipe)
    {
        var id = Add(kind, name);
        _nodes[^1] = ProceduralGraph.WithRecipe(_nodes[^1] with { ChildGraph = null }, recipe, ownStages: false);
        return id;
    }
    // #170: a standard module with its settings as Group instance values.
    public LiberaFx.Services.Assets.StandardModuleInstance Module(Guid moduleId, string? name, params (string Setting, object Value)[] settings)
    {
        return Place(LiberaFx.Services.Assets.StandardModuleInstance.Create(moduleId, Guid.NewGuid(), name, 0, 0, settings));
    }
    public LiberaFx.Services.Assets.StandardModuleInstance Place(LiberaFx.Services.Assets.StandardModuleInstance module)
    {
        _nodes.Add(module.Node);
        return module;
    }
    public Guid AddChild(string kind, string name, GraphSnapshot child,
        params (string Id, string Type, object Value)[] values)
    {
        var id = Add(kind, name, values); _nodes[^1] = _nodes[^1] with { ChildGraph = child }; return id;
    }
    public (Guid Node, GraphSnapshot Graph) AddGroup(LiberaFx.Services.Assets.GroupAsset asset)
    {
        var idMap = asset.Graph.Nodes.ToDictionary(node => node.Id, _ => Guid.NewGuid());
        var remapped = asset.Graph with
        {
            Nodes = asset.Graph.Nodes.Select(node => node with { Id = idMap[node.Id] }).ToArray(),
            Connections = asset.Graph.Connections.Select(edge => edge with
            {
                SourceNodeId = idMap[edge.SourceNodeId],
                TargetNodeId = idMap[edge.TargetNodeId]
            }).ToArray()
        };
        var id = Add("GraphGroup", asset.Name);
        _nodes[^1] = _nodes[^1] with
        {
            ChildGraph = remapped,
            GroupAsset = new GroupAssetReference(asset.Id, asset.Revision, false)
        };
        return (id, remapped);
    }
    public Guid AddCurve(string name, FCurveSnapshot curve)
    {
        var id = Add("FloatFCurve", name);
        _nodes[^1] = _nodes[^1] with { Curve = curve };
        return id;
    }
    public void Add(GraphSnapshot cards)
    {
        _nodes.AddRange(cards.Nodes);
        _edges.AddRange(cards.Connections);
    }
    public GraphNodeSnapshot Node(Guid id) => _nodes.Single(item => item.Id == id);
    public void Replace(Guid id, GraphNodeSnapshot node) => _nodes[_nodes.FindIndex(item => item.Id == id)] = node;
    public void SetParameter(Guid node, string id, string type, object value)
    {
        var index = _nodes.FindIndex(item => item.Id == node);
        var parameters = (_nodes[index].Parameters ?? []).Where(item => item.Id != id).ToList();
        parameters.Add(new(id, type, JsonSerializer.SerializeToElement(value)));
        _nodes[index] = _nodes[index] with { Parameters = parameters };
    }
    public void Wire(Guid source, Guid target, string? input, string? output = null) =>
        _edges.Add(new(source, target, input, output));
    // #155: a Direct Draw whose Direct Ribbon Renderer card has these values (its ◆ topology, texture, width...).
    public Guid DirectRibbon(string name, params (string Id, string Type, object Value)[] values)
    {
        var card = new GraphBuilder();
        card.Add(RibbonRendererSchema.CpuKindName, "Direct Ribbon Renderer", values);
        return AddChild(DirectDrawSchema.KindName, name, WithRendererInputs(card.Graph));
    }
    // The material of the Ribbon card that DirectRibbon made.
    public void WireRibbon(Guid material, Guid draw)
    {
        var child = Node(draw).ChildGraph!;
        Wire(material, draw, RendererInputs.OuterPin(child, child.Nodes.Single(node => RibbonRendererSchema.Is(node.Kind)).Id, RendererInputs.MaterialPort)!, "value");
    }
    // #181: every renderer card gets its Material (and Model) input nodes, shown as its container's pins.
    public static GraphSnapshot WithRendererInputs(GraphSnapshot graph)
    {
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        foreach (var card in graph.Nodes.Where(node => RendererInputs.IsCard(node.Kind)))
        {
            var missing = RendererInputs.Missing(graph, card).Select(port => port.Id).ToHashSet(StringComparer.Ordinal);
            var (inputs, wires) = RendererInputs.Create(card);
            foreach (var wire in wires.Where(wire => missing.Contains(wire.TargetPortId!)))
            {
                nodes.Add(inputs.Single(input => input.Id == wire.SourceNodeId));
                edges.Add(wire);
            }
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }
    // #181: wires a material (or model) to a GPU renderer's own pin on the GPU Particle (its first renderer by default).
    public void WireGpu(Guid source, Guid gpu, string port = RendererInputs.MaterialPort, string? flowId = null)
    {
        var index = _nodes.FindIndex(node => node.Id == gpu);
        var (synchronized, pin) = GpuRenderGraph.RendererPin(_nodes[index], port, flowId);
        _nodes[index] = synchronized;
        Wire(source, gpu, pin, "value");
    }
    public void Comment(string text) => Add("Comment", "Sample guide",
        ("text", "string", text), ("width", "float", 680d), ("height", "float", 220d));

    public (Guid Node, Guid? PositionInput) System(bool fountain, int burst, double rate, double life,
        double[] color, bool launch = false, bool externalPosition = false, string? pointSet = null,
        string? name = null, string? worldFieldRead = null, double size = .14, string pointSetDomain = "surface", double pointSetDuration = 1,
        bool colorFromPointSet = false, double rise = 5, double spread = .7, double spreadUp = 0, double outward = 3, double fall = -1.5)
    {
        var spawn = new GraphBuilder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        Guid? positionInput = externalPosition ? spawn.Add("CpuParticleInputVector3", "Emission centre") : null;
        var spawnOut = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, spawnOut, "signal", "then");
        if (positionInput is { } center) spawn.Wire(center, spawnOut, "position");
        // A Point Set: a place on the surface (by area), its position moved by the emitter, its normal for the direction.
        var attributes = Guid.Empty;
        if (pointSet is not null)
        {
            var sample = spawn.Add("PointSetSample", pointSetDomain == "vertex" ? "Pick a point" : "Place on the surface",
                ("pointSet", "string", pointSet), ("domain", "string", pointSetDomain), ("duration", "float", pointSetDuration));
            attributes = spawn.Add("PointSetRead", "Surface attributes");
            spawn.Wire(sample, attributes, "location", "location");
            var emitterIn = spawn.Add("CpuParticleEmitterInput", "Emitter input");
            var transformPoint = spawn.Add("TransformPoint", "Move with the emitter");
            spawn.Wire(attributes, transformPoint, "point", "Position");
            spawn.Wire(emitterIn, transformPoint, "matrix", "matrix");
            spawn.Wire(transformPoint, spawnOut, "position", "value");
        }
        else if (positionInput is null)
        {
            // #148: start at the emitter, as the default Spawn graph does, so the effect follows its owner.
            var emitterIn = spawn.Add("CpuParticleEmitterInput", "Emitter input");
            var decompose = spawn.Add("DecomposeTransform", "Emitter position");
            spawn.Wire(emitterIn, decompose, "matrix", "matrix");
            spawn.Wire(decompose, spawnOut, "position", "position");
        }
        // Around a Point Set the direction is its Normal.
        var random = fountain || pointSet is null ? spawn.RandomInBall("Deterministic random direction") : Guid.Empty;
        Guid direction;
        if (fountain)
        {
            var horizontal = spawn.Add("MultiplyVector3", "Spread", ("b", "vector3",
                launch ? new double[] { 0, 0, 0 } : new double[] { spread, spreadUp, spread }));
            spawn.Wire(random, horizontal, "a", "value");
            direction = spawn.Add("AddVector3", "Upward velocity", ("b", "vector3",
                new double[] { 0, launch ? 6 : rise, 0 }));
            spawn.Wire(horizontal, direction, "a");
        }
        else
        {
            var normalized = spawn.Add("NormalizeVector3", "Sphere direction");
            spawn.Wire(pointSet is not null ? attributes : random, normalized, "a", pointSet is not null ? "Normal" : "value");
            direction = spawn.Add("MultiplyVector3", "Outward speed", ("b", "vector3", new[] { outward, outward, outward }));
            spawn.Wire(normalized, direction, "a", "value");
        }
        spawn.Wire(direction, spawnOut, "velocity");
        var lifetime = spawn.Add("Float", "Particle lifetime", ("value", "float", life));
        spawn.Wire(lifetime, spawnOut, "life");
        var diameter = spawn.Add("FloatX2", "Glow diameter", ("value", "vector2", new double[] { size, size }));
        spawn.Wire(diameter, spawnOut, "size");
        // #106: the point's colour (Point Attributes wrote it) instead of a fixed tint.
        if (colorFromPointSet && pointSet is not null) spawn.Wire(attributes, spawnOut, "color", "Color");
        else
        {
            var tint = spawn.Add("Color", "Initial tint", ("value", "color", color));
            spawn.Wire(tint, spawnOut, "color");
        }

        var update = new GraphBuilder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var attrsIn = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var motion = update.Add("CpuParticleIntegrateMotion", "Velocity + gravity", ("acceleration", "vector3",
            new double[] { 0, launch ? -3 : fountain ? -9.81 : fall, 0 }));
        update.Wire(attrsIn, motion, "position", "position");
        update.Wire(attrsIn, motion, "velocity", "velocity");
        update.Wire(attrsIn, motion, "delta", "stepDelta");
        LiberaFx.Services.Assets.CpuParticleModuleLibrary.TryCreate(
            LiberaFx.Services.Assets.CpuParticleModuleLibrary.NormalizeAgeId, out var normalizeAgeAsset);
        var (normAgeId, normGraph) = update.AddGroup(normalizeAgeAsset);
        var ageInPort = GroupBoundarySchema.InputPortId(
            normGraph.Nodes.Single(n => n.Kind.Value == "GroupInputFloat" && n.Name == "Age").Id);
        var lifeInPort = GroupBoundarySchema.InputPortId(
            normGraph.Nodes.Single(n => n.Kind.Value == "GroupInputFloat" && n.Name == "Life").Id);
        var normOutPort = GroupBoundarySchema.OutputPortId(
            normGraph.Nodes.Single(n => n.Kind.Value == "GroupOutputFloat").Id);
        update.Wire(attrsIn, normAgeId, ageInPort, "age");
        update.Wire(attrsIn, normAgeId, lifeInPort, "life");

        var fadeCurveId = update.AddCurve("Fade out curve", new FCurveSnapshot([
            new FCurveKey(Guid.NewGuid(), 0.0, 1.0, 0.0, 0.0, CurveInterpolation.Linear),
            new FCurveKey(Guid.NewGuid(), 1.0, 0.0, 0.0, 0.0, CurveInterpolation.Linear)
        ]));
        update.Wire(normAgeId, fadeCurveId, "time", normOutPort);
        var rgba = update.Add("ComposeVector4", "Tint and opacity", ("r", "float", color[0]),
            ("g", "float", color[1]), ("b", "float", color[2]));
        if (colorFromPointSet && pointSet is not null)
        {
            // Keep the colour the particle was born with; only the opacity fades.
            var own = update.Add("ColorToVector4", "Own colour");
            var lanes = update.Add("BreakVector4", "Own colour lanes");
            update.Wire(attrsIn, own, "a", "color");
            update.Wire(own, lanes, "a");
            update.Wire(lanes, rgba, "r", "x");
            update.Wire(lanes, rgba, "g", "y");
            update.Wire(lanes, rgba, "b", "z");
        }
        if (worldFieldRead is { } fieldName)
        {
            // World Field (#82): brighter while near the stream's particle ribbon.
            var field = update.Add("CpuParticleWorldField", "Near the stream", ("field", "string", fieldName));
            var glow = update.Add("Add", "Base glow + ribbon influence", ("b", "float", .12d));
            update.Wire(field, glow, "a", "influence");
            var opacity = update.Add("Multiply", "Fade × glow");
            update.Wire(fadeCurveId, opacity, "a");
            update.Wire(glow, opacity, "b");
            update.Wire(opacity, rgba, "a");
        }
        else update.Wire(fadeCurveId, rgba, "a");
        var asColor = update.Add("Vector4ToColor", "Particle color"); update.Wire(rgba, asColor, "a", "value");
        var attrsOut = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, attrsOut, "signal", "then");
        update.Wire(motion, attrsOut, "position", "position");
        update.Wire(motion, attrsOut, "velocity", "velocity");
        update.Wire(asColor, attrsOut, "color");

        var particle = new GraphBuilder();
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var inputMat = particle.Add("CpuParticleInputMaterial", "Material");
        var drawId = particle.Add("CpuParticleSpriteDraw", "Procedural glow");
        particle.Wire(inputMat, drawId, "material", "value");
        var cpuNode = AddChild("CpuParticle", name ?? (fountain ? "Fountain" : "Radial burst"), particle.Graph,
            ("capacity", "int", 4096), ("burst", "int", burst), ("rate", "float", rate));
        var procTex = Add("ProceduralTexture", "Glow texture");
        var procMat = Add("ProceduralMaterial", "Glow material", ("blend", "string", "additive"));
        Wire(procTex, procMat, "texture0", "value");
        Wire(procMat, cpuNode, CpuParticleSchema.PortId(inputMat), "value");
        return (cpuNode, positionInput);
    }
}
