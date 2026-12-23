using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// Particle Field samples (#120 phase 2, docs/design/field-kinds.md §10.6): Fields made from particles.
public static partial class ParticleSamples
{
    public const string ParticleVortexStream = "Stream";
    public const string ParentExplosionWake = "Wake";
    private const string GatherEnum = "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e35";

    // A vortex made of the effect's own particles: Spin (a Primitive Swirl) turns the Swarm around +Y. Stream, a Particle
    // Field of the Swarm's velocity, is the wind those sparks make; the Dust reads only Stream, so it is carried around
    // wherever the Swarm passes and lies still where it does not.
    private static GraphSnapshot FieldParticleVortex()
    {
        var root = new Builder();
        var swarm = root.AddChild("CpuParticle", "Swarm", Drifting("Spin", "In a flat ring", [2, .5, 2], [0, 0, 0],
                [1, 1, 1, 1], 12, .09, .97, glowFromCapture: false, stretch: .6),
            ("capacity", "int", 2048), ("burst", "int", 450), ("rate", "float", 0d));
        Material(root, swarm, FireMaterial(root, "Blue streak", GlowingLineMaterial.Create([.12f, .55f, 1], sprite: true)));
        var dust = root.AddChild("CpuParticle", "Dust", Drifting(ParticleVortexStream, "On a 2.2 m sphere", [2.2, 2.2, 2.2], [0, 0, 0],
                [1, 1, 1, .9], 12, .08, .95, glowFromCapture: false, stretch: .9),
            ("capacity", "int", 2048), ("burst", "int", 900), ("rate", "float", 0d));
        Material(root, dust, FireMaterial(root, "Orange streak", GlowingLineMaterial.Create([1, .4f, .06f], sprite: true)));
        root.Comment("FieldParticleVortex · Particle Field (Velocity) made of the effect's own particles\n" +
            "Spin (a Primitive Field in Swirl mode) turns the blue Swarm around +Y. Stream is a Particle Field of the Swarm: each frame it gathers the sparks' velocity " +
            "into a 0.5 m grid and gives Force = their mean velocity × Strength — the wind the Swarm makes. The orange Dust reads only Stream, so it is carried around " +
            "with the sparks near it (one frame late) and lies still where none pass. Set Stream's Strength to 0 and the Dust stays put.\n" +
            "Preview: 60 FPS, frames 0–600.\n" +
            "Spin（渦モードの Primitive Field）が青い Swarm を +Y のまわりに回します。Stream は Swarm の Particle Field で、毎フレーム火の粉の速度を 0.5 m の格子に集め、" +
            "力 = 平均の速度 × 強さ（Swarm が起こす風）を返します。オレンジの Dust は Stream だけを読むので、近くの火の粉といっしょに回り（1 フレーム遅れ）、" +
            "火の粉が通らないところでは止まったままです。Stream の強さを 0 にすると Dust は動きません。");
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        fields.Add("WorldFieldPublishAttractor", "Spin", ("fieldName", "string", "Spin"), ("radius", "float", 4d),
            ("strength", "float", 6d), ("coreShape", ShapeEnum, 0), ("forceMode", PushEnum, 2), ("direction", "vector3", new double[] { 0, 1, 0 }),
            ("timeShape", TimeEnum, 0));
        fields.Add("WorldFieldGather", ParticleVortexStream, ("fieldName", "string", ParticleVortexStream), ("system", "string", "Swarm"),
            ("channel", GatherEnum, 1), ("extent", "vector3", new double[] { 4, 4, 4 }), ("cell", "float", .5), ("fullDensity", "float", 2d),
            ("strength", "float", 3d));
        return WithChild(graph, fieldLayer.Id, fields.Graph);
    }

    // A parent explosion pushes its children: the root's Blast sparks are thrown out by Shock (a Primitive burst). Wake,
    // a Local Particle Field of the Blast's velocity in the root's Local Field graph, is read by the Debris of the Spawnable
    // Group (a child scope sees its parent's Local Fields): the debris is swept along wherever the sparks fly past.
    private static GraphSnapshot FieldParentExplosion()
    {
        var root = new Builder();
        var start = root.Add("OnStart", "Explode once");
        var blast = root.AddChild("CpuParticle", "Blast", Drifting("Shock", "In a 0.4 m ball", [.4, .4, .4], [0, 0, 0],
                [1, 1, 1, 1], 1.6, .2, .985, glowFromCapture: false, stretch: .12),
            ("capacity", "int", 1024), ("burst", "int", 600), ("rate", "float", 0d));
        Material(root, blast, FireMaterial(root, "Blast streak", GlowingLineMaterial.Create([1, .4f, .06f], sprite: true)));
        var child = new Builder();
        var debris = child.AddChild("CpuParticle", "Debris", Drifting(ParentExplosionWake, "On a 3 m disc", [3, .2, 3], [0, 0, 0],
                [.62, .5, .4, .55], 7, .5, .93, glowFromCapture: false),
            ("capacity", "int", 1024), ("burst", "int", 500), ("rate", "float", 0d));
        Material(child, debris, FireMaterial(child, "Dust", TornSmokeMaterial));
        child.Add("LifeTime", "Debris duration", ("seconds", "float", 8d));
        var group = root.AddChild("SpawnableGroup", "Debris group", child.Graph);
        root.Wire(start, group, "spawn", "then");
        root.Comment("FieldParentExplosion · Local Particle Field read by a child Spawnable Group\n" +
            "Shock (a Primitive Field, 0.15 s) throws the root's Blast sparks out. Wake is a Particle Field of the Blast's velocity in the root's Local Field graph " +
            "(a 12 × 4 × 12 m box of 0.5 m cells). The Debris in the Spawnable Group reads Wake — a child sees its parent's Local Fields — so the ring of dust " +
            "is swept outward where the sparks fly past, and stays where they do not. Wake is not tagged and reaches no other effect.\n" +
            "Preview: 60 FPS, frames 0–300.\n" +
            "Shock（0.15 秒の Primitive Field）がルートの Blast の火の粉を外へ飛ばします。Wake はルートの Local Field グラフにある、Blast の速度の Particle Field です" +
            "（12 × 4 × 12 m の箱、0.5 m のセル）。Spawnable Group の Debris は Wake を読みます（子は親の Local Field を読めます）。火の粉が通ったところだけ、" +
            "土ぼこりの輪が外へ押し流されます。Wake にタグは無く、ほかのエフェクトには届きません。");
        var graph = GraphLayers.EnsureLocalField(root.Graph, out var local);
        var fields = new Builder();
        fields.Add("WorldFieldPublishAttractor", "Shock", ("fieldName", "string", "Shock"), ("radius", "float", 2d),
            ("strength", "float", -120d), ("coreShape", ShapeEnum, 0), ("forceMode", PushEnum, 0), ("timeShape", TimeEnum, 1),
            ("duration", "float", .15));
        fields.Add("WorldFieldGather", ParentExplosionWake, ("fieldName", "string", ParentExplosionWake), ("system", "string", "Blast"),
            ("channel", GatherEnum, 1), ("extent", "vector3", new double[] { 6, 2, 6 }), ("cell", "float", .5), ("fullDensity", "float", 2d),
            ("strength", "float", 14d));
        return WithChild(graph, local.Id, fields.Graph);
    }
}
