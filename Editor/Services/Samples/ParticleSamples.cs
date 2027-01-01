using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.Models.Project;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

/// <summary>Editable Y-up, metre-based source graphs with no imported assets.</summary>
public static partial class ParticleSamples
{
    public const string MeshSurfacePointSet = "Sphere";
    public static IReadOnlyList<string> Names { get; } =
        ["CpuRadial", "CpuFountain", "CpuMeshSurface", "CpuPointSetTopology", PointSetRingsName, SharedChandelierName, SharedChainsName, "GpuCurl100k", "GpuCurlTurbulence", "GpuFluidVelocity", "FieldTethers", "FieldExplosion", "FieldPlasmaBall", "FieldActorSwarm", "FieldNoiseSphere", "FieldVortexPuff", "FieldSmokeSwirl", "FieldSdfCrawl", "FieldFluidCarry", "FieldParticleVortex", "FieldParentExplosion", "FluidSmoke", "FluidShallowWater", "FluidFire", "Fireworks",
            "Fluid3DSmoke", "Fluid3DFire", "Fluid3DWater", SpraySampleName, "Fluid3DParticles", "Fluid3DWorldField", LitSmokeName, LitExplosionName, "CpuCurveSweep", "CpuPointAttributes", FireBreathName, LightningStrikeName, LightningStrikeToonName, LightningStrikeInkName, "CpuLogoMorph",
            "CpuConstraintRope", "CpuConstraintCloth", ClothOnBallName, RubberBandName, WaterMagicName, "CpuMetaball", "GpuMetaball", "DirectMetaball", ToonSmokeName, "HitFlash", BlastFieldName, PointFileName,
            "DistortionShockwave", "DistortionTrailFade", CpuTrailLights, RibbonFacingName,
            PointSetFireworksName, "GpuFireworks",
            WeatherRainName, WeatherSnowName, SnowCrystalsName, WeatherCloudsName, WeatherCloudsOpenName, CameraRainVolume, CameraSnowFollow, CameraDustAhead, GpuCameraSnowFollow, TextBurstName, TextRevealName,
            .. GlowTrailNames, .. ReferenceNames, .. CollideNames, CpuDriftHome, GpuDecalLights, GpuStandardModules,
            SoundSignalsName, ElementHitsName, SolarSystemName, BulletHellName, PetalsName, TornadoName, VineName, DomeBurstName, SlashName, ShockwaveName, EnergyBallName, SimpleFlameName, CandleFlameName, FlameInWindName, SplineBeamName, ScanDomeName, SparkPortalName, RibbonDustName, RibbonSleeveName, PointSetBandName, DroneShowBreakName, HitMarkName, HitMarkFireName, HitMarkCriticalName, HitShieldName, DarkFlameName, ToonFlameName, OneByOneName, ButterfliesName, SwordTrailName, FootstepDustName];

    public static GraphSnapshot Create(string name) => Place(CreateAuthored(name), name);

    /// <summary>A sample as a document has it: the GPU particles that are written here as kernels are Particle cards (#562).</summary>
    public static GraphSnapshot ForDocument(string name) => Create(name) is var made && Project.EarlierForm.Steps(made) is { } steps ? steps.Graph : made;

    /// <summary>Places the graph at the owner and lays it out, as every bundled sample is.</summary>
    internal static GraphSnapshot Place(GraphSnapshot graph, string name) => Services.Project.SnapshotLayout.ArrangeAll(SampleOwnerWiring.Wire(graph, name));

    /// <summary>The sample before <see cref="SampleOwnerWiring"/> places it at the owner.</summary>
    internal static GraphSnapshot CreateAuthored(string name)
    {
        if (!Names.Contains(name, StringComparer.Ordinal)) throw new ArgumentException("Unknown particle/fluid sample.", nameof(name));
        if (name == WaterMagicName) return WaterMagic(); // #489
        if (name == ToonSmokeName) return ToonSmoke(); // #468
        if (name == WeatherRainName) return WeatherRain(); // #163
        if (name == WeatherSnowName) return WeatherSnow();
        if (name == SnowCrystalsName) return SnowCrystals(); // #542
        if (name is WeatherCloudsName or WeatherCloudsOpenName) return WeatherClouds(opens: name == WeatherCloudsOpenName);
        if (name is "CpuMetaball" or "GpuMetaball" or "DirectMetaball") return Metaball(name);
        if (name == "HitFlash") return HitFlash();
        if (name == BlastFieldName) return BlastField(); // #556
        if (name == ElementHitsName) return ElementHits(); // #257
        if (name == SolarSystemName) return SolarSystem();
        if (name == BulletHellName) return BulletHell(); // #257
        if (name == GpuDecalLights) return GpuDecal();
        if (name == GpuStandardModules) return GpuModules();
        if (name.StartsWith("Reference", StringComparison.Ordinal)) return Reference(name);
        if (name == "DistortionShockwave") return DistortionShockwave();
        if (name == "DistortionTrailFade") return DistortionTrailFade();
        if (name == RibbonFacingName) return RibbonFacing();
        if (GlowTrailNames.Contains(name, StringComparer.Ordinal)) return GlowTrails();
        if (name == CpuTrailLights) return TrailLights(); // #150
        if (name == "Fireworks") return Fireworks();
        if (name is SimpleFlameName or CandleFlameName) return SmallFlame(name == CandleFlameName);
        if (name == FlameInWindName) return FlameInWind(); // #488
        if (name == SlashName) return Slash(); // #368
        if (name == ShockwaveName) return Shockwave();
        if (name == SparkPortalName) return SparkPortal(); // #557
        if (name == EnergyBallName) return EnergyBall(); // #410
        if (name == HitMarkName) return HitMark(); // #354
        if (name == HitMarkFireName) return HitMarkFire();
        if (name == HitMarkCriticalName) return HitMarkCritical();
        if (name == HitShieldName) return HitShield(); // #348
        if (name == TextBurstName) return TextBurst(); // #116
        if (name == SwordTrailName) return SwordTrail(); // #370
        if (name == FootstepDustName) return FootstepDust();
        if (name == SoundSignalsName) return SoundSignals(); // #352
        if (name == DroneShowBreakName) return DroneShow();
        if (name is CameraRainVolume or CameraSnowFollow or CameraDustAhead) return Weather(name);
        if (name == GpuCameraSnowFollow) return WeatherGpu();
        if (name == "GpuFluidVelocity") return FluidVelocity();
        if (name == "FieldTethers") return FieldTethers();
        if (name == "FieldExplosion") return FieldExplosion();
        if (name == "FieldPlasmaBall") return FieldPlasmaBall();
        if (name == "FieldActorSwarm") return FieldActorSwarm();
        if (name == CpuDriftHome) return DriftHome();
        if (name == "FieldNoiseSphere") return FieldNoiseSphere();
        if (name == "FieldVortexPuff") return FieldVortexPuff();
        if (name == "FieldSmokeSwirl") return FieldSmokeSwirl();
        if (name == "FieldSdfCrawl") return FieldSdfCrawl();
        if (name == "FieldFluidCarry") return FieldFluidCarry();
        if (name == "FieldParticleVortex") return FieldParticleVortex();
        if (name == "FieldParentExplosion") return FieldParentExplosion();
        if (name == "FluidSmoke") return SmokeInWind();
        if (name == "CpuPointAttributes") return PointAttributes();
        if (name == PointFileName) return PointFile(); // #115
        if (name == ButterfliesName) return ButterflySwarm(); // #351
        if (name == "CpuLogoMorph") return LogoMorph();
        if (name == OneByOneName) return OneByOne(); // #138
        if (name == TextRevealName) return TextReveal();
        if (name == ClothOnBallName) return ClothOnBall();
        if (name is "CpuConstraintRope" or "CpuConstraintCloth") return ConstraintSample(name == "CpuConstraintRope");
        if (name == "CpuCurveSweep") return CurveSweep();
        if (name == "CpuPointSetTopology") return PointSetTopology();
        if (name == PointSetRingsName) return PointSetRings();
        if (name == RubberBandName) return RubberBand();
        if (name == PetalsName) return Petals();
        if (name == TornadoName) return Tornado();
        if (name == VineName) return Vine();
        if (name == DomeBurstName) return DomeBurst();
        if (name is DarkFlameName or ToonFlameName) return Flame(name == ToonFlameName);
        if (name == FireBreathName) return FireBreath();
        if (name is LightningStrikeName or LightningStrikeToonName or LightningStrikeInkName) return LightningStrike(name);
        if (name == SplineBeamName) return SplineBeam();
        if (name == ScanDomeName) return ScanDome(); // #476
        if (name == RibbonDustName) return RibbonDust();
        if (name == RibbonSleeveName) return RibbonSleeve();
        if (name == PointSetBandName) return PointSetBand();
        if (name == SharedChandelierName) return SharedChandelier();
        if (name == SharedChainsName) return SharedChains();
        if (name == PointSetFireworksName) return PointSetFireworks();
        if (name == "GpuFireworks") return GpuWillow(); // #212
        if (CollideNames.Contains(name, StringComparer.Ordinal)) return Collide(name);
        if (name is LitSmokeName or LitExplosionName) return LitFluid3D(name);
        if (name == SpraySampleName) return SpraySample(); // #399
        if (name.StartsWith("Fluid3D", StringComparison.Ordinal)) return Fluid3D(name);
        var root = new Builder();
        if (name is "CpuRadial" or "CpuFountain" or "CpuMeshSurface")
        {
            // The fountain rises 3 m and is back at the start's height after 1.57 s, when it has faded.
            if (name == "CpuFountain") root.System(true, 0, 300, 1.6, [.35, 1.1, 2.4, 1], size: .2, rise: 7.4, spread: 1.6, spreadUp: .8);
            // So many that one sees the surface: they stay near it and lift off slowly.
            else if (name == "CpuMeshSurface") root.System(false, 0, 1300, 2.6, [.3, .95, 1.6, 1], pointSet: MeshSurfacePointSet, size: .045, outward: .12, fall: 0);
            else root.System(false, 256, 0, 3, [.5, 1.6, 2.5, 1], size: .36);
            if (name == "CpuMeshSurface")
            {
                // The Attribute Graph: a procedural sphere named as a Point Set, which the particles emit from.
                var attributes = new Builder();
                var mesh = attributes.AddProcedural("ProceduralModel", "Emitter sphere", new ProceduralRecipe { Shape = 11, Size = [2, 2, 2], SegmentsU = 24, SegmentsV = 12 });
                var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", MeshSurfacePointSet));
                attributes.Wire(mesh, output, "model", "value");
                root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
            }
        }
        else
        {
            var state = new GpuEditorState
            {
                RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) }
            };
            if (name == "GpuCurl100k")
            {
                state = state with { Program = GpuSamples.CreateCurlCloud() };
            }
            else if (name == "GpuCurlTurbulence")
            {
                state = state with { Program = GpuSamples.CreateCurlTurbulence() };
            }
            else
            {
                var model = name switch
                {
                    "FluidShallowWater" => Fluid2DModel.ShallowWater,
                    _ => Fluid2DModel.Combustion
                };
                var fluid = Fluid2DPresets.Create(model);
                fluid = name switch
                {
                    "FluidFire" => FireColumn(fluid),
                    "FluidShallowWater" => CirclingWater(fluid),
                    _ => fluid
                };
                // The bundled fluids look the same at every exposure (docs/design/fluid-3d.md §5.3).
                state = state with { Fluid2D = fluid with { ExposureCompensation = 1 },
                    FluidRenderer = new(Fluid2DPresets.RendererMaterial(model), 1) };
            }
            var gpuNode = root.Add(state.Fluid2D is null ? "GpuParticle" : GpuParticleEditorService.FluidKind.Value, name, (GpuParticleEditorService.ParameterId, "gpuState",
                JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
            if (name == "GpuCurlTurbulence")
            {
                var tex = root.Add("ProceduralTexture", "Glow texture");
                var mat = root.Add("ProceduralMaterial", "Glow material");
                root.Wire(tex, mat, "texture0", "value");
                root.WireGpu(mat, gpuNode);
            }
            // They live 12 s and rise all the time: up to 8 m (Curl100k) and 6.5 m.
            if (name == "GpuCurl100k") GpuBounds(root, gpuNode, RendererBounds.Fixed, [0, 2.5, 0], [7, 7, 7]);
            if (name == "GpuCurlTurbulence") GpuBounds(root, gpuNode, RendererBounds.Fixed, [0, 2.5, 0], [5, 6, 5]);
        }
        // The two starters show the two ways a particle is born (cpu-particles.md#continuous-or-burst):
        // CpuFountain only by Emitter Rate, CpuRadial only by Emission Start → Initial Burst.
        root.Comment(name == "GpuCurlTurbulence"
            ? "GpuCurlTurbulence · X right / Y up / Z forward · metres\n" +
              "Curl Noise moves the particles; Turbulence varies its strength.\n" +
              "Capacity 4,096; 320 particles per second. Preview: 60 FPS, frames 0–1200.\n" +
              "カールノイズで動かし、タービュランスで強さを変化。実 GPU の接続先で確認してください。"
            : name == "CpuFountain"
            ? "CpuFountain · continuous emission · X right / Y up / Z forward · metres\n" +
              "Fountain → Emission: Emitter Rate gives 300 particles per second. Initial Burst (Emission Start → Then → Emit) keeps Count 0, so " +
              "nothing is emitted all at once. For a one-shot burst, open CpuRadial. The glow texture is generated; no image import is required.\n" +
              "Suggested preview: 60 FPS, frames 0–600.\n" +
              "連続放出：Fountain → Emission の連続放出 Emitter で毎秒 300 個。Initial Burst（Emission Start → Then → Emit）の Count は 0 なので、" +
              "一度にまとめては出しません。一度だけの放出は CpuRadial を見てください。グロー画像は生成なので画像の読み込みは不要です。"
            : name == "CpuRadial"
            ? "CpuRadial · one-shot burst · X right / Y up / Z forward · metres\n" +
              "Radial burst → Emission: Emission Start → Then → Emit fires Initial Burst once when the particle starts, with Count 256. " +
              "Emitter Rate is 0, so nothing follows, and the effect ends by itself when the last particle dies (3 s). " +
              "To burst again on a later Signal, add a Group Input (Signal) and a Burst to the Emission graph and wire the Signal to the new pin on Radial burst.\n" +
              "Suggested preview: 60 FPS, frames 0–300.\n" +
              "一度だけの放出：Radial burst → Emission で、Emission Start → Then → Emit が開始時に一度だけ Initial Burst（Count 256）を発火します。" +
              "連続放出 Emitter は 0 なので後は続かず、最後の粒が消える（3 秒）とエフェクトは自動で終わります。" +
              "後の Signal でもう一度出すには、Emission グラフに Group Input（Signal）と Burst を足し、Radial burst にできたピンへ Signal をつなぎます。"
            : name == "GpuCurl100k"
            ? "GpuCurl100k · 100,000 GPU particles · X right / Y up / Z forward · metres\n" +
              "Curl Noise moves every particle in Update, and the speed gives the colour: dark blue is slow, light is quick. " +
              "12,500 particles are born per second and live for 12 s, so the Capacity of 100,000 is full after 8 s. So many are work for the GPU; a CPU particle system is for thousands.\n" +
              "Preview: 60 FPS, frames 0–1200.\n" +
              "Update で Curl Noise が全部の粒を動かし、速さが色になります。暗い青は遅く、明るいほど速い粒です。" +
              "毎秒 12,500 個が生まれて 12 秒生きるので、8 秒で上限の 100,000 個になります。この数は GPU の仕事です。CPU の粒は数千個までに向いています。"
            : name + " · X right / Y up / Z forward · metres\n" +
            "CPU samples use a generated radial glow texture; no image import is required.\n" +
            "GPU Curl: capacity 100,000; particles fill gradually. Fluid2D: edit typed Flow controls.\n" +
            "Suggested preview: 60 FPS, frames 0–1200.\n" +
            "Yアップ・メートル単位。CPUは生成グロー画像を使用。GPU/フルイドは実GPUの接続先で確認してください。");
        // A fluid never idles: Unreal refuses auto-idle draining for root GPU systems.
        return name.StartsWith("Fluid", StringComparison.Ordinal) ? root.Graph with { AutoDestroyWhenIdle = false } : root.Graph;
    }

    // W4 (world-layers.md §0): a force field swallows the debris around it. Its Field
    // remembers what came in (order and time), and the World Topology graph draws a tether from the
    // center to everything it holds. Exclude this effect is off so it works in the preview too.
    public const string TethersCapturedField = "Swallowed";
    public const string TethersTopology = "Tethers";

    private static GraphSnapshot FieldTethers()
    {
        var root = new Builder();
        var debris = root.AddChild("CpuParticle", "Debris", TethersDebris(), ("capacity", "int", 512), ("burst", "int", 48),
            ("rate", "float", 40d));
        var procTex = root.Add("ProceduralTexture", "Glow texture");
        var procMat = root.Add("ProceduralMaterial", "Glow material", ("blend", "string", "additive"));
        root.Wire(procTex, procMat, "texture0", "value");
        var debrisNode = root.Graph.Nodes.Single(node => node.Id == debris);
        var material = debrisNode.ChildGraph!.Nodes.Single(node => node.Kind.Value == "CpuParticleInputMaterial");
        root.Wire(procMat, debris, CpuParticleSchema.PortId(material.Id), "value");
        root.DirectRibbon("Tethers", (TopologyLayer.DrawParameter, "string", TethersTopology), ("width", "float", .04d), ("tint", "vector4", new double[] { .6, .8, 1, .8 }));
        root.Comment("FieldTethers · World Field memory + Field topology (W4)\n" +
            "Debris (tagged Libera.Debris) appears around the core. The World Field graph's Core pulls it in; Swallowed remembers each piece that comes within 2.5 of the center — when, and in which order. " +
            "The World Topology graph draws a tether from the center to everything Swallowed holds (Source Swallowed → Radial → Tethers), and captured debris glows brighter.\n" +
            "Preview: 60 FPS, frames 0–600.\n" +
            "力場が周りの破片を吸い込みます。Swallowed は中心から 2.5 以内に入った破片を順番と時刻つきで覚え、World Topology Graph が中心から捕まえたものすべてへ接続線を引きます。");
        var graph = root.Graph;
        graph = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == debris
                ? node with { Parameters = WritingToWorldField(node.Parameters, ["Libera.Debris"]) } : node).ToArray()
        };
        graph = GraphLayers.Ensure(graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        fields.Add("WorldFieldPublishAttractor", "Core", ("fieldName", "string", "Core"), ("radius", "float", 8d), ("strength", "float", 6d));
        fields.Add("WorldFieldCollectFields", "Pull", ("fieldName", "string", "Pull"), ("excludeSelf", "bool", false));
        fields.Add("WorldFieldCollectParticles", TethersCapturedField, ("fieldName", "string", TethersCapturedField), ("radius", "float", 2.5d),
            ("excludeSelf", "bool", false), ("memory", "bool", true), ("forget", "float", .3d), ("maxSources", "int", 512));
        var fieldGraph = fields.Graph;
        fieldGraph = fieldGraph with
        {
            Nodes = fieldGraph.Nodes.Select(node => node with
            {
                Parameters = GraphLayers.WithTags(node.Parameters, node.Name == "Core" ? ["Libera.Attractor"]
                    : node.Name == "Pull" ? ["Libera.Attractor"] : ["Libera.Debris"])
            }).ToArray()
        };
        graph = graph with { Nodes = graph.Nodes.Select(node => node.Id == fieldLayer.Id ? node with { ChildGraph = fieldGraph } : node).ToArray() };
        graph = GraphLayers.Ensure(graph, GraphLayer.Topology, out var topologyLayer);
        var topology = new Builder();
        var source = topology.Add("TopologySource", "Swallowed", (TopologyLayer.SourceParameter, "string", TethersCapturedField));
        var radial = topology.Add("TopologyRadial", "Radial", ("tailWidth", "float", .3d), ("tailAlpha", "float", .2d));
        var output = topology.Add("TopologyOutput", TethersTopology, (TopologyLayer.OutputParameter, "string", TethersTopology));
        topology.Wire(source, radial, TopologyLayer.DrawPort);
        topology.Wire(radial, output, TopologyLayer.DrawPort);
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == topologyLayer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() };
    }

    // Debris: still pieces on a sphere of radius 5. Each step adds the Pull force to the velocity
    // (with a little drag), and pieces the Field has captured glow brighter.
    private static GraphSnapshot TethersDebris()
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var spawnOut = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, spawnOut, "signal", "then");
        var shape = spawn.Emit("In a ball", "Debris ball", "Sphere", [1, 1, 1]);
        var normalized = spawn.Add("NormalizeVector3", "On the sphere");
        spawn.Wire(shape, normalized, "a", "position");
        var place = spawn.Add("MultiplyVector3", "Radius 5", ("b", "vector3", new double[] { 5, 5, 5 }));
        spawn.Wire(normalized, place, "a", "value");
        spawn.Wire(place, spawnOut, "position");
        spawn.Wire(spawn.Add("Float", "Lifetime", ("value", "float", 4d)), spawnOut, "life");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", new double[] { .12, .12 })), spawnOut, "size");
        spawn.Wire(spawn.Add("Color", "Tint", ("value", "color", new double[] { .9, .5, .2, 1 })), spawnOut, "color");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var attributes = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var pull = update.Add("CpuParticleWorldField", "Pull", ("field", "string", "Pull"));
        var swallowed = update.Add("CpuParticleWorldField", "Swallowed", ("field", "string", TethersCapturedField));
        var delta = update.Add("ScalarToVector3", "Step");
        update.Wire(attributes, delta, "a", "stepDelta");
        var impulse = update.Add("MultiplyVector3", "Force × step");
        update.Wire(pull, impulse, "a", "force");
        update.Wire(delta, impulse, "b");
        var pulled = update.Add("AddVector3", "Velocity + pull");
        update.Wire(attributes, pulled, "a", "velocity");
        update.Wire(impulse, pulled, "b");
        var drag = update.Add("MultiplyVector3", "Drag", ("b", "vector3", new double[] { .985, .985, .985 }));
        update.Wire(pulled, drag, "a");
        var motion = update.Add("CpuParticleIntegrateMotion", "Move", ("acceleration", "vector3", new double[] { 0, 0, 0 }));
        update.Wire(attributes, motion, "position", "position");
        update.Wire(drag, motion, "velocity");
        update.Wire(attributes, motion, "delta", "stepDelta");
        var glow = update.Add("Add", "Glow when captured", ("b", "float", .35d));
        update.Wire(swallowed, glow, "a", "captured");
        var rgba = update.Add("ComposeVector4", "Tint", ("r", "float", 1d), ("g", "float", .55d), ("b", "float", .25d));
        update.Wire(glow, rgba, "a");
        var color = update.Add("Vector4ToColor", "Particle color");
        update.Wire(rgba, color, "a", "value");
        var updateOut = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updateOut, "signal", "then");
        update.Wire(motion, updateOut, "position", "position");
        update.Wire(motion, updateOut, "velocity", "velocity");
        update.Wire(color, updateOut, "color");

        var particle = new Builder();
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.Add("CpuParticleSpriteDraw", "Glow");
        particle.Wire(material, draw, "material", "value");
        return particle.Graph;
    }

    private static GraphSnapshot FluidVelocity()
    {
        var root = new Builder();
        var fluid = new GpuEditorState
        {
            Fluid2D = SmokeColumn(Fluid2DPresets.Create(Fluid2DModel.Smoke, 64, 64)) with { SourceVelocityY = 1, Buoyancy = .9f },
            FluidRenderer = new(Fluid2DPresets.RendererMaterial(Fluid2DModel.Smoke), 1),
            FluidAutomaticPlane = false
        };
        root.Add("Fluid2D", "Fluid 2D smoke", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(fluid, GpuParticleEditorService.Json)));
        var particles = new GpuEditorState
        {
            Program = GpuSamples.CreateFluidVelocityParticles("Fluid 2D smoke"),
            RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) }
        };
        var gpuParticles = root.Add("GpuParticle", "Particles following fluid", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(particles, GpuParticleEditorService.Json)));
        var gpuTex = root.Add("ProceduralTexture", "Glow texture");
        var gpuMat = root.Add("ProceduralMaterial", "Glow material");
        root.Wire(gpuTex, gpuMat, "texture0", "value");
        root.WireGpu(gpuMat, gpuParticles);
        root.Comment("GpuFluidVelocity · Fluid 2D fields → GPU particles\n" +
            "The smoke runs first; it is not drawn. Particles sample its velocity and density fields: velocity moves them, density makes them glow.\n" +
            "64 × 128 cells in a box of 1 × 2 m; 400 particles per second. Preview: 60 FPS, frames 0–600. Plays on Unreal, Unity and Godot.\n" +
            "パーティクルが、描かれていない Fluid 2D の速度と密度の Field を読み、流れに乗って煙の濃い所で明るくなります。");
        return root.Graph;
    }

    // Fluid 3D (docs/design/fluid-3d.md §10): the three models, GPU particles reading the volume
    // fields, and a fluid pushed by a World Field that also publishes itself to World Fields.
    private static GraphSnapshot Fluid3D(string name)
    {
        var root = new Builder();
        var model = name switch { "Fluid3DFire" => Fluid3DModel.Combustion, "Fluid3DWater" => Fluid3DModel.Water, _ => Fluid3DModel.Smoke };
        var settings = Fluid3DPresets.Create(model);
        // The box is closed, so a source that never stops fills it.
        if (model == Fluid3DModel.Water) settings = settings with { SourceSeconds = 8 };
        var producer = root.Add("Fluid3D", name switch
        {
            "Fluid3DFire" => "Fluid 3D fire", "Fluid3DWater" => "Fluid 3D water", _ => "Fluid 3D smoke"
        }, (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(new GpuEditorState { Fluid3D = settings }, GpuParticleEditorService.Json)),
            ("fieldCell", "float", .1d), (FluidPushes.Pin, "string", name == "Fluid3DWorldField" ? "Pull" : ""));
        if (name is "Fluid3DParticles" or "Fluid3DWorldField")
        {
            var program = name == "Fluid3DParticles" ? GpuSamples.CreateVolumeVelocityParticles("Fluid 3D smoke") : GpuSamples.CreateWorldFieldSeekers("Smoke");
            var particles = root.Add("GpuParticle", name == "Fluid3DParticles" ? "Particles in the smoke" : "Particles seeking the smoke",
                (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(new GpuEditorState
                {
                    Program = program,
                    RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) }
                }, GpuParticleEditorService.Json)));
            var texture = root.Add("ProceduralTexture", "Glow texture");
            var material = root.Add("ProceduralMaterial", "Glow material");
            root.Wire(texture, material, "texture0", "value");
            root.WireGpu(material, particles);
        }
        root.Comment(name switch
        {
            "Fluid3DFire" => "Fluid3DFire · fuel burns above the ignition temperature, heats the air and leaves smoke.\n" +
                "64³ cells in a 1 m box. Preview: 60 FPS, frames 0–600. Plays on Unreal, Unity and Godot.\n" +
                "燃料が燃えて温度が上がり、煙を残す 3D の炎です。",
            "Fluid3DWater" => "Fluid3DWater · grid water: the lower 30 % of the box starts full, and a source pours in from above for 8 seconds.\n" +
                "The surface is drawn at fraction 0.5 with Fresnel and foam. Preview: 60 FPS, frames 0–600.\n" +
                "下から 3 割が水で満たされ、上から 8 秒間、水が注がれます。",
            "Fluid3DParticles" => "Fluid3DParticles · Fluid 3D fields → GPU particles\n" +
                "Particles read the smoke's volume velocity and density: the flow carries them and they glow where the smoke is dense.\n" +
                "パーティクルが Fluid 3D の速度と密度を読み、煙に乗って濃い所で明るくなります。",
            "Fluid3DWorldField" => "Fluid3DWorldField · World Fields push the fluid, and the fluid publishes itself\n" +
                "The World Field graph's Core attracts; the smoke is pushed by Pull and bends towards it. The smoke is tagged Libera.Smoke, " +
                "so the Smoke Field collects its dense cells (GPU readback, a few frames late) and the particles fly to the cloud.\n" +
                "Field が煙を引き寄せ、タグの付いた煙は World Field に公開され、パーティクルが煙に集まります。",
            _ => "Fluid3DSmoke · rising smoke in a 1 m box, 64³ cells, vorticity confinement.\n" +
                "Draw Matrix moves and scales the box. Preview: 60 FPS, frames 0–600. Plays on Unreal, Unity and Godot.\n" +
                "立ち上る 3D の煙です。"
        });
        // A fluid never idles: Unreal refuses auto-idle draining for root GPU systems.
        var graph = root.Graph with { AutoDestroyWhenIdle = false };
        if (name != "Fluid3DWorldField") return graph;
        graph = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == producer
                ? node with { Parameters = WritingToWorldField(node.Parameters, ["Libera.Smoke"]) } : node).ToArray()
        };
        graph = GraphLayers.Ensure(graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        fields.Add("WorldFieldPublishAttractor", "Core", ("fieldName", "string", "Core"), ("radius", "float", 3d), ("strength", "float", 3d),
            ("offset", "vector3", new double[] { 1.2, 0.8, 0.5 }));
        fields.Add("WorldFieldCollectFields", "Pull", ("fieldName", "string", "Pull"), ("excludeSelf", "bool", false));
        fields.Add("WorldFieldCollectParticles", "Smoke", ("fieldName", "string", "Smoke"), ("radius", "float", 1.5d),
            ("strength", "float", 2d), ("excludeSelf", "bool", false), ("maxSources", "int", 1024));
        var fieldGraph = fields.Graph;
        fieldGraph = fieldGraph with
        {
            Nodes = fieldGraph.Nodes.Select(node => node with
            {
                Parameters = GraphLayers.WithTags(node.Parameters, node.Name == "Smoke" ? ["Libera.Smoke"] : ["Libera.Attractor"])
            }).ToArray()
        };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == fieldLayer.Id ? node with { ChildGraph = fieldGraph } : node).ToArray() };
    }

    public static Task SaveAsync(Stream stream, string name)
    {
        stream.Write(Project.ProjectDocumentWriter.Project(Create(name), null, null, out _));
        return Task.CompletedTask;
    }

    internal sealed record SampleCode(Guid Card, GraphSnapshot Graph)
    {
        public string In(string name) => GroupBoundarySchema.InputPortId(Graph.Nodes.Single(node => GroupBoundarySchema.IsInput(node.Kind) && node.Name == name).Id);
        public string Out(string name) => GroupBoundarySchema.OutputPortId(Graph.Nodes.Single(node => GroupBoundarySchema.IsOutput(node.Kind) && node.Name == name).Id);
    }

    internal sealed class Builder
    {
        private readonly List<GraphNodeSnapshot> _nodes = [];
        private readonly List<GraphConnectionSnapshot> _edges = [];
        private readonly GraphBlocks _blocks = new();
        public GraphSnapshot Graph => _blocks.Build(_nodes, _edges);
        // The blocks of a particle's stage as Graph Groups; what only a stage can hold stands beside them.
        public GraphSnapshot StageInGroups => _blocks.BuildGroups(_nodes, _edges, node => node.Kind.Value is "CpuParticleStageEvent" or "CpuParticleEmitterInput" or "CpuParticleAttributesInput" or "CpuParticleAttributesOutput" or "CpuParticleSpawnIndex" ||
            CpuParticleSchema.IsBoundary(node.Kind) || node.GroupAsset is not null);
        // From here on, new nodes belong to this block (#358). A name used before goes on with that block.
        public void Block(string title, string text = "") => _blocks.Begin(title, text);
        // The picture of the current block, in the corner of its frame.
        public void Picture(byte[] png) => _blocks.Picture(png);
        public Guid Add(string kind, string name, params (string Id, string Type, object Value)[] values)
        {
            var definition = GraphNodeDefinition.All.Single(item =>
                item.Kind.Value == kind || (item.TypeName == kind && item.Namespace == "LiberaFx"));
            var id = Guid.NewGuid(); var index = _nodes.Count;
            _nodes.Add(RenderGraphSchema.WithDefault(new(id, definition.Kind, name, index % 4 * 300, index / 4 * 210,
                definition.PortType, definition.PortCategory, Parameters: values.Select(value =>
                    new NodeParameterSnapshot(value.Id, value.Type, value.Value is JsonElement element
                        ? element.Clone() : JsonSerializer.SerializeToElement(value.Value))).ToArray())));
            _blocks.Take(id);
            return id;
        }
        // #192: Emit from Shape with a shape of its own, called shapeName (SampleShapes.Emit). The place is its "position" output.
        public Guid Emit(string name, string shapeName, string shape, double[] half, double[]? offset = null, bool follow = false, bool standing = false) =>
            Add(EmitShapes.NodeKind, name, SampleShapes.Emit(shapeName, shape, half, offset, follow, standing));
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
        // The same for a large picture that is divided into blocks.
        public Guid AddProcedural(string kind, string name, (ProceduralRecipe Recipe, PictureSteps Steps) picture)
        {
            var id = AddProcedural(kind, name, picture.Recipe);
            _nodes[^1] = picture.Steps.Framed(_nodes[^1]);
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
            _blocks.Take(module.Node.Id);
            return module;
        }
        public void Change(Guid id, Func<GraphNodeSnapshot, GraphNodeSnapshot> change)
        {
            var index = _nodes.FindIndex(node => node.Id == id);
            _nodes[index] = change(_nodes[index]);
        }
        public Guid AddChild(string kind, string name, GraphSnapshot child,
            params (string Id, string Type, object Value)[] values)
        {
            var id = Add(kind, name, values); _nodes[^1] = _nodes[^1] with { ChildGraph = child }; return id;
        }
        /// <summary>A Code node (#612): its pins are named as in the text. A text with a mistake is a mistake of the sample.</summary>
        public SampleCode AddCode(string name, string text)
        {
            var card = AddChild("GraphGroup", name, new GraphSnapshot([], []));
            var read = Converter.Language.CodeText.Read(text, card);
            if (read.HasMistakes) throw new InvalidOperationException($"{name}: " + string.Join("; ", read.Problems.Select(problem => $"line {problem.Line}: {problem.Message}")));
            _nodes[^1] = _nodes[^1] with { ChildGraph = read.Graph };
            return new(card, read.Graph);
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
            foreach (var node in cards.Nodes) _blocks.Take(node.Id);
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
        // A maths node that takes the type of its wires, as the editor makes it: a number times a vector needs no node between.
        public Guid AddMath(string kind, string name)
        {
            var id = Add(kind, name);
            _nodes[^1] = _nodes[^1] with { IsPolymorphic = true };
            return id;
        }
        public void Wire(Guid source, Guid target, string? input, string? output = null) =>
            _edges.Add(new(source, target, input, output));
        // #155: a Direct Draw whose Direct Ribbon Renderer card has these values (its ◆ topology, texture, width...).
        public Guid DirectRibbon(string name, params (string Id, string Type, object Value)[] values)
        {
            var card = new Builder();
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
            var spawn = new Builder();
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

            var update = new Builder();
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

            var particle = new Builder();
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

    // A sample's Field source: its tags, and Write to World Field on (off by default).
    internal static IReadOnlyList<NodeParameterSnapshot> WritingToWorldField(IReadOnlyList<NodeParameterSnapshot>? parameters,
        IReadOnlyList<string> tags) =>
        [.. GraphLayers.WithTags(parameters, tags)!.Where(parameter => parameter.Id != LiberaFx.Converter.Cpu.WorldFieldTable.WriteParameter),
            new NodeParameterSnapshot(LiberaFx.Converter.Cpu.WorldFieldTable.WriteParameter, "bool", System.Text.Json.JsonSerializer.SerializeToElement(true))];
}
