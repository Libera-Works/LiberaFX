using System.Globalization;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Samples;

// #197 Moving Home (docs/site/particle-goals.md "Move Home with the flow"): a swarm drifts for ever on curl noise. Each
// particle's Home moves on the same drift and nothing else; a Spring pulls the particle to its Home. The World Field
// graph's Blast pushes the swarm out once at 2 s; afterwards each particle settles back onto the path it would have
// drifted along, not back to where it was born. CPU (CpuDriftHome) and GPU (GpuDriftHome) twins.
public static partial class ParticleSamples
{
    public const string CpuDriftHome = "CpuDriftHome";
    public const string GpuDriftHome = "GpuDriftHome";
    private const string DriftBlast = "Blast";
    private const string DriftAir = "Air";
    private const double DriftFrequency = .6;   // curl noise scale (1/m)
    private const double DriftSpeed = .5;       // m/s per unit of noise
    private const double DriftReturn = .08;     // 1/s: the flow leans back toward the swarm's centre
    private const double DriftStiffness = 4;    // Spring to Home, slightly under-damped
    private const double DriftDamping = .8;
    private static readonly double[] DriftCenter = [0, 1.5, 0];

    private static GraphSnapshot DriftHome(string name)
    {
        var root = new Builder();
        var gpu = name == GpuDriftHome;
        root.Comment($"{name} · Moving Home: Home drifts on the flow, a Spring pulls each particle to it (#197)\n" +
            "The swarm drifts for ever on curl noise. Update moves each particle's Home with the same drift (and nothing else) and a Spring pulls the " +
            "particle toward it, so after the World Field graph's Blast throws the swarm out at 2 s, every particle settles back onto the path it would " +
            "have followed, not back to where it was born. Put a Libera Field Source tagged Libera.Wind on a character to scatter it in the game.\n" +
            "Preview: 60 FPS, frames 0–600.\n" +
            "群れはカールノイズで漂い続けます。Update は各粒の Home を同じ流れ（それだけ）で動かし、Spring で粒を Home へ引きます。" +
            "2 秒で World Field の Blast が群れを吹き飛ばしても、各粒は生まれた場所ではなく、本来流れていたはずの位置へ戻ります。");
        if (gpu) root.AddChild("GpuParticle", "Drifting swarm (GPU)", new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, 400)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(DriftHomeGpuState(), GpuParticleEditorService.Json)));
        else Material(root, root.AddChild("CpuParticle", "Drifting swarm", DriftHomeCpu(),
            ("capacity", "int", 512), ("burst", "int", 400), ("rate", "float", 0d)));
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        fields.Add("WorldFieldPublishAttractor", DriftBlast, ("fieldName", "string", DriftBlast), ("radius", "float", 5d),
            ("strength", "float", -40d), ("coreShape", ShapeEnum, 0), ("forceMode", PushEnum, 0), ("timeShape", TimeEnum, 1),
            ("duration", "float", .25), ("delay", "float", 2d));
        fields.Add("WorldFieldCollectFields", DriftAir, ("fieldName", "string", DriftAir), ("excludeSelf", "bool", false));
        return WithChild(graph, fieldLayer.Id, Tagged(fields.Graph, _ => ["Libera.Wind"]));
    }

    private static GpuEditorState DriftHomeGpuState()
    {
        string F(double value) => value.ToString("R", CultureInfo.InvariantCulture);
        var attributes = ParticleAbi.Attributes.Concat([new AttributeDeclaration(GpuGoalLowering.HomeAttribute, GpuType.Float3)]).ToList();
        var options = new DslLoweringOptions { AttributeDeclarations = attributes };
        var center = $"float3({F(DriftCenter[0])}, {F(DriftCenter[1])}, {F(DriftCenter[2])})";
        var spawn = GpuDsl.Compile($$"""
            @Position = emitterPosition + {{center}} + normalize(float3(random(@Seed + 1u) - 0.5, random(@Seed + 2u) - 0.5, random(@Seed + 3u) - 0.5)) * (1.5 * random(@Seed + 4u));
            @Velocity = float3(0, 0, 0);
            @Lifetime = 1000;
            @Size = float2(0.1, 0.1);
            @Color = float4(0.55, 0.85, 1, 1);
            """, "spawn", KernelStage.Spawn, options: options);
        // Home first reads the Spring, then moves on the drift; the particle adds the same drift at its own position.
        var update = GpuDsl.Compile($$"""
            let pull = spring(@Position, @Velocity, @Home, {{F(DriftStiffness)}}, {{F(DriftDamping)}});
            @Velocity += (pull + worldField("{{DriftAir}}:force", @Position)) * dt;
            let drift = curlnoise(@Position * {{F(DriftFrequency)}}, 7u, 2i, 0.5) * {{F(DriftSpeed)}} + (emitterPosition + {{center}} - @Position) * {{F(DriftReturn)}};
            @Home += (curlnoise(@Home * {{F(DriftFrequency)}}, 7u, 2i, 0.5) * {{F(DriftSpeed)}} + (emitterPosition + {{center}} - @Home) * {{F(DriftReturn)}}) * dt;
            @Position += (@Velocity + drift) * dt;
            @Color = float4(0.55, 0.85, 1, 1) + float4(0.45, 0.15, 0, 0) * clamp(length(@Velocity), 0, 1);
            """, "update", KernelStage.Update, options: options);
        var program = GpuSamples.CreateEmitter(512) with
        {
            Id = "driftHome", InitialBurst = 400, SpawnRate = 0, Attributes = attributes, Kernels = [spawn, update]
        };
        return new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
    }

    // CPU: Home += drift(Home) × dt; velocity += (Spring to Home + Air force) × dt; position += (velocity + drift(position)) × dt,
    // where drift(p) = curl(p × frequency) × speed + (centre − p) × return.
    private static GraphSnapshot DriftHomeCpu()
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var spawnOut = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, spawnOut, "signal", "then");
        var shape = spawn.Add("CpuParticleEmitterSphere", "In a ball", ("radius", "float", 1.5));
        var moved = spawn.Add("AddVector3", "Swarm centre", ("b", "vector3", DriftCenter));
        spawn.Wire(shape, moved, "a", "value");
        spawn.Wire(moved, spawnOut, "position");
        spawn.Wire(spawn.Add("Float", "Lifetime", ("value", "float", 1000d)), spawnOut, "life");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", new[] { .05, .05 })), spawnOut, "size");
        spawn.Wire(spawn.Add("Color", "Tint", ("value", "color", new[] { .55, .85, 1, 1 })), spawnOut, "color");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var attributes = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var updateOut = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updateOut, "signal", "then");
        var step = update.Add("ScalarToVector3", "Step");
        update.Wire(attributes, step, "a", "stepDelta");
        Guid Drift(string port, string label)
        {
            var scaled = update.Add("MultiplyVector3", label + ": noise scale", ("b", "vector3", new[] { DriftFrequency, DriftFrequency, DriftFrequency }));
            update.Wire(attributes, scaled, "a", port);
            var curl = update.Add("CurlNoise", label + ": curl noise", ("seed", "float", 7d), ("octaves", "float", 2d), ("gain", "float", .5));
            update.Wire(scaled, curl, "position");
            var speed = update.Add("MultiplyVector3", label + ": speed", ("b", "vector3", new[] { DriftSpeed, DriftSpeed, DriftSpeed }));
            update.Wire(curl, speed, "a", "value");
            var toCenter = update.Add("SubtractVector3", label + ": to the centre", ("a", "vector3", DriftCenter));
            update.Wire(attributes, toCenter, "b", port);
            var lean = update.Add("MultiplyVector3", label + ": lean back", ("b", "vector3", new[] { DriftReturn, DriftReturn, DriftReturn }));
            update.Wire(toCenter, lean, "a");
            var drift = update.Add("AddVector3", label + ": drift");
            update.Wire(speed, drift, "a");
            update.Wire(lean, drift, "b");
            var times = update.Add("MultiplyVector3", label + ": × step");
            update.Wire(drift, times, "a");
            update.Wire(step, times, "b");
            return times;
        }
        // The moving Home: the drift and nothing else.
        var home = update.Add("AddVector3", "Home moves with the flow");
        update.Wire(attributes, home, "a", "home");
        update.Wire(Drift("home", "Home"), home, "b");
        update.Wire(home, updateOut, "home");
        // The particle: Spring to Home + the Air force, then the same drift at its own position.
        var spring = update.Add("CpuParticleSpring", "Spring to Home", ("goal", "enum:d39718f6-2089-493a-90b6-b9cab4dafad2", 1),
            ("stiffness", "float", DriftStiffness), ("dampingRatio", "float", DriftDamping));
        var air = update.Add("CpuParticleWorldField", DriftAir, ("field", "string", DriftAir));
        var acceleration = update.Add("AddVector3", "Spring + Air");
        update.Wire(spring, acceleration, "a", "acceleration");
        update.Wire(air, acceleration, "b", "force");
        var motion = update.Add("CpuParticleIntegrateMotion", "Move");
        update.Wire(attributes, motion, "position", "position");
        update.Wire(attributes, motion, "velocity", "velocity");
        update.Wire(acceleration, motion, "acceleration");
        update.Wire(attributes, motion, "delta", "stepDelta");
        var position = update.Add("AddVector3", "+ drift");
        update.Wire(motion, position, "a", "position");
        update.Wire(Drift("position", "Particle"), position, "b");
        update.Wire(position, updateOut, "position");
        update.Wire(motion, updateOut, "velocity", "velocity");

        var particle = new Builder();
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.Add("CpuParticleSpriteDraw", "Glow", ("assetPath", "string", ""),
            ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0), ("blendMode", "string", "Additive"));
        particle.Wire(material, draw, "material", "value");
        return particle.Graph;
    }
}
