using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// The sample FlameInWind (#488, docs/site/simple-flame.md): the flame of SimpleFlame in a Fluid 2D. One material reads how the air of the
// fluid moves and bends the flame, another shows its smoke. The fluid does not draw itself.
public static partial class ParticleSamples
{
    public const string FlameInWindName = "FlameInWind";

    private static GraphSnapshot FlameInWind()
    {
        var root = new Builder();
        var smoke = root.AddProcedural("ProceduralMaterial", "Smoke material", SmallFlamePicture.WindySmoke());
        var flame = root.AddProcedural("ProceduralMaterial", "Flame material", SmallFlamePicture.WindySteps());
        // The first one is drawn first, so the smoke is behind the flame.
        WindySprites(root, "Smoke", smoke, 1, [0, SmallFlamePicture.AirHeight / 2, 0], [0, SmallFlamePicture.AirHeight / 2, 0], [SmallFlamePicture.AirWidth, SmallFlamePicture.AirHeight], 0, false);
        WindySprites(root, "Flame", flame, 2, [-.05, SmallFlamePicture.WindyMiddle - .02, -.1], [.05, SmallFlamePicture.WindyMiddle + .02, .1], [SmallFlamePicture.WindyWidth, SmallFlamePicture.WindyHeight], .05, true);
        root.Add(GpuParticleEditorService.FluidKind.Value, "Air and smoke", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(new GpuEditorState
            {
                Fluid2D = WindyAir, FluidRenderer = new(Fluid2DPresets.RendererMaterial(Fluid2DModel.Smoke), 1),
                GeneratedConsumers = [new(smoke, "texture0", "ColorOutput"), new(flame, "texture0", "FieldOutput")]
            }, GpuParticleEditorService.Json)), (FluidPushes.Pin, "string", SmokeAir));
        root.Comment("FlameInWind (loops)\nThe flame of SimpleFlame in moving air. The Fluid 2D \"Air and smoke\" is 6 m wide and 2.4 m high, and Breeze blows on it from the left. Flame material reads its FieldOutput and bends the flame; Smoke material shows its ColorOutput. " +
            "The fluid reads every Libera.Wind Field through Air, so wind of other effects bends the flame, too. Both sprites turn to the camera, and the right of the picture is +X of the fluid: look along +Z. From behind, the picture is the same, so there it leans against the wind.\n" +
            "動く空気の中の、SimpleFlame の炎です。Fluid 2D「Air and smoke」は幅 6 m、高さ 2.4 m で、左から Breeze が吹きます。「Flame material」は FieldOutput を読んで炎を曲げ、「Smoke material」は ColorOutput を煙として見せます。" +
            "流体は Air で Libera.Wind をすべて読むので、他のエフェクトの風でも炎が曲がります。スプライトはカメラの方を向き、絵の右が流体の +X です。+Z の方向に見てください。後ろから見ても絵は同じなので、風と逆に傾いて見えます。");
        // The lowest cells of the air are at the owner's feet.
        var graph = SampleOwnerWiring.MoveProviders(root.Graph with { AutoDestroyWhenIdle = false });
        var local = GraphLayers.LocalField(graph)!;
        var place = new Builder();
        var middle = place.Add("Transform", "The middle of the air", ("position", "vector3", new double[] { 0, SmallFlamePicture.AirHeight / 2, 0 }));
        place.Wire(place.Add(OwnerMatrixLowering.KindName, "Owner Matrix"), middle, "parent", "value");
        var fluid = local.ChildGraph!.Nodes.Single();
        graph = WithChild(graph, local.Id, local.ChildGraph with { Nodes = [fluid, .. place.Graph.Nodes], Connections = [.. place.Graph.Connections, new(middle, fluid.Id, "drawMatrix", "value")] });
        graph = GraphLayers.Ensure(graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        fields.Add("WorldFieldPublishAttractor", SmokeBreeze, ("fieldName", "string", SmokeBreeze), ("radius", "float", 1.7), ("strength", "float", 2.4), ("offset", "vector3", new double[] { -.8, 1, 0 }),
            ("coreShape", ShapeEnum, 0), ("forceMode", PushEnum, 1), ("direction", "vector3", new double[] { 1, 0, 0 }), ("timeShape", TimeEnum, 0));
        fields.Add("WorldFieldCollectFields", SmokeAir, ("fieldName", "string", SmokeAir), ("excludeSelf", "bool", false));
        return WithChild(graph, fieldLayer.Id, Tagged(fields.Graph, _ => ["Libera.Wind"]));
    }

    // Large, slow eddies drift through: with the breeze they make gusts, against it the air is calm.
    private static Fluid2DSettings WindyAir => Fluid2DPresets.Create(Fluid2DModel.Smoke) with
    {
        Width = 216, Height = 88, DomainWidth = SmallFlamePicture.AirWidth, DomainHeight = SmallFlamePicture.AirHeight,
        SourceX = .54f, SourceY = .25f, SourceRadius = .18f, SourceDensity = 60, SourceVelocityY = 1, Buoyancy = .4f, Vorticity = 1.5f, VelocityDissipation = .8f, DensityDissipation = .9f,
        ColorR = .3f, ColorG = .29f, ColorB = .28f,
        Forces = [new() { Id = new(1, 0x488, 0, 0, 0, 0, 0, 0, 0, 0, 0), Kind = Fluid2DForceKind.CurlNoise, Strength = 1.5f, Frequency = .5f, Octaves = 2, AnimationSpeed = .5f, Seed = 21 }]
    };

    // Sprites that stay as long as the effect plays and go where their owner goes.
    private static void WindySprites(Builder root, string name, Guid material, int count, double[] from, double[] to, double[] size, double sizeRandom, bool ownPlace)
    {
        var spawn = new FireStage(false);
        spawn.AtEmitter(spawn.G.Add("RandomVector3", "Its place", ("sampleIndex", "float", 3d), ("min", "vector3", from), ("max", "vector3", to)), null);
        spawn.Init((1e6, 1e6), size, sizeRandom, [1, 1, 1, 1]);
        if (ownPlace)
        {
            var own = spawn.G.Add("RandomFloat", "Any part of the noise", ("sampleIndex", "float", 5d), ("min", "float", 0d), ("max", "float", 1d));
            var tell = spawn.G.Add("CpuParticleSetMaterial", "Tell the material", ("parameterName", "string", SmallFlamePicture.Place));
            spawn.G.Wire(spawn.Out, tell, "signal", "then");
            spawn.G.Wire(own, tell, "value", "value");
        }
        var update = new FireStage(true);
        var moved = update.G.Add("TransformPoint", "Moved like the owner");
        update.G.Wire(update.G.Add("CpuParticleEmitterInput", "Emitter Input"), moved, "matrix", "deltaMatrix");
        update.G.Wire(update.In, moved, "point", "position");
        update.Set("position", moved, "value");
        FireSystem(root, name, count, HitBurst(count), spawn, update, material, drawn: UprightRender(GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw").Kind));
    }
}
