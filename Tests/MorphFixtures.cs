using System.Globalization;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using static LiberaFx.Services.Samples.ParticleSamples;

namespace LiberaFx.Tests;

// The morphs that were samples until #368 and are test graphs now (the sample is CpuLogoMorph):
// #101 PointSetMorph: one particle per point of a sphere (Point Set Count into the burst), born on point i (Index =
// Particle ID) and arriving on the matching point of a torus (the same Index, Fit to the sphere, so the 325 sphere points
// spread over the torus's points). Arrive Progress blends the colour from blue to orange. GpuPointSetMorph does it in kernels.
// #102 GpuLogoMorph: CpuLogoMorph on GPU particles.
internal static class MorphFixtures
{
    internal const string MorphFromPointSet = "MorphFrom", MorphToPointSet = "MorphTo";
    internal const double MorphArrivalSeconds = 2.5;

    internal static GraphSnapshot PointSetMorph()
    {
        var root = new Builder();
        root.Comment("PointSetMorph · Attribute Graph (two Point Sets) → Emission (Point Set Count) → Spawn (Target) → Update (Arrive)\n" +
            "Emission: Point Set Count of MorphFrom feeds the burst, so one particle is born per sphere point. Spawn: Point Set Sample picks point i of MorphFrom (Index = Particle ID) for the position, and point i of MorphTo with Index mode Fit to MorphFrom for the Target. Update: Arrive moves each particle onto its Target in 2.5 s and its Progress blends the colour. Change either shape in the Attribute Graph to morph between other forms.\n" +
            "Emission: MorphFrom の Point Set Count を Burst につなぎ、球の点の数だけ粒が生まれます。Spawn: Point Set Sample が MorphFrom の i 番目の点（Index = Particle ID）を位置に、MorphTo の i 番目の点（番号の扱い = MorphFrom に合わせる）を Target にします。Update: Arrive が 2.5 秒で Target に運び、Progress で色を移します。Attribute Graph の形を変えると、別の形どうしのモーフになります。");

        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var spawnOut = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, spawnOut, "signal", "then");
        var id = spawn.Add("CpuParticleId", "Particle ID");
        var emitter = spawn.Add("CpuParticleEmitterInput", "Emitter input");
        var from = spawn.Add("PointSetSample", "Point i of the sphere", ("pointSet", "string", MorphFromPointSet), ("domain", "string", "vertex"));
        var to = spawn.Add("PointSetSample", "Matching point of the torus", ("pointSet", "string", MorphToPointSet), ("domain", "string", "vertex"),
            ("indexMode", "string", "fit"), ("fitTo", "string", MorphFromPointSet));
        spawn.Wire(id, from, "index", "value");
        spawn.Wire(id, to, "index", "value");
        var fromRead = spawn.Add("PointSetRead", "Sphere point");
        var toRead = spawn.Add("PointSetRead", "Torus point");
        spawn.Wire(from, fromRead, "location", "location");
        spawn.Wire(to, toRead, "location", "location");
        var start = spawn.Add("TransformPoint", "Start with the emitter");
        var target = spawn.Add("TransformPoint", "Target with the emitter");
        spawn.Wire(fromRead, start, "point", "Position");
        spawn.Wire(toRead, target, "point", "Position");
        spawn.Wire(emitter, start, "matrix", "matrix");
        spawn.Wire(emitter, target, "matrix", "matrix");
        spawn.Wire(start, spawnOut, "position", "value");
        spawn.Wire(target, spawnOut, "target", "value");
        var life = spawn.Add("Float", "Particle lifetime", ("value", "float", 6d));
        spawn.Wire(life, spawnOut, "life");
        var size = spawn.Add("FloatX2", "Glow diameter", ("value", "vector2", new[] { .07, .07 }));
        spawn.Wire(size, spawnOut, "size");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var updateOut = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updateOut, "signal", "then");
        // Arrive from Home (the birth point) to the stored Target, eased in and out.
        var arrive = update.Add("CpuParticleArrive", "Arrive on the torus", ("arrivalTime", "float", MorphArrivalSeconds), ("ease", "enum:74305ac1-91b2-4c33-8d44-00000000013a", 9));
        update.Wire(arrive, updateOut, "position", "position");
        var blend = update.Add("LerpVector4", "Blue to orange", ("a", "vector4", new[] { .3, .6, 1, 1 }), ("b", "vector4", new[] { 1, .55, .15, 1 }));
        update.Wire(arrive, blend, "c", "progress");
        var colour = update.Add("Vector4ToColor", "Particle colour");
        update.Wire(blend, colour, "a", "value");
        update.Wire(colour, updateOut, "color");

        var particle = new Builder();
        var emission = ParticleEmission.Create(Guid.NewGuid(), 0, 0);
        var initial = emission.ChildGraph!.Nodes.Single(node => node.Name == "Initial Burst");
        var countDefinition = GraphNodeDefinition.Find(new GraphNodeKind(PointSetCountBinding.Kind))!;
        var count = new GraphNodeSnapshot(Guid.NewGuid(), countDefinition.Kind, "One per sphere point", initial.X - 480, initial.Y + 200,
            countDefinition.PortType, countDefinition.PortCategory, Parameters:
            [new("pointSet", "string", JsonSerializer.SerializeToElement(MorphFromPointSet)),
             new("domain", "string", JsonSerializer.SerializeToElement("vertex"))]);
        var emissionGraph = emission.ChildGraph with
        {
            Nodes = [.. emission.ChildGraph.Nodes, count],
            Connections = [.. emission.ChildGraph.Connections, new GraphConnectionSnapshot(count.Id, initial.Id, "value", "value")]
        };
        particle.AddChild("ParticleEmission", "Emission", emissionGraph);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.Add("CpuParticleSpriteDraw", "Procedural glow", ("assetPath", "string", ""),
            ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0));
        particle.Wire(material, draw, "material", "value");
        var system = root.AddChild("CpuParticle", "Morph", particle.Graph, ("capacity", "int", 4096));
        var texture = root.Add("ProceduralTexture", "Glow texture");
        var procedural = root.Add("ProceduralMaterial", "Glow material", ("blend", "string", "additive"));
        root.Wire(texture, procedural, "texture0", "value");
        root.Wire(procedural, system, CpuParticleSchema.PortId(material), "value");

        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", MorphShapes());
        return root.Graph;
    }

    // GpuPointSetMorph: the same morph in GPU kernels. One burst of 4096; particles past the sphere's point count
    // (pointSetCount) get no life. Fit is written out: index × torus points ÷ sphere points.
    internal static GraphSnapshot GpuPointSetMorph()
    {
        var root = new Builder();
        root.Comment("GpuPointSetMorph · Attribute Graph (two Point Sets) → GPU Spawn (Target) → GPU Update (arrive)\n" +
            "One burst of 4,096; a particle whose particleId is past pointSetCount(\"MorphFrom:points\") gets no life, so one particle lives per sphere point. Spawn reads point i of MorphFrom for the position and point floor(i × torus points ÷ sphere points) of MorphTo for @Target. Update: arrive moves it there in 2.5 s and arriveProgress blends the colour.\n" +
            "4,096 個を一度に出し、particleId が pointSetCount(\"MorphFrom:points\") 以上の粒は寿命 0 にするので、球の点の数だけ粒が残ります。Spawn で MorphFrom の i 番目の点を位置に、MorphTo の floor(i × トーラスの点の数 ÷ 球の点の数) 番目の点を @Target にします。Update では arrive が 2.5 秒で運び、arriveProgress で色を移します。");
        var attributes = ParticleAbi.Attributes.Concat([
            new AttributeDeclaration(GpuGoalLowering.HomeAttribute, GpuType.Float3),
            new AttributeDeclaration(GpuGoalLowering.TargetAttribute, GpuType.Float3)]).ToList();
        var options = new DslLoweringOptions { AttributeDeclarations = attributes };
        var spawn = GpuDsl.Compile($$"""
            let from = pointSetCount("{{MorphFromPointSet}}:points");
            let to = pointSetCount("{{MorphToPointSet}}:points");
            let start = pointSetSample("{{MorphFromPointSet}}:vertex", particleId);
            let target = pointSetSample("{{MorphToPointSet}}:vertex", floor(particleId * to / max(from, 1)));
            @Position = emitterPosition + pointSetRead("Position", start);
            @Target = emitterPosition + pointSetRead("Position", target);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 6 * saturate(from - particleId);
            @Size = float2(0.14, 0.14);
            @Color = float4(0.3, 0.6, 1, 1);
            """, "spawn", KernelStage.Spawn, options: options);
        var update = GpuDsl.Compile($$"""
            @Position = arrive(@Home, @Target, @Age, {{MorphArrivalSeconds.ToString(CultureInfo.InvariantCulture)}}, 9);
            let t = arriveProgress(@Age, {{MorphArrivalSeconds.ToString(CultureInfo.InvariantCulture)}}, 9);
            @Color = lerp(float4(0.3, 0.6, 1, 1), float4(1, 0.55, 0.15, 1), t);
            """, "update", KernelStage.Update, options: options);
        var program = GpuSamples.CreateEmitter(4096) with
        {
            Id = "pointSetMorph", InitialBurst = 4096, SpawnRate = 0, Attributes = attributes, Kernels = [spawn, update]
        };
        var state = new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
        // The Emission stage carries the burst (one burst of 4,096 at play), as on CPU particles: a GPU program has no
        // initial burst of its own.
        root.AddChild("GpuParticle", "GPU Morph", new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, 4096)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", MorphShapes());
        return root.Graph;
    }

    // The Attribute Graph: a sphere (325 points) as MorphFrom and a torus (833 points) as MorphTo.
    private static GraphSnapshot MorphShapes()
    {
        var attributes = new Builder();
        var sphere = attributes.AddProcedural("ProceduralModel", "Sphere", new ProceduralRecipe { Shape = 11, Size = [2, 2, 2], SegmentsU = 24, SegmentsV = 12 });
        var torus = attributes.AddProcedural("ProceduralModel", "Torus", new ProceduralRecipe { Shape = 7, Size = [3, 3, 3], SegmentsU = 48, SegmentsV = 16, TubeRadius = .35f });
        var fromOutput = attributes.Add(PointSetTable.OutputKind, "From", ("name", "string", MorphFromPointSet));
        var toOutput = attributes.Add(PointSetTable.OutputKind, "To", ("name", "string", MorphToPointSet));
        attributes.Wire(sphere, fromOutput, "model", "value");
        attributes.Wire(torus, toOutput, "model", "value");
        return attributes.Graph;
    }

    // GpuLogoMorph: the same morph in GPU kernels. Spawn reads a weighted place on each logo; Update moves with arrive
    // and blends with arriveColor (Source Color is recorded from the Spawn colour, as Home is from the position).
    /// <summary>May read logo A from an Engine Texture identity and take another burst or lifetime.</summary>
    internal static GraphSnapshot GpuLogoMorph(string? engineTextureA = null, int burst = LogoParticles, uint capacity = 4096, int lifetime = 6)
    {
        var root = new Builder();
        root.Comment("GpuLogoMorph · Attribute Graph (two logo Point Sets) → GPU Spawn (@Color, @Target, @TargetColor) → GPU Update (arrive, arriveColor)\n" +
            "Spawn picks a place on LogoA (its position and colour) and one on LogoB (@Target and @TargetColor); the Point Set Weight of each logo keeps the picks inside it. Update: arrive moves the particle in 2.5 s and arriveColor blends @SourceColor (recorded from the Spawn colour) into @TargetColor.\n" +
            "Spawn で LogoA の場所（位置と色）と LogoB の場所（@Target と @TargetColor）を選びます。各ロゴの Point Set Weight で、ロゴの内側だけが選ばれます。Update では arrive が 2.5 秒で運び、arriveColor が @SourceColor（Spawn の色を記録したもの）から @TargetColor へ色を移します。");
        var attributes = ParticleAbi.Attributes.Concat([
            new AttributeDeclaration(GpuGoalLowering.HomeAttribute, GpuType.Float3),
            new AttributeDeclaration(GpuGoalLowering.TargetAttribute, GpuType.Float3),
            new AttributeDeclaration(GpuGoalLowering.SourceColorAttribute, GpuType.Float4),
            new AttributeDeclaration(GpuGoalLowering.TargetColorAttribute, GpuType.Float4)]).ToList();
        var options = new DslLoweringOptions { AttributeDeclarations = attributes };
        var seconds = LogoArrivalSeconds.ToString(CultureInfo.InvariantCulture);
        var spawn = GpuDsl.Compile($$"""
            let start = pointSetSample("{{LogoFromPointSet}}:surface", -1);
            let target = pointSetSample("{{LogoToPointSet}}:surface:1", -1);
            @Position = emitterPosition + pointSetRead("Position", start);
            @Target = emitterPosition + pointSetRead("Position", target);
            @TargetColor = pointSetRead("Color", target);
            @Velocity = float3(0, 0, 0);
            @Lifetime = {{lifetime}};
            @Size = float2(0.1, 0.1);
            @Color = pointSetRead("Color", start);
            """, "spawn", KernelStage.Spawn, options: options);
        var update = GpuDsl.Compile($$"""
            @Position = arrive(@Home, @Target, @Age, {{seconds}}, 9);
            @Color = arriveColor(@SourceColor, @TargetColor, @Age, {{seconds}}, 9);
            """, "update", KernelStage.Update, options: options);
        var program = GpuSamples.CreateEmitter(capacity) with
        {
            Id = "logoMorph", InitialBurst = (uint)burst, SpawnRate = 0, Attributes = attributes, Kernels = [spawn, update]
        };
        var state = new GpuEditorState { Program = program, RendererSettings = new() { ["renderStep"] = new(SizeScale: 1) } };
        // The Emission stage carries the burst (one burst at play), as on CPU particles.
        root.AddChild("GpuParticle", "GPU Logo morph", new GraphSnapshot([ParticleEmission.Create(Guid.NewGuid(), 0, burst)], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", LogoShapes(engineTextureA));
        return root.Graph;
    }
}
