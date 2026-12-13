using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;

namespace LiberaFx.Services.Samples;

// #152 Event Points (docs/design/event-points.md). These samples spawn particles where other particles had an event
// in the previous frame.
// CpuEventFireworks: each launch rocket's death becomes a burst of 40 sparks at the point where it died.
// CpuEventRainSplash: drops that reach the ground fire Emit Event and die, and each hit becomes 6 splash droplets.
public static partial class ParticleSamples
{
    public const string FireworksEventSet = "Burst", RainSplashEventSet = "Hits";
    public const int FireworksSparksPerEvent = 40, RainSplashDropletsPerEvent = 6;

    private static GraphSnapshot EventPointsSample(string name)
    {
        var fireworks = name == "CpuEventFireworks";
        var root = new Builder();
        root.Comment(fireworks
            ? "CpuEventFireworks · Event Points (Deaths) → Emission (Events so far × 40) → Spawn (Point Set Sample by Spawn Index)\n" +
              "Rockets rise and die after 0.9 s. Event Points \"Burst\" holds the rockets that died in the last frame. Sparks' Emission adds Point Set Count (Events so far) × 40 to its Requested total, so each death spawns 40 sparks one frame later. In Spawn, Point Set Sample picks vertex Floor(Spawn Index ÷ 40) of Burst, so each group of 40 starts where its rocket died, flying out in a random direction.\n" +
              "ロケットは上昇して 0.9 秒で消えます。Event Points「Burst」には直前のフレームで消えたロケットが入ります。Sparks の Emission が Point Set Count（これまでのイベント数）× 40 を Requested total に足すので、消えたロケット 1 つにつき 1 フレーム後に 40 個の火花が出ます。Spawn では Point Set Sample が Burst の頂点 Floor(生成インデックス ÷ 40) を選び、40 個ずつがロケットの消えた場所から四方へ飛びます。"
            : "CpuEventRainSplash · Update (Compare → Emit Event, Life → 0) → Event Points (Emit Event) → Emission (× 6) → Spawn\n" +
              "Drops fall in a 6 × 6 m area. In Update, a drop below y = 0 fires Emit Event and its Life becomes 0. Event Points \"Hits\" holds those hits for one frame. Splash spawns 6 droplets per hit (Events so far × 6), each starting at its hit (Floor(Spawn Index ÷ 6)) and jumping up and out.\n" +
              "雨粒は 6 × 6 m の範囲に降ります。Update で y = 0 より下に来た粒はイベントを発行し、Life が 0 になります。Event Points「Hits」はその当たりを 1 フレームだけ持ちます。Splash は 1 回の当たりにつき 6 個のしぶきを出し（これまでのイベント数 × 6）、それぞれ当たった場所（Floor(生成インデックス ÷ 6)）から上と外へ跳ねます。");
        var source = fireworks ? "Rockets" : "Rain";
        var set = fireworks ? FireworksEventSet : RainSplashEventSet;
        var perEvent = fireworks ? FireworksSparksPerEvent : RainSplashDropletsPerEvent;
        if (fireworks) EventSource(root, source, rate: 2, life: .9, velocity: [0, 9, 0], spread: 1.2, gravity: -6, color: [1, .6, .2, 1], killBelowGround: false);
        else EventSource(root, source, rate: 60, life: 3, velocity: [0, -7, 0], spread: 0, gravity: -9.81, color: [.6, .75, 1, .8], killBelowGround: true);
        EventReader(root, fireworks ? "Sparks" : "Splash", set, perEvent, speed: fireworks ? 4 : 1.6, up: fireworks ? 0 : 2.2,
            life: fireworks ? 1.4 : .45, gravity: fireworks ? -2.5 : -9.81, size: fireworks ? .09 : .05,
            color: fireworks ? [1, .85, .4, 1] : [.7, .85, 1, .9]);
        var attributes = new Builder();
        var points = attributes.Add(PointSetTable.EventsKind, fireworks ? "Rocket deaths" : "Ground hits", ("system", "string", source),
            ("events", "string", fireworks ? "death" : "emitted"));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", set));
        attributes.Wire(points, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        return root.Graph;
    }

    // The system whose events the set holds. Rain: a 6 × 6 m box at 6 m; below y = 0 a drop fires Emit Event and dies.
    private static void EventSource(Builder root, string name, double rate, double life, double[] velocity, double spread, double gravity,
        double[] color, bool killBelowGround)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        if (killBelowGround)
            spawn.Wire(spawn.Add("CpuParticleEmitterBox", "Rain area", ("center", "vector3", new double[] { 0, 6, 0 }), ("extent", "vector3", new double[] { 3, .5, 3 })),
                output, "position", "value");
        var fall = spawn.Add("FloatX3", "Launch velocity", ("value", "vector3", velocity));
        if (spread > 0)
        {
            var sphere = spawn.Add("CpuParticleEmitterSphere", "Random direction", ("radius", "float", spread));
            var flat = spawn.Add("MultiplyVector3", "Sideways only", ("b", "vector3", new double[] { 1, 0, 1 }));
            spawn.Wire(sphere, flat, "a", "value");
            var launch = spawn.Add("AddVector3", "Upward + sideways");
            spawn.Wire(fall, launch, "a");
            spawn.Wire(flat, launch, "b");
            spawn.Wire(launch, output, "velocity");
        }
        else spawn.Wire(fall, output, "velocity");
        spawn.Wire(spawn.Add("Float", "Life", ("value", "float", life)), output, "life");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", killBelowGround ? new[] { .03, .03 } : new[] { .12, .12 })), output, "size");
        spawn.Wire(spawn.Add("Color", "Colour", ("value", "color", color)), output, "color");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var motion = update.Add("CpuParticleIntegrateMotion", "Velocity + gravity", ("acceleration", "vector3", new double[] { 0, gravity, 0 }));
        update.Wire(input, motion, "position", "position");
        update.Wire(input, motion, "velocity", "velocity");
        update.Wire(input, motion, "delta", "stepDelta");
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(motion, updated, "position", "position");
        update.Wire(motion, updated, "velocity", "velocity");
        if (killBelowGround)
        {
            // Below the ground: Emit Event records the hit, then Life 0 ends the drop (no Death event is read).
            var height = update.Add("BreakVector3", "Height");
            update.Wire(motion, height, "a", "position");
            var below = update.Add("Compare", "Below the ground?", ("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 0),
                ("mode", "enum:e9778c40-209b-4ce8-918d-35c000000011", 1));
            update.Wire(height, below, "a", "y");
            var hit = update.Add("CpuParticleEmitEvent", "Emit Event");
            update.Wire(below, hit, "signal", "event");
            var end = update.Add("CpuParticleSetLife", "Life 0", ("value", "float", 0d));
            update.Wire(hit, end, "signal", "then");
            update.Wire(tick, updated, "signal", "then");
        }
        else update.Wire(tick, updated, "signal", "then");
        AddSystem(root, name, spawn, update, Emission(rate, null, 0));
    }

    // The reader: K particles per event, each starting at its event (vertex Floor(Spawn Index ÷ K)).
    private static void EventReader(Builder root, string name, string set, int perEvent, double speed, double up, double life,
        double gravity, double size, double[] color)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        var index = spawn.Add("CpuParticleSpawnIndex", "Spawn Index");
        var group = spawn.Add("Divide", $"÷ {perEvent} per event", ("b", "float", (double)perEvent));
        spawn.Wire(index, group, "a", "value");
        var floor = spawn.Add("Floor", "Event index");
        spawn.Wire(group, floor, "a");
        var sample = spawn.Add("PointSetSample", "Its event", ("pointSet", "string", set), ("domain", "string", "vertex"), ("indexMode", "string", "clamp"));
        spawn.Wire(floor, sample, "index", "value");
        var read = spawn.Add("PointSetRead", "Event values");
        spawn.Wire(sample, read, "location", "location");
        spawn.Wire(read, output, "position", "Position");
        var sphere = spawn.Add("CpuParticleEmitterSphere", "Random direction", ("radius", "float", speed));
        var velocity = spawn.Add("AddVector3", "Outward + up", ("b", "vector3", new double[] { 0, up, 0 }));
        spawn.Wire(sphere, velocity, "a", "value");
        spawn.Wire(velocity, output, "velocity");
        spawn.Wire(spawn.Add("Float", "Life", ("value", "float", life)), output, "life");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", new[] { size, size })), output, "size");
        spawn.Wire(spawn.Add("Color", "Colour", ("value", "color", color)), output, "color");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var motion = update.Add("CpuParticleIntegrateMotion", "Velocity + gravity", ("acceleration", "vector3", new double[] { 0, gravity, 0 }));
        update.Wire(input, motion, "position", "position");
        update.Wire(input, motion, "velocity", "velocity");
        update.Wire(input, motion, "delta", "stepDelta");
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updated, "signal", "then");
        update.Wire(motion, updated, "position", "position");
        update.Wire(motion, updated, "velocity", "velocity");
        AddSystem(root, name, spawn, update, Emission(0, set, perEvent));
    }

    // Emission: the rate, plus Point Set Count (Events so far) × perEvent of `set` when it reads events.
    private static GraphSnapshot Emission(double rate, string? set, int perEvent)
    {
        var emission = ParticleEmission.Create(Guid.NewGuid(), rate, 0).ChildGraph!;
        if (set is null) return emission;
        var sum = emission.Nodes.Single(node => node.Kind.Value == "Add");
        var output = emission.Nodes.Single(node => node.Kind.Value == "GroupOutputFloat");
        var countDefinition = GraphNodeDefinition.Find(new GraphNodeKind(PointSetCountBinding.Kind))!;
        var count = new GraphNodeSnapshot(Guid.NewGuid(), countDefinition.Kind, "Events so far", sum.X - 480, sum.Y + 420,
            countDefinition.PortType, countDefinition.PortCategory, Parameters:
            [new("pointSet", "string", System.Text.Json.JsonSerializer.SerializeToElement(set)),
             new("domain", "string", System.Text.Json.JsonSerializer.SerializeToElement("events"))]);
        var times = ParticleEmission.Node("Multiply", Guid.NewGuid(), sum.X - 120, sum.Y + 420, ("b", perEvent)) with { Name = $"× {perEvent} per event" };
        var total = ParticleEmission.Node("Add", Guid.NewGuid(), sum.X + 240, sum.Y + 200) with { Name = "Requested total" };
        return emission with
        {
            Nodes = [.. emission.Nodes, count, times, total],
            Connections = [.. emission.Connections.Where(edge => edge.TargetNodeId != output.Id),
                new GraphConnectionSnapshot(count.Id, times.Id, "a", "value"),
                new GraphConnectionSnapshot(sum.Id, total.Id, "a"), new GraphConnectionSnapshot(times.Id, total.Id, "b"),
                new GraphConnectionSnapshot(total.Id, output.Id)]
        };
    }

    private static void AddSystem(Builder root, string name, Builder spawn, Builder update, GraphSnapshot emission)
    {
        var particle = new Builder();
        particle.AddChild("ParticleEmission", "Emission", emission);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.Add("CpuParticleSpriteDraw", "Procedural glow", ("assetPath", "string", ""),
            ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0), ("blendMode", "string", "Additive"));
        particle.Wire(material, draw, "material", "value");
        var system = root.AddChild("CpuParticle", name, particle.Graph, ("capacity", "int", 4096));
        var texture = root.Add("ProceduralTexture", name + " texture");
        var procedural = root.Add("ProceduralMaterial", name + " material");
        root.Wire(texture, procedural, "texture0", "value");
        root.Wire(procedural, system, CpuParticleSchema.PortId(material), "value");
    }
}
