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
    /// rotation over life. The CPU row (z = −1) uses the standard CPU modules; the GPU row (z = +1) the GPU module
    /// snippets (<see cref="GpuModuleLibrary"/>). Life, size and rotation are random (#213): a CPU and a GPU particle of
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

    private static (string Module, IReadOnlyDictionary<string, double[]>? Settings)[] GpuModulesSpawn() =>
    [
        ("initializeParticle", new Dictionary<string, double[]>
        {
            ["lifeMin"] = [ModulesLifeMin], ["lifeMax"] = [ModulesLifeMax], ["size"] = [.15, .15], ["sizeRandom"] = [ModulesSizeRandom],
            ["color"] = ModulesStartColor, ["rotationMin"] = [-ModulesRotation], ["rotationMax"] = [ModulesRotation]
        })
    ];

    private static (string Module, IReadOnlyDictionary<string, double[]>? Settings)[] GpuModulesUpdate(double z) =>
    [
        ("pointAttractionForce", new Dictionary<string, double[]> { ["point"] = [0, 2, z], ["strength"] = [4] }),
        ("limitVelocity", new Dictionary<string, double[]> { ["maxSpeed"] = [2.5] }),
    ];

    private static (string Module, IReadOnlyDictionary<string, double[]>? Settings)[] GpuModulesAfterMotion() =>
    [
        ("velocityOverLife", new Dictionary<string, double[]> { ["endVelocity"] = [.5, 0, 0] }),
        ("colorOverLife", new Dictionary<string, double[]>
        {
            ["startColor"] = ModulesStartColor, ["endColor"] = ModulesEndColor, ["fadeIn"] = [.1], ["fadeOut"] = [.3]
        }),
        ("sizeOverLife", new Dictionary<string, double[]> { ["size"] = [.15, .15], ["sizeRandom"] = [ModulesSizeRandom], ["endScale"] = [.3] }),
        ("rotationOverLife", new Dictionary<string, double[]> { ["end"] = [180] }),
    ];

    /// <summary>The Location modules of the engine tests' effect (#192); their places add up on the row's Position.</summary>
    private static readonly (string Module, Guid Cpu, (string Name, double[] Value)[] Settings)[] ModulesLocations =
    [
        ("sphereLocation", CpuParticleModuleLibrary.SphereLocationId, [("Radius", [.4]), ("Inner Radius Ratio", [.5])]),
        ("boxLocation", CpuParticleModuleLibrary.BoxLocationId, [("Size", [.3, .6, .2])]),
        ("torusLocation", CpuParticleModuleLibrary.TorusLocationId, [("Major Radius", [.5]), ("Minor Radius", [.1]), ("Inner Ratio", [.25])]),
    ];

    /// <summary>The GPU row's program: spawn in a row, then the GPU modules around the position step.</summary>
    public static GpuProgram GpuModulesProgram(bool locations = false)
    {
        var z = GpuModulesRowOffset - 1;
        var spawn = GpuDsl.Compile($"""
            @Position = float3(particleId * 0.5 - 3.75, 0, {z});
            {(locations ? GpuModuleLibrary.Compose([.. ModulesLocations.Select(item => (item.Module,
                (IReadOnlyDictionary<string, double[]>?)item.Settings.ToDictionary(setting => setting.Name, setting => setting.Value)))]) : "")}@Velocity = float3((particleId - 7.5) * 0.1, 2, 0);
            {GpuModuleLibrary.Compose(GpuModulesSpawn())}
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile(GpuModuleLibrary.Compose(GpuModulesUpdate(z)) +
            "@Position += @Velocity * dt;\n" + GpuModuleLibrary.Compose(GpuModulesAfterMotion()), "update", KernelStage.Update);
        return GpuSamples.CreateEmitter(GpuModulesCount) with
        {
            Id = "standardModules", InitialBurst = GpuModulesCount, SpawnRate = 0, Kernels = [spawn, update]
        };
    }

    /// <summary>What the engine tests play: the sample with the Location modules at Spawn too.</summary>
    public static GraphSnapshot GpuModulesWithLocations() =>
        Services.Project.SnapshotLayout.ArrangeAll(SampleOwnerWiring.Wire(GpuModules(locations: true), GpuStandardModules));

    private static GraphSnapshot GpuModules(bool locations = false)
    {
        var root = new Builder();
        root.Comment("GPU standard modules (#175) · the same modules on CPU (back row) and GPU (front row)\n" +
            "CPU: Initialize Particle → Point Attraction Force → Limit Velocity → Integrate Motion → Velocity / Color / Size / Rotation over Life.\n" +
            "GPU: the same stack as GPU module snippets in the Spawn and Update kernels (libera_gpu_modules lists them).\n" +
            "同じモジュールを CPU（奥の列）と GPU（手前の列）で。GPU 側は Spawn と Update のカーネルに GPU モジュールの文を並べています。");
        AddModulesCpu(root, locations);
        var program = GpuModulesProgram(locations);
        var state = new GpuEditorState
        {
            Program = program,
            ResourceAssetPaths = program.Resources.ToDictionary(resource => resource.Id, _ => "builtin:white")
        };
        root.Add("GpuParticle", GpuModulesGpuName, (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        return root.Graph;
    }

    private static void AddModulesCpu(Builder root, bool locations)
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
        foreach (var (_, module, settings) in locations ? ModulesLocations : [])
        {
            var location = spawn.Module(module, null, [.. settings.Select(item => (item.Name, item.Value.Length == 1 ? (object)item.Value[0] : item.Value))]);
            var sum = spawn.Add("AddVector3", "Position + " + location.Node.Name);
            spawn.Wire(place, sum, "a", port);
            port = null;
            spawn.Wire(location.Node.Id, sum, "b", location.Out("Position"));
            place = sum;
        }
        spawn.Wire(place, output, "position", port);
        var centred = spawn.Add("Subtract", "Index − 7.5", ("b", "float", 7.5));
        spawn.Wire(index, centred, "a", "value");
        var vx = spawn.Add("Multiply", "× 0.1", ("b", "float", .1));
        spawn.Wire(centred, vx, "a");
        var velocity = spawn.Add("ComposeVector3", "Start velocity", ("y", "float", 2d), ("z", "float", 0d));
        spawn.Wire(vx, velocity, "x");
        spawn.Wire(velocity, output, "velocity", "value");
        var init = spawn.Module(CpuParticleModuleLibrary.InitializeParticleId, null, ("Life Min", ModulesLifeMin), ("Life Max", ModulesLifeMax),
            ("Size", new[] { .15, .15 }), ("Size Random", ModulesSizeRandom), ("Color", ModulesStartColor),
            ("Rotation Min (deg)", -ModulesRotation), ("Rotation Max (deg)", ModulesRotation));
        spawn.Wire(init.Node.Id, output, "life", init.Out("Life"));
        spawn.Wire(init.Node.Id, output, "size", init.Out("Size"));
        spawn.Wire(init.Node.Id, output, "color", init.Out("Color"));
        spawn.Wire(init.Node.Id, output, "rotation", init.Out("Rotation"));

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var attract = update.Module(CpuParticleModuleLibrary.PointAttractionForceId, null, ("Point", new[] { 0, 2, z }), ("Strength", 4d));
        update.Wire(input, attract.Node.Id, attract.In("Position"), "position");
        update.Wire(input, attract.Node.Id, attract.In("Velocity"), "velocity");
        update.Wire(input, attract.Node.Id, attract.In("Delta"), "stepDelta");
        var limit = update.Module(CpuParticleModuleLibrary.LimitVelocityId, null, ("Max Speed", 2.5));
        update.Wire(attract.Node.Id, limit.Node.Id, limit.In("Velocity"), attract.Out("Velocity"));
        var motion = update.Add("CpuParticleIntegrateMotion", "Integrate motion");
        update.Wire(input, motion, "position", "position");
        update.Wire(limit.Node.Id, motion, "velocity", limit.Out("Velocity"));
        update.Wire(input, motion, "delta", "stepDelta");
        var drift = update.Module(CpuParticleModuleLibrary.VelocityOverLifeId, null, ("End Velocity", new[] { .5, 0, 0 }));
        update.Wire(motion, drift.Node.Id, drift.In("Position"), "position");
        update.Wire(input, drift.Node.Id, drift.In("Delta"), "stepDelta");
        var colour = update.Module(CpuParticleModuleLibrary.ColorOverLifeId, null, ("Start Color", ModulesStartColor),
            ("End Color", ModulesEndColor), ("Fade In", .1), ("Fade Out", .3));
        var size = update.Module(CpuParticleModuleLibrary.SizeOverLifeId, null, ("Size", new[] { .15, .15 }),
            ("Size Random", ModulesSizeRandom), ("End Scale", .3));
        var turn = update.Module(CpuParticleModuleLibrary.RotationOverLifeId, null, ("End (deg)", 180d));
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updated, "signal", "then");
        update.Wire(drift.Node.Id, updated, "position", drift.Out("Position"));
        update.Wire(motion, updated, "velocity", "velocity");
        update.Wire(colour.Node.Id, updated, "color", colour.Out("Color"));
        update.Wire(size.Node.Id, updated, "size", size.Out("Size"));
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
