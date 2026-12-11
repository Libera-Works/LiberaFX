using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// Actor Field (#100, docs/design/actor-field.md): three swarms react to a Libera Field Source tagged
// Libera.Player (an actor, or its bones) through Collect External Shapes, and a Spring (#99) takes every
// particle back to where it was born when the actor leaves.
public static partial class ParticleSamples
{
    public const string ActorSwarmScatter = "Scatter";
    public const string ActorSwarmGather = "Gather";
    public const string ActorSwarmCircle = "Circle";
    public const string ActorSwarmTag = "Libera.Player";
    public const double ActorSwarmSpacing = 3;
    private const string ExternalPushEnum = "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e36";

    private static GraphSnapshot FieldActorSwarm()
    {
        var root = new Builder();
        var scatter = root.AddChild("CpuParticle", ActorSwarmScatter + " swarm", Swarm(ActorSwarmScatter, -ActorSwarmSpacing, [.4, .8, 1, 1]),
            ("capacity", "int", 160), ("burst", "int", 120), ("rate", "float", 0d));
        var gather = root.AddChild("CpuParticle", ActorSwarmGather + " swarm", Swarm(ActorSwarmGather, 0, [1, .7, .3, 1]),
            ("capacity", "int", 160), ("burst", "int", 120), ("rate", "float", 0d));
        var circle = root.AddChild("CpuParticle", ActorSwarmCircle + " swarm", Swarm(ActorSwarmCircle, ActorSwarmSpacing, [.7, 1, .5, 1]),
            ("capacity", "int", 160), ("burst", "int", 120), ("rate", "float", 0d));
        foreach (var system in new[] { scatter, gather, circle }) Material(root, system);
        root.Comment("FieldActorSwarm · Actor Field: Libera Field Source + Collect External Shapes + Spring (#100)\n" +
            "Three swarms float in place. Put a Libera Field Source tagged Libera.Player on the player (or list its hand bones): " +
            "Scatter (Push Out, strength 30) flees from it, Gather (Push Out, strength -15) comes to it, Circle (Push Around, strength 20) " +
            "wraps around its up axis. Each particle also has a Spring to its Home, so the swarms drift back when the player leaves. " +
            "The source's Channels x brightens every swarm (for example a charge the game sets).\nPreview: 60 FPS, frames 0–600 (no player in the preview).\n" +
            "3 つの群れが漂います。プレイヤー（または手のボーン）に Libera.Player タグの Libera Field Source を付けると、Scatter（外へ、強さ 30）は逃げ、" +
            "Gather（外へ、強さ -15）は寄り、Circle（まわりを回る、強さ 20）は上向きの軸のまわりを回ります。各粒は Spring で生まれた場所（Home）に戻るので、" +
            "プレイヤーが離れると群れは元の位置へ戻ります。Field Source の Channels の x で群れが明るくなります（ゲームが設定する溜め量など）。");
        var graph = GraphLayers.Ensure(root.Graph, GraphLayer.Field, out var fieldLayer);
        var fields = new Builder();
        fields.Add("WorldFieldCollectExternal", ActorSwarmScatter, ("fieldName", "string", ActorSwarmScatter), ("radius", "float", 2d),
            ("strength", "float", 30d), ("push", ExternalPushEnum, 0));
        fields.Add("WorldFieldCollectExternal", ActorSwarmGather, ("fieldName", "string", ActorSwarmGather), ("radius", "float", 3d),
            ("strength", "float", -15d), ("push", ExternalPushEnum, 0));
        fields.Add("WorldFieldCollectExternal", ActorSwarmCircle, ("fieldName", "string", ActorSwarmCircle), ("radius", "float", 2.5),
            ("strength", "float", 20d), ("push", ExternalPushEnum, 1));
        return WithChild(graph, fieldLayer.Id, Tagged(fields.Graph, _ => [ActorSwarmTag]));
    }

    // A cloud of radius 1 around (x, 1, 0). Update: velocity += (Field force + Spring to Home) × step, with a little drag;
    // brighter near the source and with its Channels x.
    private static GraphSnapshot Swarm(string field, double x, double[] color)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var spawnOut = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, spawnOut, "signal", "then");
        var shape = spawn.Add("CpuParticleEmitterSphere", "In a ball", ("radius", "float", 1d));
        var moved = spawn.Add("AddVector3", "Swarm center", ("b", "vector3", new[] { x, 1, 0 }));
        spawn.Wire(shape, moved, "a", "value");
        spawn.Wire(moved, spawnOut, "position");
        spawn.Wire(spawn.Add("Float", "Lifetime", ("value", "float", 1000d)), spawnOut, "life");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", new[] { .06, .06 })), spawnOut, "size");
        spawn.Wire(spawn.Add("Color", "Tint", ("value", "color", color)), spawnOut, "color");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var attributes = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var push = update.Add("CpuParticleWorldField", field, ("field", "string", field));
        // Home is recorded by Spawn automatically because the Spring pulls toward it (Goal: Home).
        var spring = update.Add("CpuParticleSpring", "Spring home", ("goal", "enum:d39718f6-2089-493a-90b6-b9cab4dafad2", 1),
            ("stiffness", "float", 4d), ("dampingRatio", "float", .6));
        var accelerate = update.Add("AddVector3", "Field + Spring");
        update.Wire(push, accelerate, "a", "force");
        update.Wire(spring, accelerate, "b", "acceleration");
        var motion = update.Add("CpuParticleIntegrateMotion", "Move");
        update.Wire(attributes, motion, "position", "position");
        update.Wire(attributes, motion, "velocity", "velocity");
        update.Wire(accelerate, motion, "acceleration");
        update.Wire(attributes, motion, "delta", "stepDelta");
        var drag = update.Add("MultiplyVector3", "Drag", ("b", "vector3", new[] { .99, .99, .99 }));
        update.Wire(motion, drag, "a", "velocity");
        var updateOut = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updateOut, "signal", "then");
        update.Wire(motion, updateOut, "position", "position");
        update.Wire(drag, updateOut, "velocity");
        // Brightness 0.4 + Influence + the source's Channels x.
        var channels = update.Add("BreakVector4", "Channels");
        update.Wire(push, channels, "a", "channels");
        var glow = update.Add("Add", "Glow near the source", ("b", "float", .4));
        update.Wire(push, glow, "a", "influence");
        var charged = update.Add("Add", "Charge");
        update.Wire(glow, charged, "a");
        update.Wire(channels, charged, "b", "x");
        var bright = update.Add("ScalarToVector4", "Brightness");
        update.Wire(charged, bright, "a");
        var rgba = update.Add("MultiplyVector4", "Tint", ("b", "vector4", color));
        update.Wire(bright, rgba, "a");
        var tint = update.Add("Vector4ToColor", "Particle color");
        update.Wire(rgba, tint, "a");
        update.Wire(tint, updateOut, "color");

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
