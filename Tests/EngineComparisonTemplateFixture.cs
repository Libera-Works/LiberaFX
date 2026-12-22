using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

// #151 stage 0: the engine's Fountain template (Niagara, Unreal) rebuilt as a LIBERA FX graph, the fair speed
// baseline every later #151 stage reports against (docs/design/cpu-particle-speed.md). It starts from the bundled
// CpuFountain sample (same container, sprite renderer and fade curve) and changes what the template does
// differently. Values come from the template's inventory (Benchmark.LiberaComparison.Niagara.Inventory, rapid iteration
// parameters); the template's centimetres become metres.
internal static class EngineComparisonTemplateFixture
{
    // The template as shipped (UE 5.9 /Niagara/DefaultAssets/Templates/Emitters/Fountain), cm -> m, Z up -> Y up.
    const double Rate = 10000;                    // the comparison's rate (the template ships Spawn Rate 90)
    const double LifeMin = 1.4, LifeMax = 1.75;   // Initialize Particle: Lifetime Min/Max
    const double SizeMin = .06, SizeMax = .12;    // Initialize Particle: Uniform Sprite Size Min/Max 6-12 cm
    // Initialize Particle's Mass 0.75-1.25 has no counterpart: LIBERA FX's mass is for the Constraint Solver only.
    const double SphereRadius = .08;              // Shape Location: Sphere Radius 8 cm (volume)
    const double ConeDegrees = 32;                // Add Velocity: In Cone, Cone Angle
    const double SpeedMin = 5, SpeedMax = 8.5;    // Add Velocity: Velocity Speed = Random Range Float 500-850 cm/s
    const double SpeedFalloff = .5;               // Add Velocity: Speed Falloff From Cone Axis
    const double Gravity = -9.8;                  // Gravity Force -980 cm/s2
    const double Drag = .25;                      // Drag
    const int Capacity = 20000;                   // > Rate * LifeMax live particles

    public static GraphSnapshot Create(GraphSnapshot sample)
    {
        var container = sample.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var particle = container.ChildGraph ?? throw new InvalidDataException("CpuFountain has no particle graph.");
        particle = particle with { Nodes = particle.Nodes.Select(node => node.Kind.Value switch
        {
            "CpuParticleSpawn" => node with { ChildGraph = Spawn(node.ChildGraph!) },
            "CpuParticleUpdate" => node with { ChildGraph = Update(node.ChildGraph!) },
            _ => node,
        }).ToArray() };
        return sample with { Nodes = sample.Nodes.Select(node => node.Id != container.Id ? node : node with
        {
            ChildGraph = particle,
            Parameters =
            [
                .. node.Parameters!.Where(item => item.Id is not "rate" and not "capacity"),
                new("rate", "float", JsonSerializer.SerializeToElement(Rate)),
                new("capacity", "int", JsonSerializer.SerializeToElement(Capacity)),
            ],
        }).ToArray() };
    }

    // Initialize Particle (random lifetime, sprite size and rotation), Shape Location (sphere volume) and Add
    // Velocity (In Cone with speed falloff, random speed).
    static GraphSnapshot Spawn(GraphSnapshot graph)
    {
        var g = new Editable(graph);
        var output = g.Find("Spawn output");
        g.Remove("Particle lifetime", "Glow diameter", "Deterministic random direction", "Horizontal spread", "Upward velocity");
        var attributes = g.Add("CpuParticleAttributesInput", "Particle seed");
        Guid Random(string name, double sampleIndex, double min, double max)
        {
            var random = g.Add("RandomFloat", name, ("sampleIndex", "float", sampleIndex), ("min", "float", min), ("max", "float", max));
            g.Wire(attributes, random, "seed", "seed");
            return random;
        }
        g.Wire(Random("Lifetime", 7, LifeMin, LifeMax), output, "life", "value");
        // Shape Location: a point in the 8 cm sphere around the emitter (the sample wires the emitter position).
        var position = g.Source(output, "position");
        g.Unwire(position.Node, output, "position");
        var inBall = g.Add("RandomInSphere", "In a ball", ("sampleIndex", "float", 21d));
        g.Wire(attributes, inBall, "seed", "seed");
        var sphere = g.Add("MultiplyVector3", "Sphere volume", ("b", "vector3", new[] { SphereRadius, SphereRadius, SphereRadius }));
        g.Wire(inBall, sphere, "a", "value");
        var placed = g.Add("AddVector3", "Emitter + sphere");
        g.Wire(position.Node, placed, "a", position.Port);
        g.Wire(sphere, placed, "b");
        g.Wire(placed, output, "position");
        g.Wire(Random("Sprite rotation", 12, 0, 2 * Math.PI), output, "rotation", "value");
        var size = Random("Sprite size", 8, SizeMin, SizeMax);
        var square = g.Add("ComposeVector2", "Square sprite");
        g.Wire(size, square, "x", "value");
        g.Wire(size, square, "y", "value");
        g.Wire(square, output, "size", "value");
        // In Cone around up: cos(theta) uniform in [cos(cone), 1], phi uniform in [0, 2 pi).
        var cosTheta = Random("Cone cos", 9, Math.Cos(ConeDegrees * Math.PI / 180), 1);
        var phi = Random("Cone turn", 10, 0, 2 * Math.PI);
        var cosSquared = g.Add("Multiply", "cos squared");
        g.Wire(cosTheta, cosSquared, "a", "value");
        g.Wire(cosTheta, cosSquared, "b", "value");
        var sinSquared = g.Add("Subtract", "sin squared", ("a", "float", 1d));
        g.Wire(cosSquared, sinSquared, "b");
        var sinTheta = g.Add("Sqrt", "sin theta");
        g.Wire(sinSquared, sinTheta, "a");
        var cosPhi = g.Add("Cos", "cos phi");
        var sinPhi = g.Add("Sin", "sin phi");
        g.Wire(phi, cosPhi, "a", "value");
        g.Wire(phi, sinPhi, "a", "value");
        var x = g.Add("Multiply", "cone x");
        var z = g.Add("Multiply", "cone z");
        g.Wire(sinTheta, x, "a", "value");
        g.Wire(cosPhi, x, "b", "value");
        g.Wire(sinTheta, z, "a", "value");
        g.Wire(sinPhi, z, "b", "value");
        var direction = g.Add("ComposeVector3", "Cone direction");
        g.Wire(x, direction, "x");
        g.Wire(cosTheta, direction, "y", "value");
        g.Wire(z, direction, "z");
        var speed = Random("Speed", 11, SpeedMin, SpeedMax);
        // Speed Falloff From Cone Axis: the speed drops linearly to (1 - falloff) at the cone's edge.
        var edge = g.Add("Subtract", "1 - cos theta", ("a", "float", 1d));
        g.Wire(cosTheta, edge, "b", "value");
        var falloff = g.Add("Multiply", "edge fraction x falloff", ("b", "float", SpeedFalloff / (1 - Math.Cos(ConeDegrees * Math.PI / 180))));
        g.Wire(edge, falloff, "a");
        var keep = g.Add("Subtract", "speed kept", ("a", "float", 1d));
        g.Wire(falloff, keep, "b");
        var falling = g.Add("Multiply", "Speed after falloff");
        g.Wire(speed, falling, "a", "value");
        g.Wire(keep, falling, "b");
        var speed3 = g.Add("ComposeVector3", "Speed");
        foreach (var lane in new[] { "x", "y", "z" }) g.Wire(falling, speed3, lane);
        var velocity = g.Add("MultiplyVector3", "Velocity");
        g.Wire(direction, velocity, "a", "value");
        g.Wire(speed3, velocity, "b", "value");
        g.Wire(velocity, output, "velocity");
        return g.Graph;
    }

    // Gravity Force + Drag + Solve Forces and Velocity: v' = (v + g dt) / (1 + drag dt).
    static GraphSnapshot Update(GraphSnapshot graph)
    {
        var g = new Editable(graph);
        var motion = g.Find("Velocity + gravity");
        var input = g.Find("Particle attributes");
        var output = g.Find("Update output");
        g.Set(motion, "acceleration", "vector3", new[] { 0, Gravity, 0 });
        g.Unwire(motion, output, "velocity");
        var dragStep = g.Add("Multiply", "drag dt", ("b", "float", Drag));
        g.Wire(input, dragStep, "a", "stepDelta");
        var denominator = g.Add("Add", "1 + drag dt", ("b", "float", 1d));
        g.Wire(dragStep, denominator, "a");
        var factor = g.Add("Divide", "Drag factor", ("a", "float", 1d));
        g.Wire(denominator, factor, "b");
        var factor3 = g.Add("ComposeVector3", "Drag factor xyz");
        foreach (var lane in new[] { "x", "y", "z" }) g.Wire(factor, factor3, lane);
        var damped = g.Add("MultiplyVector3", "Velocity after drag");
        g.Wire(motion, damped, "a", "velocity");
        g.Wire(factor3, damped, "b", "value");
        g.Wire(damped, output, "velocity");
        return g.Graph;
    }

    sealed class Editable(GraphSnapshot graph)
    {
        readonly List<GraphNodeSnapshot> _nodes = [.. graph.Nodes];
        readonly List<GraphConnectionSnapshot> _edges = [.. graph.Connections];
        public GraphSnapshot Graph => graph with { Nodes = _nodes.ToArray(), Connections = _edges.ToArray() };

        public Guid Find(string name) => _nodes.Single(node => node.Name == name).Id;

        public void Remove(params string[] names)
        {
            var ids = names.Select(Find).ToHashSet();
            _nodes.RemoveAll(node => ids.Contains(node.Id));
            _edges.RemoveAll(edge => ids.Contains(edge.SourceNodeId) || ids.Contains(edge.TargetNodeId));
        }

        public (Guid Node, string? Port) Source(Guid target, string targetPort)
        {
            var edge = _edges.Single(item => item.TargetNodeId == target && item.TargetPortId == targetPort);
            return (edge.SourceNodeId, edge.SourcePortId);
        }

        public void Unwire(Guid source, Guid target, string targetPort) =>
            _edges.RemoveAll(edge => edge.SourceNodeId == source && edge.TargetNodeId == target && edge.TargetPortId == targetPort);

        public void Set(Guid id, string parameter, string type, object value)
        {
            var index = _nodes.FindIndex(node => node.Id == id);
            var node = _nodes[index];
            _nodes[index] = node with { Parameters =
                [.. (node.Parameters ?? []).Where(item => item.Id != parameter), new(parameter, type, JsonSerializer.SerializeToElement(value))] };
        }

        public Guid Add(string kind, string name, params (string Id, string Type, object Value)[] values)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
            var id = Guid.NewGuid();
            _nodes.Add(new(id, definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value))).ToArray()));
            return id;
        }

        public void Wire(Guid source, Guid target, string targetPort, string? sourcePort = null) =>
            _edges.Add(new(source, target, targetPort, sourcePort));
    }
}
