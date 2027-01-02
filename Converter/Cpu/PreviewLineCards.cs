using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>What the live preview draws over the effect, to show why a particle moves as it does (#510).</summary>
[Flags]
public enum PreviewLines { None = 0, Speed = 1, Shapes = 2 }

/// <summary>
/// #510 (docs/design/preview-lines.md): the lines of the live preview are cards, put into the copy of the graph that is compiled for it, before
/// a Particle card goes to the CPU or the GPU. Everything behind this step draws them as what they are: a Sprite Renderer that lies along
/// the Velocity, and a Direct Draw with a ribbon around each Collide shape. They read the particles and write nothing.
/// </summary>
internal static class PreviewLineCards
{
    /// <summary>A line is as long as the particle's way in this time.</summary>
    public const double Seconds = 0.1;
    /// <summary>About as many lines of one system are drawn when it is full.</summary>
    public const int Most = 1024;
    private const double Slim = 0.04; // the width of a line of speed, of its length
    private const double Inset = 0.01; // of an edge: two points at a corner keep both edges straight
    private const double Ground = 2; // a plane has no end; this is what is shown of it, to each side
    private const string Space = "preview-lines";

    /// <param name="hidden">What the preview does not show; a system that is hidden has no lines.</param>
    public static GraphSnapshot Add(GraphSnapshot graph, PreviewLines lines, IReadOnlySet<Guid>? hidden) =>
        lines == PreviewLines.None ? graph : Visit(graph, lines, hidden ?? new HashSet<Guid>(), []);

    /// <summary>The Collide cards whose shape cannot be drawn, because the stage calculates it for each particle.</summary>
    public static IReadOnlyList<string> Undrawn(GraphSnapshot document)
    {
        var undrawn = new List<string>();
        try { Visit(VariableLowering.Lower(GroupExposedItems.Materialize(FixedChoiceLowering.Lower(document))), PreviewLines.Shapes, new HashSet<Guid>(), undrawn); }
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or KeyNotFoundException) { } // the compiler tells what is wrong with the graph
        return undrawn;
    }

    private static GraphSnapshot Visit(GraphSnapshot scope, PreviewLines lines, IReadOnlySet<Guid> hidden, List<string> undrawn)
    {
        var nodes = new List<GraphNodeSnapshot>();
        var added = new List<GraphNodeSnapshot>();
        var edges = scope.Connections.ToList();
        foreach (var node in scope.Nodes)
        {
            if (node.ChildGraph is not { } child || GraphLayers.IsLayer(node.Kind)) { nodes.Add(node); continue; }
            if (!CpuParticleSchema.IsContainer(node.Kind)) { nodes.Add(node with { ChildGraph = Visit(child, lines, hidden, undrawn) }); continue; }
            if (hidden.Contains(node.Id)) { nodes.Add(node); continue; }
            if (lines.HasFlag(PreviewLines.Shapes)) Shapes(scope, node, added, edges, undrawn);
            nodes.Add(lines.HasFlag(PreviewLines.Speed) ? node with { ChildGraph = child with { Nodes = [.. child.Nodes, Speed(node)] } } : node);
        }
        return scope with { Nodes = [.. nodes, .. added], Connections = edges.ToArray() };
    }

    /// <summary>A sprite from the particle along its Velocity. At rest its size is 0.</summary>
    private static GraphNodeSnapshot Speed(GraphNodeSnapshot card)
    {
        var (nodes, edges) = (new List<GraphNodeSnapshot>(), new List<GraphConnectionSnapshot>());
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        var b = new CameraLoweringBuilder(Space, card, nodes, edges);
        CameraLoweringBuilder.Source Particle(string port) => new(b.Node(RenderGraphSchema.ParticleKind, "particle"), port);
        CameraLoweringBuilder.Source Times(string role, CameraLoweringBuilder.Source value, double by) => b.Op("Multiply", role, ("a", value), ("b", b.Float(role + ".by", by)));
        var half = b.Op("MultiplyVector3", "half", ("a", Particle("velocity")), ("b", b.Vector3("half.by", [Seconds / 2, Seconds / 2, Seconds / 2])));
        var middle = b.Op("AddVector3", "middle", ("a", Particle("position")), ("b", half));
        var length = Times("length", b.Op("LengthVector3", "speed", ("a", Particle("velocity"))), Seconds);
        var capacity = CpuParticleCompilation.Parameter(card, "capacity").GetDouble();
        if (capacity > Most)
            length = b.Op("Multiply", "few", ("a", length), ("b", b.Op("Step", "picked", ("a", b.Float("share", Most / capacity)), ("b", Particle("seed")))));
        var size = b.Op("ComposeVector2", "size", ("x", Times("width", length, Slim)), ("y", length));
        var facing = b.Node(RenderGraphOrientationLowering.FacingKind, "facing", ("mode", "enum:4e7d6a10-5c1f-4b7e-9a10-000000000e01", RenderGraphOrientationLowering.Velocity));
        b.Wire(middle, facing, "position");
        var output = b.Node(RenderGraphSchema.OutputKind, "output", (RenderGraphSchema.RendererTypeParameter, "string", definition.TypeId.ToString("D")));
        b.Wire(middle, output, "position");
        b.Wire(new(facing, "right"), output, "right");
        b.Wire(new(facing, "up"), output, "up");
        b.Wire(size, output, "size");
        b.Wire(new(b.Node("Color", "color", ("value", "color", new[] { .2, .9, 1, 1 })), CameraLoweringBuilder.OutputPort("Color")), output, "color");
        return new(b.Id("renderer"), definition.Kind, "Speed", card.X, card.Y, definition.PortType, definition.PortCategory, ChildGraph: new(nodes.ToArray(), edges.ToArray()));
    }

    private static void Shapes(GraphSnapshot scope, GraphNodeSnapshot card, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, List<string> undrawn)
    {
        foreach (var stage in card.ChildGraph!.Nodes.Where(node => CpuParticleSchema.IsStage(node.Kind) && node.ChildGraph is not null))
        {
            if (!Any(stage.ChildGraph!)) continue;
            var flat = GroupBoundaryLowering.Lower(RerouteLowering.Lower(stage.ChildGraph!));
            foreach (var shape in flat.Nodes.Where(node => Centre(node) is not null && flat.Connections.Any(edge => edge.SourceNodeId == node.Id)))
                if (!Shape(scope, card, flat, shape, nodes, edges)) undrawn.Add(shape.Name);
        }
        static bool Any(GraphSnapshot graph) => graph.Nodes.Any(node => Centre(node) is not null || node.ChildGraph is { } child && Any(child));
    }

    private static string? Centre(GraphNodeSnapshot node) => CpuParticleSchema.Name(node.Kind) switch
    {
        "CollidePlane" => "point",
        "CollideSphere" or "CollideBox" => "center",
        _ => null
    };

    private static bool Shape(GraphSnapshot scope, GraphNodeSnapshot card, GraphSnapshot stage, GraphNodeSnapshot shape, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        var kind = CpuParticleSchema.Name(shape.Kind);
        if (Read(scope, card, stage, shape, Centre(shape)!) is not { } centre || Read(scope, card, stage, shape, kind switch
            { "CollidePlane" => "normal", "CollideSphere" => "sphereRadius", _ => "halfSize" }) is not { } size) return false;
        if (kind == "CollidePlane" && size.Wire is not null) return false;
        // What is a number goes into the points, what comes over a wire into the matrix.
        double[] scale = size.Wire is not null ? [1, 1, 1] : [.. size.Number.Select(value => Math.Max(value, 0))];
        if (scale.Length == 1) scale = [scale[0], scale[0], scale[0]];
        var points = kind switch
        {
            "CollidePlane" => Plane(size.Number),
            "CollideSphere" => Sphere(scale),
            _ => Box(scale)
        };
        if (centre.Wire is null) points = [.. points.Select(point => Sum(point, centre.Number, 1))];
        var width = kind == "CollidePlane" ? .02 : size.Wire is not null ? .01 : Math.Clamp(scale.Max() * .015, .002, .05);
        var b = new CameraLoweringBuilder(Space, shape, nodes, edges);
        var list = b.Node("RibbonPointList", "points", ("pointCount", "int", points.Length), ("pointData", "string",
            JsonSerializer.Serialize(points.Select(point => new { position = point, width = 1d, color = new[] { 1d, 1, 1, 1 } }))));
        var definition = GraphNodeDefinition.Find(RibbonRendererSchema.CpuKind)!;
        var ribbon = new GraphNodeSnapshot(b.Id("ribbon"), definition.Kind, shape.Name, shape.X, shape.Y, definition.PortType, definition.PortCategory,
            Parameters: [new("width", "float", JsonSerializer.SerializeToElement(width)), new("tint", "vector4", JsonSerializer.SerializeToElement(new[] { 1, .55, .1, 1 }))],
            ChildGraph: Settled(b, RenderGraphSchema.CreateDefault(definition.Kind)));
        var draw = b.Named(DirectDrawSchema.KindName, "draw", shape.Name);
        var at = nodes.FindIndex(node => node.Id == draw);
        nodes[at] = nodes[at] with { ChildGraph = new([ribbon], []) };
        edges.Add(new(list, draw, RibbonRendererSchema.PointsPin(ribbon.Id), null));
        var placed = scope.Connections.FirstOrDefault(edge => edge.TargetNodeId == card.Id && edge.TargetPortId == "drawMatrix");
        if (centre.Wire is null && size.Wire is null)
        {
            if (placed is not null) edges.Add(placed with { TargetNodeId = draw });
            return true;
        }
        var matrix = b.Node("Transform", "matrix");
        if (placed is not null) edges.Add(placed with { TargetNodeId = matrix, TargetPortId = "parent" });
        if (centre.Wire is { } place) edges.Add(place with { TargetNodeId = matrix, TargetPortId = "position" });
        if (size.Wire is { } wired)
            b.Wire(size.Number.Length == 3 ? new(wired.SourceNodeId, wired.SourcePortId) : b.Op("ScalarToVector3", "scale", ("a", new(wired.SourceNodeId, wired.SourcePortId))), matrix, "scale");
        b.Wire(new(matrix, "value"), draw, "drawMatrix");
        return true;
    }

    /// <summary>A number, or a wire of the scope that brings it.</summary>
    private sealed record Value(double[] Number, GraphConnectionSnapshot? Wire = null);

    // Nothing when the stage calculates the value.
    private static Value? Read(GraphSnapshot scope, GraphNodeSnapshot card, GraphSnapshot stage, GraphNodeSnapshot shape, string port)
    {
        static double[] Numbers(JsonElement value) => value.ValueKind == JsonValueKind.Array ? [.. value.EnumerateArray().Select(item => item.GetDouble())] : [value.GetDouble()];
        if (stage.Connections.FirstOrDefault(edge => edge.TargetNodeId == shape.Id && edge.TargetPortId == port) is not { } edge)
            return new(Numbers(CpuParticleCompilation.Parameter(shape, port)));
        var source = stage.Nodes.First(node => node.Id == edge.SourceNodeId);
        if (CpuParticleSchema.Name(source.Kind) is not ("FloatX3" or "Float" or "CpuParticleInputVector3" or "CpuParticleInputFloat")) return null;
        var outer = CpuParticleSchema.IsInput(source.Kind) ? scope.Connections.FirstOrDefault(wire => wire.TargetNodeId == card.Id && wire.TargetPortId == CpuParticleSchema.PortId(source.Id)) : null;
        return new(Numbers(CpuParticleCompilation.Parameter(source, "value")), outer);
    }

    // The default graph with ids of its own each time gets ids that are the same in every compile.
    private static GraphSnapshot Settled(CameraLoweringBuilder b, GraphSnapshot graph)
    {
        var ids = graph.Nodes.Select((node, index) => (node.Id, To: b.Id("graph" + index))).ToDictionary(item => item.Id, item => item.To);
        return graph with
        {
            Nodes = [.. graph.Nodes.Select(node => node with { Id = ids[node.Id] })],
            Connections = [.. graph.Connections.Select(edge => edge with { SourceNodeId = ids[edge.SourceNodeId], TargetNodeId = ids[edge.TargetNodeId] })]
        };
    }

    // One ribbon goes over all twelve edges, three of them twice.
    private static double[][] Box(double[] half) => Edges([.. new[] { 0, 1, 3, 2, 0, 4, 5, 1, 5, 7, 3, 7, 6, 2, 6, 4 }
        .Select(corner => new[] { (corner & 1) == 0 ? -half[0] : half[0], (corner & 2) == 0 ? -half[1] : half[1], (corner & 4) == 0 ? -half[2] : half[2] })]);

    // A square with its diagonal to the middle, and the Normal. The Normal is made as the node makes it: up when it is 0.
    private static double[][] Plane(double[] normal)
    {
        var length = Math.Sqrt(normal.Sum(value => value * value));
        double[] up = length > 1e-6 ? [.. normal.Select(value => value / length)] : [0, 1, 0];
        var side = Cross(up, Math.Abs(up[1]) < .9 ? [0, 1, 0] : [0, 0, 1]);
        length = Math.Sqrt(side.Sum(value => value * value));
        side = [.. side.Select(value => value / length)];
        var other = Cross(up, side);
        double[] At(double x, double y) => Sum([.. side.Select(value => value * x)], other, y);
        return Edges([At(-Ground, -Ground), At(Ground, -Ground), At(Ground, Ground), At(-Ground, Ground), At(-Ground, -Ground), [0, 0, 0], [.. up.Select(value => value / 2)]]);
    }

    // Three circles in one line: around Z and around Y from X on, a quarter more to Z, and from there around X.
    private static double[][] Sphere(double[] radius)
    {
        const int parts = 16;
        static (double Sin, double Cos) Turn(int part) => Math.SinCos(part * 2 * Math.PI / parts);
        IEnumerable<double[]> unit =
        [
            .. Enumerable.Range(0, parts + 1).Select(Turn).Select(turn => new[] { turn.Cos, turn.Sin, 0 }),
            .. Enumerable.Range(1, parts + parts / 4).Select(Turn).Select(turn => new[] { turn.Cos, 0, turn.Sin }),
            .. Enumerable.Range(1, parts).Select(Turn).Select(turn => new[] { 0, turn.Sin, turn.Cos })
        ];
        return [.. unit.Select(point => new[] { point[0] * radius[0], point[1] * radius[1], point[2] * radius[2] })];
    }

    private static double[][] Edges(double[][] corners) => [.. corners.Zip(corners.Skip(1)).SelectMany(edge =>
    {
        double[] way = Sum(edge.Second, edge.First, -1);
        return new[] { Sum(edge.First, way, Inset), Sum(edge.Second, way, -Inset) };
    })];

    private static double[] Sum(double[] a, double[] b, double times) => [a[0] + b[0] * times, a[1] + b[1] * times, a[2] + b[2] * times];
    private static double[] Cross(double[] a, double[] b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
}
