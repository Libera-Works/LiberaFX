using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using static LiberaFx.Tests.FinishFixtures;

namespace LiberaFx.Tests;

/// <summary>
/// #562 what a Render Graph reads besides the particle's own attributes, render-values.lfxp and render-values-gpu.lfxp of --effect-node-fixtures: the same card
/// on the CPU and on the GPU, in a Spawnable Group with a Life Time of 2 s that the game's Signal "go" spawns, so that the ages of the effect and of its scope differ.
/// Eight particles are born at once. For each entry of <see cref="Rows"/> a Sprite Renderer draws them as a row of grey squares, 1 m apart: x = the Particle ID, y = the row,
/// the grey = the value. render-values.txt has the names of the rows.
/// </summary>
internal static class RenderValuesFixture
{
    public const string File = "render-values.lfxp", GpuFile = "render-values-gpu.lfxp", Names = "render-values.txt";
    public const int Particles = 8;

    /// <summary>A node, its output, and how its number becomes one from 0 to 1: times, plus.</summary>
    private sealed record Row(string Node, string? Port, double Times, double Plus = 0, params NodeParameterSnapshot[] Parameters)
    {
        /// <summary>What render-values.txt calls the row.</summary>
        public string Name { get; init; } = Node;
        /// <summary>The inputs that the Particle ID goes to.</summary>
        public string[] Ids { get; init; } = [];
    }

    private static readonly NodeParameterSnapshot Three = Parameter("sampleIndex", "int", 3);
    private static readonly Row[] Rows =
    [
        new("RenderParticle", "id", 1.0 / 16),
        new("RandomFloat", "value", 1, 0, Three), new("RandomInt", "value", .1, 0, Three), new("RandomVector3", "value", 1, 0, Three), new("RandomUnitSphere", "value", .5, .5), new("RandomInSphere", "value", .5, .5),
        new("GradientNoise", "value", .5, .5), new("Fbm", "value", .5, .5), new("Turbulence", "value", .5), new("CurlNoise", "value", .5, .5),
        new("EffectAge", "value", .5), new("EffectAge", "real", .5), new("InstanceAge", "value", .5), new("InstanceAge", "real", .5),
        new("DeltaTime", "value", 30), new("InstanceNormalizedAge", null, 1),
        // #464: 1 to 8 become 0.9 to 0.2; and a first range whose ends are both the Particle ID gives the lower end of the second.
        new("Remap", "value", 1, 0, Range(1, 8, .9, .2)) { Ids = ["a"] },
        new("Remap", "value", 1, 0, Range(0, 1, .4, .8)) { Name = "RemapWithoutWidth", Ids = ["a", "inLower", "inUpper"] },
        new("EvenDirections", "value", .5, .5, Parameter("count", "float", 8.0)) { Ids = ["number"] }, // #347
        // #347: red from 0.1 to 0.9 in the middle and back to 0.3, smooth between the keys; the position is the Particle ID / 8.
        new("ColorRamp", "value", 1, 0, Parameter("between", "string", ColorRampLowering.Smooth), Parameter("start", "color", new[] { .1, 0, 0, 1 }), Parameter("end", "color", new[] { .3, 0, 0, 1 }),
            new("keys", ColorKeysParameter.Type, ColorKeysParameter.ToJson([new(.5f, .9f, 0, 0, 1)])))
    ];

    private static NodeParameterSnapshot[] Range(params double[] numbers) =>
        [.. new[] { "inLower", "inUpper", "outLower", "outUpper" }.Zip(numbers, (id, number) => Parameter(id, "float", number))];

    public static void Write(string directory)
    {
        var graph = Graph(out var card);
        _ = RunsOnTests.Switch(graph, card, out var switched);
        foreach (var (file, made) in new[] { (File, graph), (GpuFile, switched) })
        {
            GraphValidator.ValidateDocument(made);
            System.IO.File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(made)));
        }
        System.IO.File.WriteAllText(Path.Combine(directory, Names), string.Concat(Rows.Select(row => $"{row.Name}.{row.Port ?? "value"} {row.Times:R} {row.Plus:R}\n")));
    }

    private static GraphSnapshot Graph(out Guid card)
    {
        var particles = WorldFieldTests.System("Rows", (_, _, _, _) => { }, (_, _, _, _) => { }, burst: Particles);
        var renderer = particles.ChildGraph!.Nodes.Single(node => node.Kind.Value == "CpuParticleSpriteDraw");
        var renderers = Rows.Select((row, index) => Renderer(renderer, row, index)).ToArray();
        var inputs = renderers.Select(item => RendererInputs.Create(item)).ToArray();
        particles = particles with
        {
            ChildGraph = new([.. particles.ChildGraph.Nodes.Where(node => CpuParticleSchema.IsStage(node.Kind)), .. renderers, .. inputs.SelectMany(item => item.Item1)],
                [.. inputs.SelectMany(item => item.Item2)])
        };
        card = particles.Id;
        var group = Node("SpawnableGroup") with { Name = "Scope", ChildGraph = new([Node("LifeTime", Parameter("seconds", "float", 2.0)), particles], []) };
        var go = Node("InputSignal", Parameter("name", "string", "go"));
        return new GraphSnapshot([go, group], [new(go.Id, group.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false }.Alike();
    }

    private static GraphNodeSnapshot Renderer(GraphNodeSnapshot like, Row row, int index)
    {
        var graph = RenderGraphSchema.CreateDefault(like.Kind);
        var particle = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId is not ("position" or "size" or "color")).ToList();
        GraphNodeSnapshot Add(GraphNodeSnapshot node) { nodes.Add(node); return node; }
        void Wire(GraphNodeSnapshot from, string? port, GraphNodeSnapshot to, string pin) => edges.Add(new(from.Id, to.Id, pin, port ?? GraphNodeDefinition.Find(from.Kind)!.OutputPorts?.FirstOrDefault()?.Id));

        var place = Add(Node("ComposeVector3", Parameter("y", "float", (double)index)));
        Wire(particle, "id", place, "x");
        Wire(place, "value", output, "position");
        Wire(Add(Node("FloatX2", Parameter("value", "vector2", new[] { .9, .9 }))), null, output, "size");

        var source = row.Node == "RenderParticle" ? particle : Add(Node(row.Node, row.Parameters));
        foreach (var pin in row.Ids) Wire(particle, "id", source, pin);
        if (GraphNodeDefinition.Find(source.Kind)!.InputPorts?.Any(port => port.Id == "octaves" || row.Node == "GradientNoise") == true)
        {
            var at = Add(Node("ComposeVector3", Parameter("y", "float", .3), Parameter("z", "float", -.7)));
            var part = Add(Node("Multiply", Parameter("b", "float", .37)));
            Wire(particle, "id", part, "a");
            Wire(part, null, at, "x");
            Wire(at, "value", source, "position");
        }
        var port = row.Port;
        if (row.Node is "RandomVector3" or "RandomUnitSphere" or "RandomInSphere" or "CurlNoise" or "EvenDirections") // three numbers: the first
        {
            var first = Add(Node("BreakVector3"));
            Wire(source, port, first, "a");
            (source, port) = (first, "x");
        }
        if (row.Node == "ColorRamp")
        {
            var (part, vector, red) = (Add(Node("Multiply", Parameter("b", "float", 1.0 / Particles))), Add(Node("ColorToVector4")), Add(Node("BreakVector4")));
            Wire(particle, "id", part, "a");
            Wire(part, null, source, "position");
            Wire(source, port, vector, "a");
            Wire(vector, null, red, "a");
            (source, port) = (red, "x");
        }
        var (times, plus) = (Add(Node("Multiply", Parameter("b", "float", row.Times))), Add(Node("Add", Parameter("b", "float", row.Plus))));
        var (four, color) = (Add(Node("ComposeVector4", Parameter("a", "float", 1d))), Add(Node("Vector4ToColor")));
        Wire(source, port, times, "a");
        Wire(times, null, plus, "a");
        foreach (var pin in new[] { "r", "g", "b" }) Wire(plus, null, four, pin);
        Wire(four, "value", color, "a");
        Wire(color, null, output, "color");
        return like with { Id = Guid.NewGuid(), Name = $"{row.Node} {port}", ChildGraph = graph with { Nodes = nodes, Connections = edges } };
    }
}
