using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Samples;

public static partial class ParticleSamples
{
    /// <summary>
    /// #175 box 5 (#170 on the GPU): the same module stack on a CPU and a GPU particle system. Sixteen particles in a
    /// row rise, are pulled toward a point, are limited in speed, drift sideways over life, and change color, size and
    /// rotation over life. The CPU row (z = −1) has the standard Graph Groups in its stages; the GPU row (z = +1) has
    /// the same groups in its kernels (#360). Life, size and rotation are random (#213): a CPU and a GPU particle of
    /// the same birth order draw the same values, so the two rows still move the same and the engine checks compare
    /// them particle by particle.
    /// </summary>
    public const string GpuStandardModules = "GpuStandardModules";
    public const string GpuModulesCpuName = "Modules (CPU)", GpuModulesGpuName = "Modules (GPU)";
    public const int GpuModulesCount = 16;
    /// <summary>The GPU row's offset from the CPU row (z).</summary>
    public const double GpuModulesRowOffset = 2;

    private static readonly double[] ModulesStartColor = [1, .85, .4, 1], ModulesEndColor = [1, .2, .05, 1];
    private const double ModulesLifeMin = 2, ModulesLifeMax = 3, ModulesSizeRandom = .3, ModulesRotation = 45;

    /// <summary>A kernel put together from cards of standard Graph Groups; the groups become nodes of the GPU Particle's graph.</summary>
    private sealed class KernelCards(KernelGraph start, string emitter)
    {
        private readonly List<GpuNode> _nodes = [.. start.Nodes];
        private readonly List<AttributeWrite> _writes = [.. start.Writes];
        public List<GraphNodeSnapshot> Groups { get; } = [];

        public string Node(GpuNode node) { _nodes.Add(node); return node.Id; }
        public string Attribute(string name, GpuType type) => Read(new() { Id = "read" + name, Op = GpuOp.ReadAttribute, Type = type, Attribute = name });
        public string Delta() => Read(new() { Id = "readDelta", Op = GpuOp.ReadUniform, Type = GpuType.Float, Uniform = "deltaTime" });
        private string Read(GpuNode node) => _nodes.Any(item => item.Id == node.Id) ? node.Id : Node(node);

        /// <summary>A standard module; <paramref name="wires"/> go to its input pins by name. Returns the node of an output pin by its name.</summary>
        public Func<string, string> Module(string card, Guid module, (string Setting, object Value)[] settings, params (string Pin, string Wire)[] wires) =>
            Group(card, StandardModuleInstance.Create(module, StableId($"{emitter}.{start.Id}.{card}"), null, 0, 0, settings).Node, wires);

        /// <summary>The same for any Graph Group.</summary>
        public Func<string, string> Group(string card, GraphNodeSnapshot group, params (string Pin, string Wire)[] wires)
        {
            string Pin(string name, string kind, Func<Guid, string> port) => port(group.ChildGraph!.Nodes.Single(node => node.Name == name && node.Kind.Value.StartsWith(kind, StringComparison.Ordinal)).Id);
            Groups.Add(group);
            Node(new() { Id = card, Op = GpuOp.Group, Type = GpuType.Float, Attribute = group.Id.ToString("D"), Inputs = [.. wires.Select(wire => wire.Wire)], GroupPins = [.. wires.Select(wire => Pin(wire.Pin, "GroupInput", GroupBoundarySchema.InputPortId))] });
            return output =>
            {
                var pin = Pin(output, "GroupOutput", GroupBoundarySchema.OutputPortId);
                var type = GpuKernelGroups.Type(GpuKernelGroups.Outputs(group).Single(port => port.Id == pin).PortType)!.Value;
                return Read(new() { Id = $"{card}.{pin}", Op = GpuOp.GroupOutput, Type = type, Attribute = pin, Inputs = [card] });
            };
        }

        public string Written(string attribute) => _writes.Single(write => write.Attribute == attribute).Value;
        public void Write(string attribute, string value) { _writes.RemoveAll(write => write.Attribute == attribute); _writes.Add(new("write" + attribute, attribute, value)); }
        public KernelGraph Kernel => start with { Nodes = _nodes, Writes = _writes };
        private static Guid StableId(string name) => new(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes("LiberaFx.Sample." + name)).AsSpan(0, 16), true);
    }

    /// <summary>The GPU row: spawn in a row, then the modules around the position step, with the settings of the CPU row.</summary>
    public static (GpuProgram Program, GraphSnapshot Groups) GpuModulesProgram(bool engines = false)
    {
        const double z = GpuModulesRowOffset - 1;
        var spawn = new KernelCards(GpuDsl.Compile($"""
            @Position = float3(particleId * 0.5 - 3.75, 0, {z});
            @Velocity = float3((particleId - 7.5) * 0.1, 2, 0);
            """, "spawn", KernelStage.Spawn), GpuModulesGpuName);
        foreach (var (card, module, settings) in engines ? ModulesLocations : [])
            spawn.Write("Position", spawn.Node(new() { Id = card + "Sum", Op = GpuOp.Add, Type = GpuType.Float3, Inputs = [spawn.Written("Position"), spawn.Module(card, module, settings)("Position")] }));
        var born = spawn.Module("initialize", CpuParticleModuleLibrary.InitializeParticleId, InitializeSettings);
        spawn.Write("Lifetime", born("Life"));
        foreach (var attribute in new[] { "Size", "Color", "Rotation" }) spawn.Write(attribute, born(attribute));

        var update = new KernelCards(new KernelGraph { Id = "update", Stage = KernelStage.Update }, GpuModulesGpuName);
        var (position, delta) = (update.Attribute("Position", GpuType.Float3), update.Delta());
        var attract = update.Module("attract", CpuParticleModuleLibrary.PointAttractionForceId, AttractSettings(z),
            ("Position", position), ("Velocity", update.Attribute("Velocity", GpuType.Float3)), ("Delta", delta));
        var velocity = update.Module("limit", CpuParticleModuleLibrary.LimitVelocityId, LimitSettings, ("Velocity", attract("Velocity")))("Velocity");
        var step = update.Node(new() { Id = "step", Op = GpuOp.Mul, Type = GpuType.Float3, Inputs = [velocity, delta] });
        var moved = update.Node(new() { Id = "moved", Op = GpuOp.Add, Type = GpuType.Float3, Inputs = [position, step] });
        update.Write("Velocity", velocity);
        update.Write("Position", update.Module("drift", CpuParticleModuleLibrary.VelocityOverLifeId, DriftSettings, ("Position", moved), ("Delta", delta))("Position"));
        var colour = update.Module("color", CpuParticleModuleLibrary.ColorOverLifeId, ColorSettings)("Color");
        update.Write("Color", engines ? WithVariableBlue(update, colour) : colour);
        var size = update.Module("size", CpuParticleModuleLibrary.SizeOverLifeId, SizeSettings)("Size");
        if (engines) size = update.Node(new() { Id = "swing", Op = GpuOp.Mul, Type = GpuType.Float2, Inputs = [size, update.Module("wave", CpuParticleModuleLibrary.WaveId, WaveSettings)("Value")] });
        update.Write("Size", size);
        update.Write("Rotation", update.Module("turn", CpuParticleModuleLibrary.RotationOverLifeId, TurnSettings)("Rotation"));
        return (GpuSamples.CreateEmitter(GpuModulesCount) with
        {
            Id = "standardModules", InitialBurst = GpuModulesCount, SpawnRate = 0, Kernels = [spawn.Kernel, update.Kernel]
        }, new([.. spawn.Groups, .. update.Groups], []));
    }

    // Both rows place their modules with these.
    private static readonly (string, object)[] InitializeSettings =
    [
        ("Life Min", ModulesLifeMin), ("Life Max", ModulesLifeMax), ("Size", new[] { .15, .15 }), ("Size Random", ModulesSizeRandom),
        ("Color", ModulesStartColor), ("Rotation Min (deg)", -ModulesRotation), ("Rotation Max (deg)", ModulesRotation)
    ];
    private static (string, object)[] AttractSettings(double z) => [("Point", new[] { 0, 2, z }), ("Strength", 4d)];
    private static readonly (string, object)[] LimitSettings = [("Max Speed", 2.5)], DriftSettings = [("End Velocity", new[] { .5, 0, 0 })],
        ColorSettings = [("Start Color", ModulesStartColor), ("End Color", ModulesEndColor), ("Fade In", .1), ("Fade Out", .3)],
        SizeSettings = [("Size", new[] { .15, .15 }), ("Size Random", ModulesSizeRandom), ("End Scale", .3)], TurnSettings = [("End (deg)", 180d)];

    // The Location modules of the engine tests' effect (#192); their places add up on the row's Position.
    private static readonly (string Card, Guid Module, (string, object)[] Settings)[] ModulesLocations =
    [
        ("sphere", CpuParticleModuleLibrary.SphereLocationId, [("Radius", .4), ("Inner Radius Ratio", .5)]),
        ("box", CpuParticleModuleLibrary.BoxLocationId, [("Size", new[] { .3, .6, .2 })]),
        ("torus", CpuParticleModuleLibrary.TorusLocationId, [("Major Radius", .5), ("Minor Radius", .1), ("Inner Ratio", .25)]),
    ];

    // Time has no wire, so the swing also shows that a kernel and a CPU particle have the same time of the effect.
    private static readonly (string, object)[] WaveSettings = [("Frequency", 1.3), ("Amplitude", .25), ("Offset", 1d)];

    /// <summary>What the engine tests play: the sample with the Location modules at Spawn too, a Wave (#207) on the size of both rows, and variables (#359).</summary>
    public static GraphSnapshot GpuModulesForEngines() => Services.Project.SnapshotLayout.ArrangeAll(SampleOwnerWiring.Wire(GpuModules(engines: true), GpuStandardModules));

    private static GraphSnapshot GpuModules(bool engines = false)
    {
        var root = new Builder();
        root.Comment("GPU standard modules (#175) · the same modules on CPU (back row) and GPU (front row)\n" +
            "Both: Initialize Particle → Point Attraction Force → Limit Velocity → Integrate Motion → Velocity / Color / Size / Rotation over Life.\n" +
            "GPU: the same Graph Groups as cards in the Spawn and Update kernels.\n" +
            "同じモジュールを CPU（奥の列）と GPU（手前の列）で。GPU 側も、同じ Graph Group を Spawn と Update のカーネルにカードとして置いています。");
        AddModulesCpu(root, engines);
        if (engines) AddVariableOfEffect(root);
        var (program, groups) = GpuModulesProgram(engines);
        var state = new GpuEditorState
        {
            Program = program,
            ResourceAssetPaths = program.Resources.ToDictionary(resource => resource.Id, _ => "builtin:white")
        };
        // With its emission and its renderer, so that they are arranged together with the groups.
        var id = root.AddChild("GpuParticle", GpuModulesGpuName, groups, (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        var graph = ParticleEmission.Complete(root.Graph);
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == id ? node with { ChildGraph = GpuRenderGraph.Synchronize(node.ChildGraph, state, id) } : node).ToArray() };
    }

    private static void AddModulesCpu(Builder root, bool engines)
    {
        const double z = -1;
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        // Position (index × 0.5 − 3.75, 0, z) and velocity ((index − 7.5) × 0.1, 2, 0), as the GPU row.
        var index = spawn.Add("CpuParticleSpawnIndex", "Spawn index");
        var x = spawn.Add("Multiply", "Index × 0.5", ("b", "float", .5));
        spawn.Wire(index, x, "a", "value");
        var px = spawn.Add("Subtract", "x", ("b", "float", 3.75));
        spawn.Wire(x, px, "a");
        var position = spawn.Add("ComposeVector3", "Row position", ("y", "float", 0d), ("z", "float", z));
        spawn.Wire(px, position, "x");
        var (place, port) = (position, (string?)"value");
        foreach (var (_, module, settings) in engines ? ModulesLocations : [])
        {
            var location = spawn.Module(module, null, settings);
            var sum = spawn.Add("AddVector3", "Position + " + location.Node.Name);
            spawn.Wire(place, sum, "a", port);
            port = null;
            spawn.Wire(location.Node.Id, sum, "b", location.Out("Position"));
            place = sum;
        }
        // As the GPU row, whose Spawn position goes through the Emitter Matrix.
        spawn.Wire(spawn.AtEmitter(place, port), output, "position", "value");
        var centred = spawn.Add("Subtract", "Index − 7.5", ("b", "float", 7.5));
        spawn.Wire(index, centred, "a", "value");
        var vx = spawn.Add("Multiply", "× 0.1", ("b", "float", .1));
        spawn.Wire(centred, vx, "a");
        var velocity = spawn.Add("ComposeVector3", "Start velocity", ("y", "float", 2d), ("z", "float", 0d));
        spawn.Wire(vx, velocity, "x");
        spawn.Wire(velocity, output, "velocity", "value");
        var init = spawn.Module(CpuParticleModuleLibrary.InitializeParticleId, null, InitializeSettings);
        spawn.Wire(init.Node.Id, output, "life", init.Out("Life"));
        spawn.Wire(init.Node.Id, output, "size", init.Out("Size"));
        spawn.Wire(init.Node.Id, output, "color", init.Out("Color"));
        spawn.Wire(init.Node.Id, output, "rotation", init.Out("Rotation"));

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var attract = update.Module(CpuParticleModuleLibrary.PointAttractionForceId, null, AttractSettings(z));
        update.Wire(input, attract.Node.Id, attract.In("Position"), "position");
        update.Wire(input, attract.Node.Id, attract.In("Velocity"), "velocity");
        update.Wire(input, attract.Node.Id, attract.In("Delta"), "stepDelta");
        var limit = update.Module(CpuParticleModuleLibrary.LimitVelocityId, null, LimitSettings);
        update.Wire(attract.Node.Id, limit.Node.Id, limit.In("Velocity"), attract.Out("Velocity"));
        var motion = update.Add("CpuParticleIntegrateMotion", "Integrate motion");
        update.Wire(input, motion, "position", "position");
        update.Wire(limit.Node.Id, motion, "velocity", limit.Out("Velocity"));
        update.Wire(input, motion, "delta", "stepDelta");
        var drift = update.Module(CpuParticleModuleLibrary.VelocityOverLifeId, null, DriftSettings);
        update.Wire(motion, drift.Node.Id, drift.In("Position"), "position");
        update.Wire(input, drift.Node.Id, drift.In("Delta"), "stepDelta");
        var colour = update.Module(CpuParticleModuleLibrary.ColorOverLifeId, null, ColorSettings);
        var size = update.Module(CpuParticleModuleLibrary.SizeOverLifeId, null, SizeSettings);
        var turn = update.Module(CpuParticleModuleLibrary.RotationOverLifeId, null, TurnSettings);
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updated, "signal", "then");
        update.Wire(drift.Node.Id, updated, "position", drift.Out("Position"));
        update.Wire(motion, updated, "velocity", "velocity");
        if (engines) update.Wire(WithVariableBlue(update, colour.Node.Id, colour.Out("Color")), updated, "color");
        else update.Wire(colour.Node.Id, updated, "color", colour.Out("Color"));
        if (engines)
        {
            var swing = update.Module(CpuParticleModuleLibrary.WaveId, null, WaveSettings);
            var (both, scaled) = (update.Add("ScalarToVector2", "Both sides"), update.Add("MultiplyVector2", "Size × Wave"));
            update.Wire(swing.Node.Id, both, "a", swing.Out("Value"));
            update.Wire(size.Node.Id, scaled, "a", size.Out("Size"));
            update.Wire(both, scaled, "b");
            update.Wire(scaled, updated, "size");
        }
        else update.Wire(size.Node.Id, updated, "size", size.Out("Size"));
        update.Wire(turn.Node.Id, updated, "rotation", turn.Out("Rotation"));

        var particle = new Builder();
        particle.AddChild("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 0, GpuModulesCount).ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var sprite = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        var draw = particle.AddChild("CpuParticleSpriteDraw", "CPU Sprite Renderer", RenderGraphSchema.CreateDefault(sprite.Kind));
        particle.Wire(material, draw, "material", "value");
        var node = root.AddChild("CpuParticle", GpuModulesCpuName, particle.Graph, ("capacity", "int", GpuModulesCount));
        var texture = root.Add("ProceduralTexture", "Modules texture");
        var procedural = root.Add("ProceduralMaterial", "Modules material");
        root.Wire(texture, procedural, "texture0", "value");
        root.Wire(procedural, node, CpuParticleSchema.PortId(material), "value");
    }
}
