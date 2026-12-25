using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// FieldExplosion (docs/site/fields.md): two Primitive Fields throw embers. Gather pulls them into the middle for 0.6 s (Time Burst).
// Blast waits for that (Delay), then its shell grows outward and throws them out while it fades (Growth, Shell, Time Fade). It
// also pushes the game's rigid bodies as it passes them and leaves its push in the air (Linger).
public static partial class ParticleSamples
{
    public const string ExplosionGather = "Gather", ExplosionBlast = "Blast", ExplosionAir = "Air";

    private static GraphSnapshot FieldExplosion()
    {
        var root = new Builder();
        var spawn = new FireStage(update: false);
        var place = spawn.G.Add("MultiplyVector3", "Within 3.5 m", ("b", "vector3", new[] { 3.5, 3.5, 3.5 }));
        spawn.G.Wire(spawn.G.RandomInBall("Random place"), place, "a", "value");
        spawn.Set("position", place, null);
        Looks(spawn, life: 3, size: [.1, .1], color: [1, 1, 1, 1]);
        FireSystem(root, "Embers", 1024, ParticleEmission.Create(Guid.NewGuid(), 0, 900).ChildGraph!, spawn, BlownBy(ExplosionAir, .95),
            FireMaterial(root, "Ember material", GlowingLineMaterial.Create([1, .45f, .1f], sprite: true, cooling: true)), stretch: .5);
        root.Comment("FieldExplosion · Primitive Fields (Delay, Growth, Shell, physics, Linger) → World Field → CPU particles\n" +
            "Open the World Field graph. Gather pulls the embers into the middle for 0.6 s (Time Burst). Blast waits 0.6 s (Delay); then a 1.5 m thick shell (Shell) grows at 12 m/s (Growth) and throws them out while it fades (Time Fade). " +
            "Blast also pushes the game's rigid bodies as the shell passes them (Also push engine physics) and leaves its push in the air for 1.5 s (Linger). The embers read every Libera.Wind Field through Air, and so do other effects that read Libera.Wind.\n" +
            "Preview: 60 FPS, frames 0–180.\n" +
            "World Field のグラフを開いてください。Gather が 0.6 秒だけ火の粉を中心へ引き寄せます（時間：一瞬）。Blast は 0.6 秒待ってから（Delay）、厚さ 1.5 m の殻（Shell）が毎秒 12 m で広がり（Growth）、弱まりながら外へ飛ばします（時間：弱まる）。" +
            "Blast は殻が通るときにゲームの剛体も押し（エンジンの物理も押す）、押す力を 1.5 秒空気に残します（Linger）。火の粉は Air で Libera.Wind の Field をすべて読みます。Libera.Wind を読むほかのエフェクトも同じように吹かれます。");
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var layer);
        var fields = new Builder();
        fields.Add("WorldFieldPublishAttractor", ExplosionGather, ("fieldName", "string", ExplosionGather), ("radius", "float", 6d), ("strength", "float", 90d),
            ("coreShape", ShapeEnum, 0), ("forceMode", PushEnum, 0), ("timeShape", TimeEnum, 1), ("duration", "float", .6));
        fields.Add("WorldFieldPublishAttractor", ExplosionBlast, ("fieldName", "string", ExplosionBlast), ("radius", "float", .5), ("strength", "float", -140d),
            ("coreShape", ShapeEnum, 0), ("forceMode", PushEnum, 0), ("timeShape", TimeEnum, 2), ("duration", "float", .6),
            ("delay", "float", .6), ("growth", "float", 12d), ("shell", "float", 1.5), ("physics", "bool", true), ("linger", "float", 1.5));
        fields.Add("WorldFieldCollectFields", ExplosionAir, ("fieldName", "string", ExplosionAir), ("excludeSelf", "bool", false));
        return WithChild(graph, layer.Id, Tagged(fields.Graph, _ => ["Libera.Wind"]));
    }

    // Update: the Force of a World Field pushes the particle, drag slows it, and it cools with its age.
    private static FireStage BlownBy(string field, double drag)
    {
        var stage = new FireStage(update: true);
        var read = stage.G.Add("CpuParticleWorldField", field, ("field", "string", field));
        var step = stage.G.Add("ScalarToVector3", "Step");
        stage.G.Wire(stage.In, step, "a", "stepDelta");
        var push = stage.G.Add("MultiplyVector3", "Force × step");
        stage.G.Wire(read, push, "a", "force");
        stage.G.Wire(step, push, "b");
        var pushed = stage.G.Add("AddVector3", "Velocity + force");
        stage.G.Wire(stage.In, pushed, "a", "velocity");
        stage.G.Wire(push, pushed, "b");
        var slowed = stage.G.Add("MultiplyVector3", "Drag", ("b", "vector3", new[] { drag, drag, drag }));
        stage.G.Wire(pushed, slowed, "a");
        var motion = stage.G.Add("CpuParticleIntegrateMotion", "Integrate Motion", ("acceleration", "vector3", new double[] { 0, 0, 0 }));
        stage.G.Wire(stage.In, motion, "position", "position");
        stage.G.Wire(slowed, motion, "velocity");
        stage.G.Wire(stage.In, motion, "delta", "stepDelta");
        Moved(stage, (motion, "position", "velocity"));
        CoolsWithAge(stage);
        return stage;
    }
}
