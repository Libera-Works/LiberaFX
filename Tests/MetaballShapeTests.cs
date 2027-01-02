using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

// #489 (docs/design/metaball-shapes.md): a metaball that is a box, a capsule or a ring has fourteen floats more in its row; balls have none of them.
public static class MetaballShapeTests
{
    private static readonly string[] Balls = ["position", "radius", "weight", "color"];
    private static readonly (string Id, int Width)[] Shape = [("shape", 1), ("size", 3), ("melt", 1), ("xAxis", 3), ("yAxis", 3), ("zAxis", 3)];

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static GraphNodeSnapshot Node(string name, params (string Id, string Type, object Value)[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == name);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [.. parameters.Select(item => new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value)))]);
    }

    private static GraphNodeSnapshot With(GraphNodeSnapshot node, params (string Id, string Type, object Value)[] parameters) => node with
    {
        Parameters = [.. (node.Parameters ?? []).Where(old => parameters.All(item => item.Id != old.Id)),
            .. parameters.Select(item => new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value)))]
    };

    private static GraphNodeSnapshot Output(GraphNodeSnapshot card) => card.ChildGraph!.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);

    /// <summary>The card with these nodes in its Render Graph, and these edges in the place of what was on the same outputs.</summary>
    private static GraphNodeSnapshot Wired(GraphNodeSnapshot card, GraphNodeSnapshot[] nodes, GraphConnectionSnapshot[] edges)
    {
        var output = Output(card).Id;
        var taken = edges.Where(edge => edge.TargetNodeId == output).Select(edge => edge.TargetPortId).ToHashSet();
        return card with
        {
            ChildGraph = card.ChildGraph! with
            {
                Nodes = [.. card.ChildGraph.Nodes, .. nodes],
                Connections = [.. card.ChildGraph.Connections.Where(edge => edge.TargetNodeId != output || !taken.Contains(edge.TargetPortId)), .. edges]
            }
        };
    }

    private static void RequireRow(IEnumerable<(string Id, int Offset, int Width)> outputs, int stride, bool shaped, string what)
    {
        var row = outputs.ToArray();
        Require(row.Take(4).Select(output => output.Id).SequenceEqual(Balls) && stride == (shaped ? 23 : 9), $"{what}: position, radius, weight and color first, {stride} floats.");
        var at = 9;
        foreach (var ((id, width), index) in Shape.Select((item, index) => (item, index)))
        {
            if (shaped) Require(row.Length == 10 && row[4 + index] == (id, at, width), $"{what}: {id} is at {at}.");
            at += width;
        }
        Require(shaped || row.Length == 4, $"{what}: a ball has no output of a shape.");
    }

    public static void Run()
    {
        foreach (var name in new[] { "CpuParticleMetaballRenderer", "GpuParticleMetaballRenderer" })
        {
            var choices = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == name)
                .Parameters!.Single(item => item.Id == MetaballRenderer.ShapeParameter).Editor!.Choices!;
            Require(choices.Select(choice => choice.Value).SequenceEqual(MetaballRenderer.Shapes), $"{name}: the choices of Shape have the numbers of the shader.");

            (IEnumerable<(string, int, int)>, int, byte[]) Row(GraphNodeSnapshot card)
            {
                if (name[0] == 'C')
                {
                    var cpu = RenderGraphCompilation.Compile(card);
                    return (cpu.Outputs.Select(output => (output.Id, (int)output.Offset, (int)output.Width)), (int)cpu.Stride, cpu.Binary);
                }
                var state = new GpuEditorState();
                state = state with { Program = GpuBirthNumber.Keep(state.Program) }; // #562: a card below reads the Particle ID
                var gpu = GpuRenderGraph.Compile(card, state);
                return (gpu.Outputs.Select(output => (output.Id, (int)output.Offset, (int)output.Width)), (int)gpu.Stride, Convert.FromBase64String(gpu.Base64));
            }
            void Shows(GraphNodeSnapshot card, bool shaped, string what)
            {
                var (outputs, stride, _) = Row(card);
                RequireRow(outputs, stride, shaped, $"{name}, {what}");
            }

            // A new card has Orient Axes on the axes. As long as its particles are balls nothing of it is calculated.
            var ball = RenderGraphSchema.WithDefault(Node(name));
            var output = Output(ball).Id;
            var axes = ball.ChildGraph!.Connections.Where(edge => edge.TargetNodeId == output && edge.TargetPortId is "xAxis" or "yAxis" or "zAxis").ToArray();
            Require(axes.Length == 3, $"{name}: a new card turns its shape with the particle.");
            var unused = ball.ChildGraph.Nodes.Where(node => node.Kind.Value is RenderGraphOrientationLowering.OrientAxesKind or RenderGraphSchema.ContextKind).Select(node => node.Id).ToHashSet();
            var old = ball with { ChildGraph = ball.ChildGraph with
            {
                Nodes = [.. ball.ChildGraph.Nodes.Where(node => !unused.Contains(node.Id))],
                Connections = [.. ball.ChildGraph.Connections.Where(edge => !unused.Contains(edge.SourceNodeId) && !unused.Contains(edge.TargetNodeId))]
            } };
            Shows(ball, false, "a new card");
            Require(Row(ball).Item3.SequenceEqual(Row(old).Item3), $"{name}: balls compile to the program that they had before there were shapes.");
            Require(Row(With(ball, ("shape", "string", "sphere"))).Item3.SequenceEqual(Row(old).Item3), $"{name}: Sphere is the shape of a card that says none.");

            foreach (var shape in MetaballRenderer.Shapes.Skip(1)) Shows(With(ball, ("shape", "string", shape)), true, shape);
            Require(!Row(With(ball, ("shape", "string", "box"))).Item3.SequenceEqual(Row(With(ball, ("shape", "string", "ring"))).Item3), $"{name}: the program knows the shape of the card.");
            var particle = ball.ChildGraph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind).Id;
            Shows(Wired(ball, [], [new(particle, output, "shape", "id")]), true, "a shape for each particle");
            try { Row(With(ball, ("shape", "string", "cone"))); }
            catch (InvalidDataException error) when (error.Message.Contains("capsule", StringComparison.Ordinal)) { continue; }
            throw new InvalidOperationException($"{name}: a shape that there is not is refused.");
        }
    }

    // ---- What the engines draw (Tests/Engines/metaball_shapes.py has the same numbers) -----------------------------------------------

    private static GraphSnapshot WithRenderer(string sample, Func<GraphNodeSnapshot, GraphNodeSnapshot> change)
    {
        var graph = BundledSamples.Open(sample);
        return graph with { Nodes = [.. graph.Nodes.Select(system => system.ChildGraph is not { } child || !child.Nodes.Any(node => MetaballRenderer.Is(node.Kind)) ? system
            : system with { ChildGraph = child with { Nodes = [.. child.Nodes.Select(node => MetaballRenderer.Is(node.Kind) ? change(node) : node)] } })] };
    }

    // The particles 1 to count stand in a row along X, spacing apart, the middle one at x = 0; all others have no weight.
    private static GraphNodeSnapshot InARow(GraphNodeSnapshot card, int count, double spacing, double[] size, double melt, string? shape)
    {
        var made = RenderGraphSchema.WithDefault(With(card with { ChildGraph = null }, ("shape", "string", shape ?? "sphere"), ("isoLevel", "float", .5),
            ("voxelSize", "float", .04), ("maxGridResolution", "int", 96)));
        var output = Output(made).Id;
        var particle = made.ChildGraph!.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind).Id;
        var (from, apart, place) = (Node("Subtract", ("b", "float", (count + 1) / 2d)), Node("Multiply", ("b", "float", spacing)), Node("ComposeVector3", ("y", "float", .1)));
        var (left, weight) = (Node("Subtract", ("a", "float", count + 1d)), Node("Clamp"));
        var (box, reach) = (Node("FloatX3", ("value", "vector3", size)), Node("Float", ("value", "float", melt)));
        var turned = Turn().Select(axis => Node("FloatX3", ("value", "vector3", axis))).ToArray();
        var edges = new List<GraphConnectionSnapshot>
        {
            new(particle, from.Id, "a", "id"), new(from.Id, apart.Id, "a", null), new(apart.Id, place.Id, "x", null), new(place.Id, output, "position", "value"),
            new(particle, left.Id, "b", "id"), new(left.Id, weight.Id, "a", null), new(weight.Id, output, "weight", "value"),
            new(box.Id, output, "size", null), new(reach.Id, output, "melt", null),
            new(turned[0].Id, output, "xAxis", null), new(turned[1].Id, output, "yAxis", null), new(turned[2].Id, output, "zAxis", null)
        };
        if (shape is null) edges.Add(new(particle, output, "shape", "id"));
        return Wired(made, [from, apart, place, left, weight, box, reach, .. turned], [.. edges]);
    }

    // 50 degrees about X, then 20 degrees about Z: the three directions of every shape.
    private static double[][] Turn()
    {
        var ((sx, cx), (sz, cz)) = (Math.SinCos(50 * Math.PI / 180), Math.SinCos(20 * Math.PI / 180));
        return [[cz, sz, 0], [-sz * cx, cz * cx, sx], [sz * sx, -cz * sx, cx]];
    }

    public static void WriteFixtures(string directory)
    {
        foreach (var (sample, file) in new[] { ("CpuMetaball", "cpu"), ("GpuMetaball", "gpu") })
        {
            // A box, a capsule and a ring, each alone; and two boxes that melt into each other.
            File.WriteAllBytes(Path.Combine(directory, file + "-shapes.lfxp"), EffectBinary.Compile(WithRenderer(sample, card => InARow(card, 3, 1.3, [.8, 1.1, .8], .1, null))));
            File.WriteAllBytes(Path.Combine(directory, file + "-melt.lfxp"), EffectBinary.Compile(WithRenderer(sample, card => InARow(card, 2, .8, [.6, .6, .6], .5, "box"))));
        }
        File.WriteAllBytes(Path.Combine(directory, "direct-shapes.lfxp"), EffectBinary.Compile(WithRenderer("DirectMetaball", card => InARow(card, 1, 0, [1.6, .3, 1.6], .1, "ring"))));
    }
}
