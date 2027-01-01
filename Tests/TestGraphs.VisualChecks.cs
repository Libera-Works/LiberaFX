using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Sprite;
using LiberaFx.Services.Assets;


internal static partial class TestGraphs
{
    /// <summary>The decal's and the marker's turn about Y (degrees) in <see cref="DecalSoftVisualCheck"/>.</summary>
    public const double VisualCheckTurn = 30;
    public const string VisualCheckSoftName = "Soft sprite", VisualCheckHardName = "Hard sprite";
    /// <summary>#219 the built-in sprite material's twins and its camera-fade sprite (effect z = +6).</summary>
    public const string VisualCheckBuiltInSoftName = "Built-in soft sprite", VisualCheckBuiltInHardName = "Built-in hard sprite",
        VisualCheckBuiltInFadeName = "Built-in camera fade sprite";
    /// <summary>#219 the built-in camera-fade sprite's fade length (m, start 0).</summary>
    public const double VisualCheckCameraFadeLength = 20;
    /// <summary>#223 the HDR ribbon ring and the gray one (Direct Ribbons with the built-in ribbon material).</summary>
    public const string VisualCheckHdrRibbonName = "HDR ribbon", VisualCheckGrayRibbonName = "Gray ribbon";
    /// <summary>#223 the rings' centres: effect (∓1.5, <see cref="VisualCheckRibbonHeight"/>, <see cref="VisualCheckRibbonZ"/>), radius 1 m.</summary>
    public const double VisualCheckRibbonZ = 10, VisualCheckRibbonHeight = .5, VisualCheckRibbonWidth = .3;
    /// <summary>#223 the rings' Tint: brighter than white, and an ordinary gray.</summary>
    public static readonly double[] VisualCheckHdrTint = [4, 2, 1, 1], VisualCheckGrayTint = [.5, .5, .5, 1];

    /// <summary>
    /// #175 box 7 visual check (test fixture, not a bundled sample). Engine tests put it on a ground plane (y = 0) and
    /// capture two views:
    /// <list type="bullet">
    /// <item>Top-down: a Direct Decal Renderer (box 2 × 0.5 × 0.5 m, default material) at (−2.5, 0, 0) and a Direct
    /// Draw of a flat procedural Box of the same width and length at (+2.5, 0.03, 0), both turned 30° about Y by their
    /// Draw Matrix. The decal's footprint must lie along the box's: a flipped axis or a wrong turn shows as a different
    /// angle, a missing default material as no footprint.</item>
    /// <item>Side view: two sprites 2 m across, centred 0.4 m above the ground so they cut it, at z = −6 (outside the top-down view) and x = −1.5 (Depth Fade
    /// 0.6 m: soft) and x = +1.5 (Depth Fade 0.0001 m: hard), same texture. Near the ground the soft one is fainter
    /// than the hard one; 0.8 m up they match.</item>
    /// <item>#219 the same with the built-in sprite material (no Material connected) at z = +6, viewed from the other
    /// side: x = −1.5 with Soft distance 0.6 m, x = +1.5 with both fades off, and x = +4.5 with Camera fade start 0 and
    /// length 20 m (about 8 m from the camera: some 0.4 of the hard one's lift everywhere).</item>
    /// <item>#223 top-down at z = +10: two flat Direct Ribbon rings, Tint (4, 2, 1) and (0.5, 0.5, 0.5), with the
    /// built-in ribbon material. The first is 8, 4 and 2 times the second: HDR ribbon colours are not clamped.</item>
    /// <item>#226 the sort row (<see cref="VisualCheckSortRow"/>) at y = 20, seen from +z: sorted pairs show blue over
    /// red, unsorted ones red over blue, with every sort method on the CPU and the GPU.</item>
    /// <item>#470 still water at x = −40 with a white sprite before it, 15 cm deep in it and behind it, seen level from −z; and
    /// one more white sprite at x = −30, for a camera that sees no water.</item>
    /// </list>
    /// </summary>
    public static GraphSnapshot DecalSoftVisualCheck()
    {
        var root = new GraphBuilder();
        var turn = new[] { 0, VisualCheckTurn, 0 };
        // The decal: red tint (engines that cannot tint still show the default material).
        var decalChild = DirectDrawSchema.CreateDecalChild(out var card, out _);
        var render = decalChild.Nodes.Single(node => node.Id == card).ChildGraph!;
        var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var sizeDefinition = GraphNodeDefinition.All.Single(item => item.Kind.Value == "FloatX3");
        var sizeNode = new GraphNodeSnapshot(Guid.NewGuid(), sizeDefinition.Kind, "Decal size", 600, 300,
            sizeDefinition.PortType, sizeDefinition.PortCategory,
            Parameters: [new("value", "vector3", System.Text.Json.JsonSerializer.SerializeToElement(new[] { 2, .5, .5 }))]);
        render = render with
        {
            Nodes = [.. render.Nodes, sizeNode],
            Connections = [.. render.Connections.Where(edge => !(edge.TargetNodeId == output.Id && edge.TargetPortId == "size")),
                new(sizeNode.Id, output.Id, "size")]
        };
        decalChild = decalChild with { Nodes = decalChild.Nodes.Select(node => node.Id == card ? node with { ChildGraph = render } : node).ToArray() };
        var decal = root.AddChild(DirectDrawSchema.KindName, "Decal", decalChild);
        root.Replace(decal, DirectDrawAuthoring.WithFade(root.Node(decal), 1e6, [1, .1, .1]));
        root.Wire(root.Add("Transform", "Decal placement", ("position", "vector3", new[] { -2.5, 0, 0 }), ("rotation", "vector3", turn)),
            decal, "drawMatrix", "value");
        // The marker: a flat box of the same footprint, drawn as a model.
        AddDirectModel(root, "Marker", new ProceduralRecipe { Shape = 15, Size = [2, .05f, .5f], SegmentsU = 1, SegmentsV = 1 }, [.1, 1, .1],
            root.Add("Transform", "Marker placement", ("position", "vector3", new[] { 2.5, .03, 0 }), ("rotation", "vector3", turn)));
        // The twin sprites.
        var texture = root.Add("ProceduralTexture", "Sprite texture");
        AddStillSprite(root, VisualCheckSoftName, [-1.5, .4, -6], 2, texture, SoftSmokeMaterial);
        AddStillSprite(root, VisualCheckHardName, [1.5, .4, -6], 2, texture, SoftSmokeMaterial with
        {
            Operations = SoftSmokeMaterial.Operations.Select(operation => operation.Kind == ProceduralResourceSchema.DepthFadeKind
                ? operation with { Values = [.0001f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] } : operation).ToArray()
        });
        // #219 the built-in sprite material's settings.
        AddStillSprite(root, VisualCheckBuiltInSoftName, [-1.5, .4, 6], 2, null, null, (SpriteSoftParticles.DistanceId, .6));
        AddStillSprite(root, VisualCheckBuiltInHardName, [1.5, .4, 6], 2, null, null);
        AddStillSprite(root, VisualCheckBuiltInFadeName, [4.5, .4, 6], 2, null, null,
            (SpriteSoftParticles.FadeStartId, 0), (SpriteSoftParticles.FadeLengthId, VisualCheckCameraFadeLength));
        AddSortRow(root);
        AddWaterSprites(root);
        // Root GPU particles (the #226 sort row) play only in a package that is not destroyed when idle.
        return AddStillWater(AddHdrRibbonRings(root)) with { AutoDestroyWhenIdle = false };
    }

    // #223 two rings (radius 1 m, 0.3 m wide, lying flat: fixed up = Y, so no camera dependence; no material) at
    // effect z = +10, 0.5 m up: x = −1.5 with
    // Tint (4, 2, 1) and x = +1.5 with Tint (0.5, 0.5, 0.5). Seen from above, the first must be 8, 4 and 2 times the
    // second in red, green and blue: a ribbon colour brighter than white reaches the screen unclamped.
    private static GraphSnapshot AddHdrRibbonRings(GraphBuilder root)
    {
        const string set = "Ribbon ring", ring = "Ribbon ring";
        foreach (var (name, x, tint) in new[]
                 {
                     (VisualCheckHdrRibbonName, -1.5, VisualCheckHdrTint), (VisualCheckGrayRibbonName, 1.5, VisualCheckGrayTint)
                 })
        {
            var draw = root.DirectRibbon(name, (TopologyLayer.DrawParameter, "string", ring),
                ("width", "float", VisualCheckRibbonWidth), ("tint", "vector4", tint), ("cameraFacing", "bool", false));
            root.Wire(root.Add("Transform", name + " placement",
                ("position", "vector3", new[] { x, VisualCheckRibbonHeight, VisualCheckRibbonZ })), draw, "drawMatrix", "value");
        }
        var attributes = new GraphBuilder();
        var disk = attributes.AddProcedural("ProceduralModel", "Disk", new ProceduralRecipe { Shape = 6, Size = [2, 1, 2], SegmentsU = 96, SegmentsV = 1 });
        var sort = attributes.Add(PointSetTable.SortKind, "Around Y, a strip a ring", ("sortBy", "string", "angle"), ("axis", "string", "y"),
            ("strips", "string", "attribute"), ("stripAttribute", "string", "UV0"), ("stripLane", "string", "y"), ("stripStep", "float", .5d));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", set));
        attributes.Wire(disk, sort, "value", "value");
        attributes.Wire(sort, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        var topology = new GraphBuilder();
        var source = topology.Add("TopologySource", set, (TopologyLayer.SourceParameter, "string", set));
        var rule = topology.Add(TopologyLayer.PointOrderKind.Value, "In the set's order, closed", ("closed", "bool", true));
        var output2 = topology.Add("TopologyOutput", ring, (TopologyLayer.OutputParameter, "string", ring));
        topology.Wire(source, rule, TopologyLayer.DrawPort);
        topology.Wire(rule, output2, TopologyLayer.DrawPort);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() };
    }

    // #470 (docs/design/visual-checks.md): a box of one metre, x from -40.5 to -39.5 and z from 0 to 1, half full; nothing pours in.
    private static GraphSnapshot AddStillWater(GraphSnapshot graph)
    {
        var settings = Fluid3DPresets.Create(Fluid3DModel.Water, 32) with { InitialWaterLevel = .5f, SourceEnabled = false };
        var fields = new GraphBuilder();
        var water = fields.Add("Fluid3D", "Still water", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(new GpuEditorState { Fluid3D = settings }, GpuParticleEditorService.Json)));
        fields.Wire(fields.Add("Transform", "Water placement", ("position", "vector3", new[] { -40.5, 0, 0 })), water, "drawMatrix", "value");
        graph = GraphLayers.EnsureLocalField(graph, out var layer);
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = fields.Graph } : node).ToArray() };
    }

    // White sprites before the water, 15 cm deep in it, behind it and far from it.
    private static void AddWaterSprites(GraphBuilder root)
    {
        AddStillSprite(root, "Before the water", [-40.25, .25, -.1], .16, null, null);
        AddStillSprite(root, "In the water", [-40, .25, .15], .16, null, null);
        AddStillSprite(root, "Behind the water", [-39.75, .25, 1.2], .16, null, null);
        AddStillSprite(root, "Far from the water", [-30, .25, 1], .16, null, null);
    }

    // One CPU particle that stays at (x, 0.4, z): size 2 m, white, alpha blended, with the given material recipe (null:
    // the built-in sprite material, with the given renderer settings).
    private static void AddStillSprite(GraphBuilder root, string name, double[] at, double size, Guid? texture, ProceduralRecipe? recipe,
        params (string Id, double Value)[] settings)
    {
        var spawn = new GraphBuilder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        spawn.Wire(spawn.Add("FloatX3", "Position", ("value", "vector3", at)), output, "position");
        spawn.Wire(spawn.Add("Float", "Life", ("value", "float", 1000d)), output, "life");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", new[] { size, size })), output, "size");
        spawn.Wire(spawn.Add("Color", "Colour", ("value", "color", new[] { 1d, 1, 1, 1 })), output, "color");
        var update = new GraphBuilder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updated, "signal", "then");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        foreach (var port in new[] { "position", "size", "color" }) update.Wire(input, updated, port, port);
        var particle = new GraphBuilder();
        particle.AddChild("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 0, 1).ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var sprite = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        var draw = particle.AddChild("CpuParticleSpriteDraw", "CPU Sprite Renderer", RenderGraphSchema.CreateDefault(sprite.Kind),
            settings.Select(setting => (setting.Id, "float", (object)setting.Value)).ToArray());
        if (recipe is null)
        {
            root.AddChild("CpuParticle", name, particle.Graph, ("capacity", "int", 1));
            return;
        }
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        particle.Wire(material, draw, "material", "value");
        var node = root.AddChild("CpuParticle", name, particle.Graph, ("capacity", "int", 1));
        var procedural = ProceduralNode(root, "ProceduralMaterial", name + " material", recipe);
        root.Wire(texture!.Value, procedural, "texture0", "value");
        root.Wire(procedural, node, CpuParticleSchema.PortId(material), "value");
    }
}
