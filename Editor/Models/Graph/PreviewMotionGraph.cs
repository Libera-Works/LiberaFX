using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// The Motion graph of the preview (#187, docs/design/motion-graph.md): where each copy of the effect stands while the author
/// watches it. A small value graph in a hidden container at the document root, like the Attribute Graph. It belongs to the
/// document and never to the effect: <see cref="Strip"/> takes it out before anything compiles, sends, lists or copies an effect.
/// Circle, Sphere and Random scatter are ready-made graphs of the same kind, made from the settings of the panel.
/// </summary>
public static class PreviewMotionGraph
{
    public const string ContainerKind = "PreviewMotionLayer";
    /// <summary>The graph's input: which copy it runs for.</summary>
    public const string CopyKind = "PreviewCopy";
    public static readonly Guid ContainerTypeId = Guid.Parse("a17e0000-82d7-4b6a-9f15-6e2d0a7b5c08");

    public static bool Is(GraphNodeKind kind) => kind.Value == ContainerKind;

    public static GraphNodeSnapshot? Find(GraphSnapshot root) => root.Nodes.FirstOrDefault(node => Is(node.Kind));

    /// <summary>The effect without its Motion graph: what every other reader of a document works on.</summary>
    public static GraphSnapshot Strip(GraphSnapshot root) =>
        Find(root) is null ? root : root with { Nodes = root.Nodes.Where(node => !Is(node.Kind)).ToArray() };

    /// <summary>Puts a graph into the document's container, which is made when there is none.</summary>
    public static GraphSnapshot With(GraphSnapshot root, GraphSnapshot graph) => Find(root) is { } container
        ? root with { Nodes = root.Nodes.Select(node => node.Id == container.Id ? node with { ChildGraph = graph } : node).ToArray() }
        : root with { Nodes = [.. root.Nodes, Container(graph)] };

    /// <summary>The container node by itself, as the compiler takes it.</summary>
    public static GraphNodeSnapshot Container(GraphSnapshot graph)
    {
        var definition = GraphNodeDefinition.Find(new(ContainerKind))!;
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: graph);
    }

    internal static void ValidateRoot(GraphSnapshot root)
    {
        if (root.Nodes.Count(node => Is(node.Kind)) > 1) throw new InvalidDataException("A document has at most one Motion graph.");
        if (Find(root) is { ChildGraph: null }) throw new InvalidDataException("The Motion graph container has no graph.");
    }

    /// <summary>A new graph moves already: the copies stand in a ring that turns.</summary>
    public static GraphSnapshot CreateDefault() => Ring(2, .8);

    /// <summary>The graph of a choice in the Preview motion panel, or null: Stationary, Drag and Path are not graphs.</summary>
    public static GraphSnapshot? ReadyMade(PreviewMotion motion) => motion.Kind switch
    {
        PreviewMotionKind.Circle => Ring(motion.Radius, motion.Speed),
        PreviewMotionKind.Sphere => Sphere(motion.Radius, motion.Speed),
        PreviewMotionKind.Scatter => Scatter(motion),
        PreviewMotionKind.Graph => CreateDefault(),
        _ => null
    };

    // One copy goes round in a circle; several stand in the ring at equal distances.
    private static GraphSnapshot Ring(double radius, double speed)
    {
        var graph = new Writer();
        var copy = graph.Add(CopyKind, "Preview Copy", 0, 0);
        var part = graph.Add("Divide", "Part of the ring", 1, 0);
        graph.Wire(copy, "index", part, "a");
        graph.Wire(copy, "count", part, "b");
        var start = graph.Add("Multiply", "Angle in the ring", 2, 0, ("b", 2 * Math.PI));
        graph.Wire(part, null, start, "a");
        var turn = Turn(graph, speed);
        var angle = graph.Add("Add", "Angle", 3, 0);
        graph.Wire(start, null, angle, "a");
        graph.Wire(turn, null, angle, "b");
        var size = graph.Value("Radius (m)", radius, 3, 2);
        var (x, z) = Round(graph, angle, size);
        graph.Out(graph.Place(x, null, z), null);
        return graph.Graph;
    }

    // Round the ball: the height swings slower than the turn, so the path does not close soon.
    private static GraphSnapshot Sphere(double radius, double speed)
    {
        var graph = new Writer();
        var angle = Turn(graph, speed);
        var swing = graph.Add("Multiply", "Slower", 2, 0, ("b", .7));
        graph.Wire(angle, null, swing, "a");
        var wave = graph.Add("Sin", "Up and down", 3, 0);
        graph.Wire(swing, null, wave, "a");
        var elevation = graph.Add("Multiply", "Elevation", 4, 0, ("b", Math.PI * .5));
        graph.Wire(wave, null, elevation, "a");
        var size = graph.Value("Radius (m)", radius, 3, 2);
        var (across, up) = Round(graph, elevation, size, 5);
        var (x, z) = Round(graph, angle, across, 7);
        graph.Out(graph.Place(x, up, z, 9), null, 11);
        return graph.Graph;
    }

    // A place in the box for each copy, a new one in each loop: the Random nodes read the copy's Seed. Their Sample Index is typed,
    // so the places do not depend on the ids of the nodes.
    private static GraphSnapshot Scatter(PreviewMotion motion)
    {
        var graph = new Writer();
        var size = motion.ScatterSize;
        var seed = (double)(ushort)motion.ScatterSeed;
        var place = graph.Add("RandomVector3", "Place in the box", 0, 0, ("sampleIndex", 1d), ("nodeSeed", seed));
        graph.Set(place, "min", "vector3", new[] { -size.X, -size.Y, -size.Z });
        graph.Set(place, "max", "vector3", new[] { size.X, size.Y, size.Z });
        var matrix = graph.Add("Transform", "Transform", 3, 0);
        graph.Wire(place, "value", matrix, "position");
        if (motion.ScatterRandomYaw)
        {
            var yaw = graph.Add("RandomFloat", "Random turn", 0, 3, ("sampleIndex", 2d), ("nodeSeed", seed), ("max", 360d));
            var rotation = graph.Add("ComposeVector3", "Around Y", 2, 3);
            graph.Wire(yaw, "value", rotation, "y");
            graph.Wire(rotation, "value", matrix, "rotation");
        }
        graph.Out(matrix, "value", 4);
        return graph.Graph;
    }

    private static Guid Turn(Writer graph, double speed)
    {
        var time = graph.Add("Time", "Time", 0, 2);
        var turn = graph.Add("Multiply", "Turned so far", 1, 2);
        graph.Wire(time, null, turn, "a");
        graph.Wire(graph.Value("Speed (radians per second)", speed, 0, 3), null, turn, "b");
        return turn;
    }

    private static (Guid Cosine, Guid Sine) Round(Writer graph, Guid angle, Guid radius, int column = 4)
    {
        Guid Side(string kind, string name, int row)
        {
            var wave = graph.Add(kind, name, column, row);
            graph.Wire(angle, null, wave, "a");
            var length = graph.Add("Multiply", name + " × Radius", column + 1, row);
            graph.Wire(wave, "value", length, "a");
            graph.Wire(radius, null, length, "b");
            return length;
        }
        return (Side("Cos", "Cosine", 0), Side("Sin", "Sine", 1));
    }

    private sealed class Writer
    {
        private readonly List<GraphNodeSnapshot> _nodes = [];
        private readonly List<GraphConnectionSnapshot> _edges = [];
        public GraphSnapshot Graph => new(_nodes.ToArray(), _edges.ToArray());

        public Guid Add(string kind, string name, int column, int row, params (string Id, double Value)[] values)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
            _nodes.Add(new(Guid.NewGuid(), definition.Kind, name, 60 + column * 380, 60 + row * 280, definition.PortType, definition.PortCategory,
                Parameters: values.Length == 0 ? null : values.Select(item => new NodeParameterSnapshot(item.Id, "float", JsonSerializer.SerializeToElement(item.Value))).ToArray()));
            return _nodes[^1].Id;
        }

        public Guid Value(string name, double value, int column, int row) => Add("Float", name, column, row, ("value", value));

        public void Set(Guid id, string parameter, string type, object value)
        {
            var index = _nodes.FindIndex(node => node.Id == id);
            _nodes[index] = _nodes[index] with { Parameters = [.. _nodes[index].Parameters ?? [], new(parameter, type, JsonSerializer.SerializeToElement(value))] };
        }

        // Named ports only where a node declares them: the plain math nodes have one output without a name.
        public void Wire(Guid source, string? output, Guid target, string input)
        {
            var kind = _nodes.Single(node => node.Id == source).Kind;
            output ??= GraphNodeDefinition.Find(kind)!.OutputPorts is { Count: > 0 } ports ? ports[0].Id : null;
            _edges.Add(new(source, target, input, output));
        }

        public Guid Place(Guid x, Guid? y, Guid z, int column = 6)
        {
            var position = Add("ComposeVector3", "Position", column, 0);
            Wire(x, null, position, "x");
            if (y is { } height) Wire(height, null, position, "y");
            Wire(z, null, position, "z");
            var transform = Add("Transform", "Transform", column + 1, 0);
            Wire(position, null, transform, "position");
            return transform;
        }

        public void Out(Guid matrix, string? output, int column = 8)
        {
            var id = Add(RenderGraphSchema.OutputKind, "Render Output", column, 0);
            Set(id, RenderGraphSchema.RendererTypeParameter, "string", ContainerTypeId.ToString("D"));
            Wire(matrix, output, id, "matrix");
        }
    }
}
