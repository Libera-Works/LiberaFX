using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Samples;

// #152 Event Points (docs/design/event-points.md). These samples spawn particles where other particles had an event
// in the previous frame.
// CpuEventRockets, for the checks (the sample CpuPointSetFireworks is in ParticleSamples.Fireworks.cs): each rocket's death
// becomes a burst of 40 sparks at the point where it died.
// CpuEventRainSplash: drops that reach the ground fire Emit Event and die, and each hit becomes 6 splash droplets.
public static partial class ParticleSamples
{
    public const string FireworksEventSet = "Burst", RainSplashEventSet = "Hits";
    public const int FireworksSparksPerEvent = 40, RainSplashDropletsPerEvent = 6;

    internal static GraphSnapshot CpuEventRockets() => SampleOwnerWiring.Wire(EventPointsSample(fireworks: true), "CpuEventFireworks");

    /// <summary>For the checks: the sample CpuEventRainSplash until #368 (now CpuCollideRain shows it): 6 × 6 m of rain without a Collide node.</summary>
    internal static GraphSnapshot CpuEventRain() => Place(EventPointsSample(fireworks: false), "CpuEventRainSplash");

    private static GraphSnapshot EventPointsSample(bool fireworks)
    {
        var root = new Builder();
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
            spawn.Wire(spawn.Emit("Rain area", "Rain area", "Box", [3, .5, 3], [0, 6, 0]), output, "position", "position");
        var fall = spawn.Add("FloatX3", "Launch velocity", ("value", "vector3", velocity));
        if (spread > 0)
        {
            var flat = spawn.Add("MultiplyVector3", "Sideways only", ("b", "vector3", new double[] { spread, 0, spread }));
            spawn.Wire(spawn.RandomInBall("Random direction"), flat, "a", "value");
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
    internal static void EventReader(Builder root, string name, string set, int perEvent, double speed, double up, double life,
        double gravity, double size, double[] color)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        spawn.Wire(AtEvent(spawn, set, perEvent), output, "position", "Position");
        var outward = spawn.Add("MultiplyVector3", "Outward speed", ("b", "vector3", new[] { speed, speed, speed }));
        spawn.Wire(spawn.RandomInBall("Random direction"), outward, "a", "value");
        var velocity = spawn.Add("AddVector3", "Outward + up", ("b", "vector3", new double[] { 0, up, 0 }));
        spawn.Wire(outward, velocity, "a");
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

    // The values of the event that a new particle belongs to: K particles for each event, in their order.
    private static Guid AtEvent(Builder spawn, string set, int perEvent)
    {
        var index = spawn.Add("CpuParticleSpawnIndex", "Spawn Index");
        var group = spawn.Add("Divide", $"÷ {perEvent} per event", ("b", "float", (double)perEvent));
        spawn.Wire(index, group, "a", "value");
        var floor = spawn.Add("Floor", "Event index");
        spawn.Wire(group, floor, "a");
        var sample = spawn.Add("PointSetSample", "Its event", ("pointSet", "string", set), ("domain", "string", "vertex"), ("indexMode", "string", "clamp"));
        spawn.Wire(floor, sample, "index", "value");
        var read = spawn.Add("PointSetRead", "Event values");
        spawn.Wire(sample, read, "location", "location");
        return read;
    }

    // GPU events, read by CPU particles: only the events of one frame come back, 2 to 3 frames late, and nothing counts them all.
    // So each update with events bursts as many particles as there are Points, and Spawn Index, wrapped, gives each its own.
    private static GraphSnapshot OnEachGpuEvent(string set)
    {
        var graph = new Builder();
        var count = graph.Add(PointSetCountBinding.Kind, "Events of this frame", ("pointSet", "string", set), ("domain", "string", "vertex"));
        var any = graph.Add("Compare", "Any?", ("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 5), ("mode", "enum:e9778c40-209b-4ce8-918d-35c000000011", 1));
        graph.Wire(count, any, "a", "value");
        var burst = graph.Add("EmissionBurst", "One for each");
        graph.Wire(any, burst, "signal", "event");
        graph.Wire(count, burst, "value", "value");
        graph.Wire(burst, graph.Add("GroupOutputFloat", "Spawn requests"), null, "value");
        return graph.Graph;
    }

    private static Guid AtGpuEvent(Builder spawn, string set)
    {
        var sample = spawn.Add("PointSetSample", "Its event", ("pointSet", "string", set), ("domain", "string", "vertex"), ("indexMode", "string", "wrap"));
        spawn.Wire(spawn.Add("CpuParticleSpawnIndex", "Spawn Index"), sample, "index", "value");
        var read = spawn.Add("PointSetRead", "Event values");
        spawn.Wire(sample, read, "location", "location");
        return read;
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
            ("textureSource", "enum:ab42721e-d2c3-43e9-a96d-c80000000001", 0));
        particle.Wire(material, draw, "material", "value");
        var system = root.AddChild("CpuParticle", name, particle.Graph, ("capacity", "int", 4096));
        var texture = root.Add("ProceduralTexture", name + " texture");
        var procedural = root.Add("ProceduralMaterial", name + " material", ("blend", "string", "additive"));
        root.Wire(texture, procedural, "texture0", "value");
        root.Wire(procedural, system, CpuParticleSchema.PortId(material), "value");
    }
}
