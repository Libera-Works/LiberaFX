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
    public const string ParticlePointSet = "Trail";
    public static IReadOnlyList<string> Names { get; } =
        ["CpuRadial", "CpuFountain", "CpuMeshSurface", "CpuParticlePoints", "CpuPointSetField", "CpuPointSetTopology", "CpuPointSetFieldTopology", PointSetRingsName, SharedChandelierName, SharedChainsName, "GpuCurl100k", "GpuCurlTurbulence", "GpuFluidVelocity", "CpuRibbonGlow", "CpuTopologyRibbons", "FieldTethers", "FieldExplosion", "FieldImplodeExplode", "FieldPlasmaBall", "FieldActorSwarm", "FieldNoiseSphere", "FieldVortexPuff", "FieldSmokeSwirl", "FieldWebLines", "FieldSdfCrawl", "FieldFluidCarry", "FieldParticleVortex", "FieldParentExplosion", "FluidSmoke", "FluidInk", "FluidWater", "FluidShallowWater", "FluidFire", "FluidWind", "Fireworks",
            "Fluid3DSmoke", "Fluid3DFire", "Fluid3DWater", "Fluid3DParticles", "Fluid3DWorldField", LitSmokeName, LitExplosionName, "CpuCurveSweep", "CpuPointAttributes", FireBreathName, LightningStrikeName, LightningStrikeToonName, LightningStrikeInkName, "CpuLogoMorph",
            "CpuConstraintRope", "CpuConstraintCloth", ClothOnBallName, RubberBandName, "CpuMetaball", "GpuMetaball", "DirectMetaball", "HitFlash", PointFileName,
            "DistortionShockwave", "DistortionTrailFade", CpuTrailLights, RibbonFacingName,
            "CpuEventRainSplash", PointSetFireworksName, "GpuFireworks",
            CameraRainVolume, CameraSnowFollow, CameraDustAhead, GpuCameraSnowFollow, GpuCameraDustAhead, TextBurstName, TextRevealName,
            .. GlowTrailNames, .. ReferenceNames, .. CollideNames, CpuDriftHome, GpuDecalSplats, GpuStandardModules,
            ElementHitsName, BulletHellName, PetalsName, TornadoName, VineName, SplineBeamName, RibbonDustName, PointSetBandName, DroneShowName, DroneShowBreakName, HitMarkName, HitMarkFireName, HitMarkCriticalName, HitShieldName, DarkFlameName, ToonFlameName, OneByOneName, ButterfliesName];

    public static GraphSnapshot Create(string name) => Place(CreateAuthored(name), name);

    /// <summary>Places the graph at the owner and lays it out, as every bundled sample is.</summary>
    internal static GraphSnapshot Place(GraphSnapshot graph, string name) => Services.Project.SnapshotLayout.ArrangeAll(SampleOwnerWiring.Wire(graph, name));

    /// <summary>The sample before <see cref="SampleOwnerWiring"/> places it at the owner.</summary>
    internal static GraphSnapshot CreateAuthored(string name)
    {
        if (!Names.Contains(name, StringComparer.Ordinal)) throw new ArgumentException("Unknown particle/fluid sample.", nameof(name));
        if (name is "CpuMetaball" or "GpuMetaball" or "DirectMetaball") return Metaball(name);
        if (name == "HitFlash") return HitFlash();
        if (name == ElementHitsName) return ElementHits(); // #257
        if (name == BulletHellName) return BulletHell(); // #257
        if (name == GpuDecalSplats) return GpuDecal();
        if (name == GpuStandardModules) return GpuModules();
        if (name.StartsWith("Reference", StringComparison.Ordinal)) return Reference(name);
        if (name == "DistortionShockwave") return DistortionShockwave();
        if (name == "DistortionTrailFade") return DistortionTrailFade();
        if (name == RibbonFacingName) return RibbonFacing();
        if (GlowTrailNames.Contains(name, StringComparer.Ordinal)) return GlowTrails(name);
        if (name == CpuTrailLights) return TrailLights(); // #150
        if (name == "Fireworks") return Fireworks();
        if (name == HitMarkName) return HitMark(); // #354
        if (name == HitMarkFireName) return HitMarkFire();
        if (name == HitMarkCriticalName) return HitMarkCritical();
        if (name == HitShieldName) return HitShield(); // #348
        if (name == TextBurstName) return TextBurst(); // #116
        if (name is DroneShowName or DroneShowBreakName) return DroneShow(name == DroneShowBreakName);
        if (name is CameraRainVolume or CameraSnowFollow or CameraDustAhead) return Weather(name);
        if (name is GpuCameraSnowFollow or GpuCameraDustAhead) return WeatherGpu(name);
        if (name == "GpuFluidVelocity") return FluidVelocity();
        if (name == "CpuRibbonGlow") return RibbonGlow();
        if (name == "CpuTopologyRibbons") return TopologyRibbons();
        if (name == "FieldTethers") return FieldTethers();
        if (name == "FieldExplosion") return FieldExplosion();
        if (name == "FieldImplodeExplode") return FieldImplodeExplode();
        if (name == "FieldPlasmaBall") return FieldPlasmaBall();
        if (name == "FieldActorSwarm") return FieldActorSwarm();
        if (name == CpuDriftHome) return DriftHome();
        if (name == "FieldNoiseSphere") return FieldNoiseSphere();
        if (name == "FieldVortexPuff") return FieldVortexPuff();
        if (name == "FieldSmokeSwirl") return FieldSmokeSwirl();
        if (name == "FieldWebLines") return FieldWebLines();
        if (name == "FieldSdfCrawl") return FieldSdfCrawl();
        if (name == "FieldFluidCarry") return FieldFluidCarry();
        if (name == "FieldParticleVortex") return FieldParticleVortex();
        if (name == "FieldParentExplosion") return FieldParentExplosion();
        if (name == "FluidWind") return FluidWind();
        if (name == "CpuPointSetField") return PointSetField();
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
        if (name is DarkFlameName or ToonFlameName) return Flame(name == ToonFlameName);
        if (name == FireBreathName) return FireBreath();
        if (name is LightningStrikeName or LightningStrikeToonName or LightningStrikeInkName) return LightningStrike(name);
        if (name == SplineBeamName) return SplineBeam();
        if (name == RibbonDustName) return RibbonDust();
        if (name == PointSetBandName) return PointSetBand();
        if (name == SharedChandelierName) return SharedChandelier();
        if (name == SharedChainsName) return SharedChains();
        if (name == PointSetFireworksName) return PointSetFireworks();
        if (name == "CpuEventRainSplash") return EventPointsSample(fireworks: false);
        if (name == "GpuFireworks") return GpuWillow(); // #212
        if (CollideNames.Contains(name, StringComparer.Ordinal)) return Collide(name);
        if (name == "CpuPointSetFieldTopology") return PointSetFieldTopology();
        if (name is LitSmokeName or LitExplosionName) return LitFluid3D(name);
        if (name.StartsWith("Fluid3D", StringComparison.Ordinal)) return Fluid3D(name);
        var root = new Builder();
        if (name is "CpuRadial" or "CpuFountain" or "CpuMeshSurface")
        {
            root.System(name == "CpuFountain", name == "CpuFountain" ? 0 : 256,
                name == "CpuFountain" ? 300 : 0, 3, [0.2, 0.65, 1, 1], pointSet: name == "CpuMeshSurface" ? MeshSurfacePointSet : null);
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
        else if (name == "CpuParticlePoints")
        {
            // Particle Points (#103): the Sparks fountain's live particles become the Point Set "Trail"; Echo
            // emits from its points (one frame late), flying on along each spark's direction of travel.
            root.System(true, 0, 120, 2, [1, .55, .15, 1], name: "Sparks");
            root.System(false, 0, 240, .8, [.3, .7, 1, 1], pointSet: ParticlePointSet, pointSetDomain: "vertex", name: "Echo", size: .08);
            var attributes = new Builder();
            var points = attributes.Add(PointSetTable.ParticlesKind, "Spark points", ("system", "string", "Sparks"));
            var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", ParticlePointSet));
            attributes.Wire(points, output, "model", "points");
            root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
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
                    "FluidWater" => Fluid2DModel.FreeSurface,
                    "FluidShallowWater" => Fluid2DModel.ShallowWater,
                    "FluidFire" => Fluid2DModel.Combustion,
                    _ => Fluid2DModel.Smoke
                };
                var fluid = Fluid2DPresets.Create(model);
                if (name == "FluidInk") fluid = fluid with
                {
                    ColorR = .12f, ColorG = .3f, ColorB = 1, Buoyancy = 0,
                    SourceVelocityY = .8f, Vorticity = .4f, DensityDissipation = .05f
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
        }
        // The two starters show the two ways a particle is born (cpu-particles.md#continuous-or-burst):
        // CpuFountain only by Emitter Rate, CpuRadial only by Emission Start → Initial Burst.
        root.Comment(name == "GpuCurlTurbulence"
            ? "GpuCurlTurbulence · X right / Y up / Z forward · metres\n" +
              "Curl Noise moves the particles; Turbulence varies its strength.\n" +
              "Capacity 4,096; 240 particles per second. Preview: 60 FPS, frames 0–1200.\n" +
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
            : name + " · X right / Y up / Z forward · metres\n" +
            "CPU samples use a generated radial glow texture; no image import is required.\n" +
            "GPU Curl: capacity 100,000; particles fill gradually. Fluid2D: edit typed Flow controls.\n" +
            "Suggested preview: 60 FPS, frames 0–1200.\n" +
            "Yアップ・メートル単位。CPUは生成グロー画像を使用。GPU/フルイドは実GPUの接続先で確認してください。");
        // A fluid never idles: Unreal refuses auto-idle draining for root GPU systems.
        return name.StartsWith("Fluid", StringComparison.Ordinal) ? root.Graph with { AutoDestroyWhenIdle = false } : root.Graph;
    }

    // World Field, ribbon shape (#82): sparks glow while they drift near a particle stream.
    private static GraphSnapshot RibbonGlow()
    {
        var root = new Builder();
        root.System(true, 0, 90, 1.6, [.35, .7, 1, 1], launch: true, name: "Ribbon stream", size: .06);
        root.System(false, 0, 60, 3, [1, .75, .3, 1], name: "Sparks", worldFieldRead: RibbonGlowField);
        root.Comment("CpuRibbonGlow · World Field (ribbon) → CPU particles\n" +
            "The blue stream is tagged Libera.Trail. The World Field graph's Stream collects Libera.Trail particles as a ribbon (consecutive particles joined) within 0.8, including this effect. Each spark reads it and glows while it is near the stream.\n" +
            "Open the World Field graph and Sparks → Update. Preview: 60 FPS, frames 0–600.\n" +
            "青い流れには Libera.Trail タグ。World Field グラフ の Stream がそれをパーティクルをつないだリボンとして集め、火花は近くにいる間だけ明るく光ります。");
        var graph = root.Graph;
        graph = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Name == "Ribbon stream"
                ? node with { Parameters = WritingToWorldField(node.Parameters, ["Libera.Trail"]) } : node).ToArray()
        };
        graph = GraphLayers.Ensure(graph, GraphLayer.Field, out var container);
        var fields = new Builder();
        fields.Add("WorldFieldCollectParticles", "Stream", ("fieldName", "string", RibbonGlowField), ("radius", "float", .8d),
            ("excludeSelf", "bool", false), ("shape", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e15", 1), ("maxSources", "int", 4096));
        var child = fields.Graph;
        child = child with
        {
            Nodes = child.Nodes.Select(node => node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libera.Trail"]) }).ToArray()
        };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == container.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    private const string RibbonGlowField = "Stream";
    public const string PointSetFieldName = "Body";

    // Attribute → Field → particles (#103): the sphere's points, tagged Libera.Body on its Point Set Output, are
    // collected by the Field "Body"; the fountain's sparks glow while they pass through the sphere's shell.
    private static GraphSnapshot PointSetField()
    {
        var root = new Builder();
        root.System(true, 0, 160, 1.6, [1, .6, .25, 1], name: "Sparks", worldFieldRead: PointSetFieldName);
        root.Comment("CpuPointSetField · Attribute Graph → World Field → CPU particles\n" +
            "The Attribute Graph names a procedural sphere as the Point Set Body and tags it Libera.Body (the Tags… button on its Point Set Output card). The World Field graph's Body collects Libera.Body points within 0.4. The sparks glow while they cross the sphere's shell.\n" +
            "Attribute Graph の球を Point Set「Body」にして Libera.Body タグを付けます（Point Set Output カードの「タグ…」ボタン）。World Field グラフの Body がその点を 0.4 以内で集め、火花は球の殻を通る間だけ光ります。");
        var attributes = new Builder();
        var mesh = attributes.AddProcedural("ProceduralModel", "Body sphere", new ProceduralRecipe { Shape = 11, Size = [2, 2, 2], SegmentsU = 24, SegmentsV = 12 });
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", PointSetFieldName));
        attributes.Wire(mesh, output, "model", "value");
        var attributeGraph = attributes.Graph;
        attributeGraph = attributeGraph with
        {
            Nodes = attributeGraph.Nodes.Select(node => node.Id == output ? node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libera.Body"]) } : node).ToArray()
        };
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributeGraph);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var container);
        var fields = new Builder();
        fields.Add("WorldFieldCollectParticles", PointSetFieldName, ("fieldName", "string", PointSetFieldName), ("radius", "float", .4d),
            ("excludeSelf", "bool", false), ("maxSources", "int", 4096));
        var child = fields.Graph;
        child = child with
        {
            Nodes = child.Nodes.Select(node => node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libera.Body"]) }).ToArray()
        };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == container.Id ? node with { ChildGraph = child } : node).ToArray() };
    }

    public const string PointSetTopologyShell = "Shell";
    public const string PointSetTopologyName = "Web";
    public const string PointSetTopologyLines = "Web Lines";

    // Attribute → Topology → particles (#103): the sphere's points (Point Set "Shell") are joined to their nearest
    // neighbours by a Spatial rule (topology "Web", drawn by a Direct Ribbon Renderer); Topology Points turn those lines back
    // into a Point Set ("Web Lines"), and the sparks are born evenly along them.
    // more: FieldWebLines adds its dust and its own guide in place of this guide.
    private static GraphSnapshot PointSetTopology(Action<Builder>? more = null)
    {
        var root = new Builder();
        root.System(false, 0, 120, 1.2, [.55, .85, 1, 1], pointSet: PointSetTopologyLines, name: "Sparks", size: .06);
        root.DirectRibbon(PointSetTopologyName, (TopologyLayer.DrawParameter, "string", PointSetTopologyName),
            ("width", "float", .02d),
            ("tint", "vector4", new[] { .35, .6, 1, .8 }));
        if (more is not null) more(root);
        else root.Comment("CpuPointSetTopology · Attribute Graph → Topology → CPU particles\n" +
            "The Attribute Graph names a procedural sphere as the Point Set Shell. The Topology graph joins each Shell point to its nearest neighbours (Spatial) as the topology Web, which the Direct Ribbon Renderer draws. Topology Points turn Web back into the Point Set Web Lines, and the sparks are born evenly along those lines.\n" +
            "Attribute Graph の球を Point Set「Shell」にします。Topology グラフが Shell の各点を近い点とつなぎ（Spatial）、トポロジー「Web」として Direct Ribbon Renderer が描きます。Topology Points が Web を Point Set「Web Lines」に戻し、火花はその線に沿って均等に生まれます。");
        var attributes = new Builder();
        var mesh = attributes.AddProcedural("ProceduralModel", "Shell sphere", new ProceduralRecipe { Shape = 11, Size = [2, 2, 2], SegmentsU = 16, SegmentsV = 8 });
        var shell = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", PointSetTopologyShell));
        attributes.Wire(mesh, shell, "model", "value");
        var lines = attributes.Add(PointSetTable.TopologyKind, "Web as points", ("topology", "string", PointSetTopologyName));
        var linesOut = attributes.Add(PointSetTable.OutputKind, "Point Set (lines)", ("name", "string", PointSetTopologyLines));
        attributes.Wire(lines, linesOut, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        var topology = new Builder();
        var source = topology.Add("TopologySource", PointSetTopologyShell, (TopologyLayer.SourceParameter, "string", PointSetTopologyShell));
        var rule = topology.Add("TopologySpatial", "Nearest neighbours", ("radius", "float", .5d), ("maxNeighbors", "int", 3));
        var output = topology.Add("TopologyOutput", PointSetTopologyName, (TopologyLayer.OutputParameter, "string", PointSetTopologyName));
        topology.Wire(source, rule, TopologyLayer.DrawPort);
        topology.Wire(rule, output, TopologyLayer.DrawPort);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() };
    }

    public const string PointSetFieldTopologySeeds = "Seeds";
    public const string PointSetFieldTopologyTorus = "Torus";
    public const string PointSetFieldTopologyName = "Lattice";
    public const string PointSetFieldTopologyLines = "Lattice Lines";

    // Attribute → Field → Topology → particles (#103): a torus's points, tagged Libera.Seeds, are remembered by the
    // Field "Seeds"; the Topology graph joins what Seeds holds (Spatial, topology "Lattice", drawn by a Direct Ribbon Renderer);
    // Topology Points turn Lattice into the Point Set "Lattice Lines", and the sparks are born along it.
    private static GraphSnapshot PointSetFieldTopology()
    {
        var root = new Builder();
        root.System(false, 0, 140, 1.2, [1, .7, .35, 1], pointSet: PointSetFieldTopologyLines, name: "Sparks", size: .06);
        root.DirectRibbon(PointSetFieldTopologyName, (TopologyLayer.DrawParameter, "string", PointSetFieldTopologyName),
            ("width", "float", .02d),
            ("tint", "vector4", new[] { 1, .55, .25, .8 }));
        root.Comment("CpuPointSetFieldTopology · Attribute Graph → World Field → Topology → CPU particles\n" +
            "The Attribute Graph names a procedural torus as the Point Set Torus and tags it Libera.Seeds. The World Field graph's Seeds remembers the Libera.Seeds points within 3 of the effect. The Topology graph joins what Seeds holds to its nearest neighbours as the topology Lattice, which the Direct Ribbon Renderer draws. Topology Points turn Lattice into the Point Set Lattice Lines, and the sparks are born along it.\n" +
            "Attribute Graph のトーラスを Point Set「Torus」にして Libera.Seeds タグを付けます。World Field グラフの Seeds がエフェクトから 3 以内の Libera.Seeds の点を覚えます。Topology グラフが Seeds の中身を近い点とつなぎ、トポロジー「Lattice」として Direct Ribbon Renderer が描きます。Topology Points が Lattice を Point Set「Lattice Lines」にし、火花はそれに沿って生まれます。");
        var attributes = new Builder();
        var mesh = attributes.AddProcedural("ProceduralModel", "Seed torus", new ProceduralRecipe { Shape = 7, Size = [2, .6f, 2], SegmentsU = 24, SegmentsV = 8 });
        var seeds = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", PointSetFieldTopologyTorus));
        attributes.Wire(mesh, seeds, "model", "value");
        var lines = attributes.Add(PointSetTable.TopologyKind, "Lattice as points", ("topology", "string", PointSetFieldTopologyName));
        var linesOut = attributes.Add(PointSetTable.OutputKind, "Point Set (lines)", ("name", "string", PointSetFieldTopologyLines));
        attributes.Wire(lines, linesOut, "model", "points");
        var attributeGraph = attributes.Graph;
        attributeGraph = attributeGraph with
        {
            Nodes = attributeGraph.Nodes.Select(node => node.Id == seeds ? node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libera.Seeds"]) } : node).ToArray()
        };
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributeGraph);
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        fields.Add("WorldFieldCollectParticles", PointSetFieldTopologySeeds, ("fieldName", "string", PointSetFieldTopologySeeds), ("radius", "float", 3d),
            ("excludeSelf", "bool", false), ("memory", "bool", true), ("forget", "float", 0d), ("maxSources", "int", 1024));
        var fieldGraph = fields.Graph;
        fieldGraph = fieldGraph with
        {
            Nodes = fieldGraph.Nodes.Select(node => node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libera.Seeds"]) }).ToArray()
        };
        graph = graph with { Nodes = graph.Nodes.Select(node => node.Id == fieldLayer.Id ? node with { ChildGraph = fieldGraph } : node).ToArray() };
        var topology = new Builder();
        var source = topology.Add("TopologySource", PointSetFieldTopologySeeds, (TopologyLayer.SourceParameter, "string", PointSetFieldTopologySeeds));
        var rule = topology.Add("TopologySpatial", "Nearest neighbours", ("radius", "float", .6d), ("maxNeighbors", "int", 2));
        var output = topology.Add("TopologyOutput", PointSetFieldTopologyName, (TopologyLayer.OutputParameter, "string", PointSetFieldTopologyName));
        topology.Wire(source, rule, TopologyLayer.DrawPort);
        topology.Wire(rule, output, TopologyLayer.DrawPort);
        graph = GraphLayers.Ensure(graph, GraphLayer.Topology, out var layer);
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() };
    }

    // #91: one CPU particle system per particle topology rule, side by side, each drawn by its own
    // Direct Ribbon Renderer. Every system emits from the owner plus a sideways offset (Owner Matrix x Transform).
    private static GraphSnapshot TopologyRibbons()
    {
        var root = new Builder();
        var owner = root.Add(OwnerMatrixLowering.KindName, "Owner Matrix");
        var topology = new Builder();
        (string Name, string Rule, (string Id, string Type, object Value)[] Values, double[] Color, bool Fountain)[] rows =
        [
            ("Chain", "TopologyChain", [("maxSegment", "float", 1.5d)], [.35, .75, 1, 1], true),
            ("Trail", "TopologyTrail", [("points", "int", 24), ("maxAge", "float", .6d)], [1, .6, .25, 1], true),
            ("Spatial", "TopologySpatial", [("radius", "float", .9d), ("maxNeighbors", "int", 3)], [.55, 1, .45, 1], false),
            ("Shortest Path", "TopologyShortestPath", [("radius", "float", 1.2d)], [1, .4, .85, 1], false),
            ("Propagation", "TopologyPropagation", [("radius", "float", 1d)], [1, .9, .35, 1], false)
        ];
        for (var index = 0; index < rows.Length; index++)
        {
            var row = rows[index];
            var system = root.System(row.Fountain, 0, row.Fountain ? 40 : 30, row.Fountain ? 1.6 : 2.5, row.Color, name: row.Name, size: .08).Node;
            root.SetParameter(system, TopologyLayer.ProducerParameter, "string", row.Name);
            var offset = root.Add("Transform", row.Name + " offset", ("position", "vector3", new double[] { (index - 2) * 4d, 0, 0 }));
            var placed = root.Add("MatrixMultiply", row.Name + " emitter");
            root.Wire(owner, placed, "parent", "value");
            root.Wire(offset, placed, "local", "value");
            root.Wire(placed, system, "emitterMatrix", "value");
            var ribbon = row.Name + " ribbon";
            root.DirectRibbon(ribbon, (TopologyLayer.DrawParameter, "string", ribbon),
                ("width", "float", .05d),
                ("tint", "vector4", new[] { row.Color[0], row.Color[1], row.Color[2], .9 }));
            var source = topology.Add("TopologySource", row.Name, (TopologyLayer.SourceParameter, "string", row.Name));
            var rule = topology.Add(row.Rule, row.Name + " rule", row.Values);
            var output = topology.Add("TopologyOutput", ribbon, (TopologyLayer.OutputParameter, "string", ribbon));
            topology.Wire(source, rule, TopologyLayer.DrawPort);
            topology.Wire(rule, output, TopologyLayer.DrawPort);
        }
        root.Comment("CpuTopologyRibbons · one particle topology rule per system\n" +
            "Left to right: Chain (birth order), Trail (each particle's past positions), Spatial (nearby particles), " +
            "Shortest Path and Propagation. Open the World Topology graph to compare the rules; each Direct Ribbon Renderer names its topology.\n" +
            "Preview: 60 FPS, frames 0–600.\n" +
            "左から Chain・Trail・Spatial・Shortest Path・Propagation。World Topology グラフで規則を比べられます。");
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Topology, out var layer);
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = topology.Graph } : node).ToArray() };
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
            "力場が周りの破片を吸い込みます。Swallowed は中心から 2.5 以内に入った破片を順番と時刻つきで覚え、World Topology グラフ が中心から捕まえたものすべてへ接続線を引きます。");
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
        var draw = particle.Add("CpuParticleSpriteDraw", "Glow", ("assetPath", "string", ""),
            ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0));
        particle.Wire(material, draw, "material", "value");
        return particle.Graph;
    }

    private static GraphSnapshot FluidVelocity()
    {
        var root = new Builder();
        var fluid = new GpuEditorState
        {
            Fluid2D = Fluid2DPresets.Create(Fluid2DModel.Smoke, 64, 64),
            FluidRenderer = new(Fluid2DPresets.RendererMaterial(Fluid2DModel.Smoke), 1),
            FluidAutomaticPlane = false
        };
        var producer = root.Add("Fluid2D", "Fluid 2D smoke", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(fluid, GpuParticleEditorService.Json)));
        var particles = new GpuEditorState
        {
            Program = GpuSamples.CreateFluidVelocityParticles(producer),
            RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) }
        };
        var gpuParticles = root.Add("GpuParticle", "Particles following fluid", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(particles, GpuParticleEditorService.Json)));
        var gpuTex = root.Add("ProceduralTexture", "Glow texture");
        var gpuMat = root.Add("ProceduralMaterial", "Glow material");
        root.Wire(gpuTex, gpuMat, "texture0", "value");
        root.WireGpu(gpuMat, gpuParticles);
        root.Comment("GpuFluidVelocity · Fluid 2D fields → GPU particles\n" +
            "The smoke runs first. Particles sample its velocity and density fields: velocity moves them, density makes them glow.\n" +
            "64 × 64 cells; 100 particles per second. Preview: 60 FPS, frames 0–600. Plays on Unreal, Unity and Godot.\n" +
            "パーティクルが Fluid 2D の速度と密度の Field を読み、流れに乗って煙の濃い所で明るくなります。");
        return root.Graph;
    }

    // Fluid 3D (docs/design/fluid-3d.md §10): the three models, GPU particles reading the volume
    // fields, and a fluid pushed by a World Field that also publishes itself to World Fields.
    private static GraphSnapshot Fluid3D(string name)
    {
        var root = new Builder();
        var model = name switch { "Fluid3DFire" => Fluid3DModel.Combustion, "Fluid3DWater" => Fluid3DModel.Water, _ => Fluid3DModel.Smoke };
        var settings = Fluid3DPresets.Create(model);
        if (name == "Fluid3DWorldField")
            settings = settings with { WorldForces = [new FluidWorldForce { Field = "Pull", Output = FluidWorldForceOutput.Force, Strength = 1 }] };
        var producer = root.Add("Fluid3D", name switch
        {
            "Fluid3DFire" => "Fluid 3D fire", "Fluid3DWater" => "Fluid 3D water", _ => "Fluid 3D smoke"
        }, (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(new GpuEditorState { Fluid3D = settings }, GpuParticleEditorService.Json)),
            ("fieldCell", "float", .1d));
        if (name is "Fluid3DParticles" or "Fluid3DWorldField")
        {
            var program = name == "Fluid3DParticles" ? GpuSamples.CreateVolumeVelocityParticles(producer) : GpuSamples.CreateWorldFieldSeekers("Smoke");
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
            "Fluid3DWater" => "Fluid3DWater · grid water: the lower 30 % of the box starts full and a source pours in from above.\n" +
                "The surface is drawn at fraction 0.5 with Fresnel and foam. Preview: 60 FPS, frames 0–600.\n" +
                "下から 3 割が水で満たされ、上から水が注がれます。",
            "Fluid3DParticles" => "Fluid3DParticles · Fluid 3D fields → GPU particles\n" +
                "Particles read the smoke's volume velocity and density: the flow carries them and they glow where the smoke is dense.\n" +
                "パーティクルが Fluid 3D の速度と密度を読み、煙に乗って濃い所で明るくなります。",
            "Fluid3DWorldField" => "Fluid3DWorldField · World Fields push the fluid, and the fluid publishes itself\n" +
                "The World Field graph's Core attracts; the smoke reads Pull as a World force and bends towards it. The smoke is tagged Libera.Smoke, " +
                "so the Smoke Field collects its dense cells (GPU readback, a few frames late) and the particles fly to the cloud.\n" +
                "フィールドが煙を引き寄せ、タグの付いた煙は World Field に公開され、パーティクルが煙に集まります。",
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
        var graph = Create(name);
        var state = Guid.NewGuid();
        var document = new LiberaFxProjectDocument
        {
            FormatVersion = LiberaFx.Models.FormatVersions.Project,
            AutoDestroyWhenIdle = graph.AutoDestroyWhenIdle,
            Nodes = graph.Nodes.Select(node => new LiberaFxProjectNode(node.Id, node.Name, node.Kind.Value,
                node.X, node.Y, node.Curve, node.ChildGraph, node.Parameters)).ToList(),
            Connections = graph.Connections.Select(edge => new LiberaFxProjectConnection(edge.SourceNodeId,
                edge.TargetNodeId, edge.TargetPortId, edge.SourcePortId)).ToList(),
            History = new(state, state, Guid.NewGuid(), 1, [new(state, null, null, name, "Main", false, graph)])
        };
        return JsonSerializer.SerializeAsync(stream, document, new JsonSerializerOptions
        { WriteIndented = true, Converters = { new JsonStringEnumConverter() } });
    }

    internal sealed class Builder
    {
        private readonly List<GraphNodeSnapshot> _nodes = [];
        private readonly List<GraphConnectionSnapshot> _edges = [];
        private readonly GraphBlocks _blocks = new();
        public GraphSnapshot Graph => _blocks.Build(_nodes, _edges);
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
            var module = LiberaFx.Services.Assets.StandardModuleInstance.Create(moduleId, Guid.NewGuid(), name, 0, 0, settings);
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
            bool colorFromPointSet = false)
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
                var horizontal = spawn.Add("MultiplyVector3", "Horizontal spread", ("b", "vector3",
                    launch ? new double[] { 0, 0, 0 } : new double[] { .7, 0, .7 }));
                spawn.Wire(random, horizontal, "a", "value");
                direction = spawn.Add("AddVector3", "Upward velocity", ("b", "vector3",
                    new double[] { 0, launch ? 6 : 5, 0 }));
                spawn.Wire(horizontal, direction, "a");
            }
            else
            {
                var normalized = spawn.Add("NormalizeVector3", "Sphere direction");
                spawn.Wire(pointSet is not null ? attributes : random, normalized, "a", pointSet is not null ? "Normal" : "value");
                direction = spawn.Add("MultiplyVector3", "Outward speed", ("b", "vector3", new double[] { 3, 3, 3 }));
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
                new double[] { 0, launch ? -3 : fountain ? -9.81 : -1.5, 0 }));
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
            var drawId = particle.Add("CpuParticleSpriteDraw", "Procedural glow", ("assetPath", "string", ""),
                ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0));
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
