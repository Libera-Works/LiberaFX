using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;

// #152 Event Points (docs/design/event-points.md). These graphs spawn particles where other particles had an event
// in the previous frame.
// Both on the CPU are files of Fixtures/Graphs: CpuEventRockets and CpuEventRain.
internal static partial class TestGraphs
{
    public const int RainSplashDropletsPerEvent = 6;

    // The reader: K particles per event, each starting at its event (vertex Floor(Spawn Index ÷ K)).
    internal static void EventReader(GraphBuilder root, string name, string set, int perEvent, double speed, double up, double life,
        double gravity, double size, double[] color)
    {
        var spawn = new GraphBuilder();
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

        var update = new GraphBuilder();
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
    private static Guid AtEvent(GraphBuilder spawn, string set, int perEvent)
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

    private static void AddSystem(GraphBuilder root, string name, GraphBuilder spawn, GraphBuilder update, GraphSnapshot emission)
    {
        var particle = new GraphBuilder();
        particle.AddChild("ParticleEmission", "Emission", emission);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.Add("CpuParticleSpriteDraw", "Procedural glow");
        particle.Wire(material, draw, "material", "value");
        var system = root.AddChild("CpuParticle", name, particle.Graph, ("capacity", "int", 4096));
        var texture = root.Add("ProceduralTexture", name + " texture");
        var procedural = root.Add("ProceduralMaterial", name + " material", ("blend", "string", "additive"));
        root.Wire(texture, procedural, "texture0", "value");
        root.Wire(procedural, system, CpuParticleSchema.PortId(material), "value");
    }
}
