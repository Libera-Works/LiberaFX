using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>What the live preview draws over the effect, to show why a particle moves as it does (#510).</summary>
[Flags]
public enum PreviewLines { None = 0, Speed = 1, Shapes = 2, Links = 4, Order = 8, Forces = 16 }

/// <summary>
/// #510 (docs/design/preview-lines.md): the lines of the live preview are cards, put into the copy of the graph that is compiled for it, before
/// a Particle card goes to the CPU or the GPU. Everything behind this step draws them as what they are: a Sprite Renderer that lies along
/// the Velocity, a Direct Draw with a ribbon around each Collide shape, and a thin Ribbon Renderer along a topology. They read the particles
/// and change nothing; forces need two attributes more, which only this copy has.
/// </summary>
internal static class PreviewLineCards
{
    /// <summary>A line is as long as the particle's way in this time.</summary>
    public const double Seconds = 0.1;
    /// <summary>The length of a line of force for an acceleration of 1 m/s²: gravity has about half a metre.</summary>
    public const double PerAcceleration = 0.05;
    /// <summary>No line of force is longer: a wall gives back a whole speed in one step.</summary>
    public const double Longest = 2;
    /// <summary>About as many lines of one system are drawn when it is full.</summary>
    public const int Most = 1024;
    private const double Slim = 0.04; // the width of a line of speed, of its length
    private const double Inset = 0.01; // of an edge: two points at a corner keep both edges straight
    private const double Ground = 2; // a plane has no end; this is what is shown of it, to each side
    private const string Space = "preview-lines";

    /// <param name="hidden">What the preview does not show; a system that is hidden has no lines.</param>
    public static GraphSnapshot Add(GraphSnapshot graph, PreviewLines lines, IReadOnlySet<Guid>? hidden) =>
        lines == PreviewLines.None ? graph : Visit(graph, lines, hidden ?? new HashSet<Guid>(), new(graph, lines));

    /// <summary>What has no line though it is switched on: Collide cards whose shape the stage calculates for each particle, topologies for which a GPU particle has no room, and particles that cannot keep their last Velocity.</summary>
    public static (IReadOnlyList<string> Shapes, IReadOnlyList<string> Topologies, IReadOnlyList<string> Forces) Undrawn(GraphSnapshot document, PreviewLines lines, IReadOnlySet<Guid>? hidden = null)
    {
        try
        {
            var graph = VariableLowering.Lower(GroupExposedItems.Materialize(FixedChoiceLowering.Lower(document)));
            var left = new Left(graph, lines);
            Visit(graph, lines, hidden ?? new HashSet<Guid>(), left);
            return (left.Shapes, left.Topologies, left.Forces);
        }
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or KeyNotFoundException) { return ([], [], []); } // the compiler tells what is wrong with the graph
    }

    /// <summary>
    /// What is left out. A GPU particle builds only so many topologies (the limit gpu-ribbon-draws), its Ribbon Renderers, Topology Points and Constraints
    /// included, so a line more must not be what stops the effect. Which particle a topology belongs to is known for those of a stage Connect; any
    /// other counts for every GPU particle, which is safe and rarely matters.
    /// </summary>
    private sealed class Left
    {
        private const int Everybody = 8;
        private readonly GraphSnapshot _root;
        private readonly Dictionary<string, Guid> _owners = new(StringComparer.Ordinal);
        private readonly Dictionary<string, int> _branches = new(StringComparer.Ordinal);
        private readonly Dictionary<Guid, int> _built = []; // of the GPU particles

        public List<string> Shapes { get; } = [];
        public List<string> Topologies { get; } = [];
        public List<string> Forces { get; } = [];

        public Left(GraphSnapshot root, PreviewLines lines)
        {
            _root = root;
            if ((lines & (PreviewLines.Links | PreviewLines.Order)) == 0) return;
            var all = Flat(root).ToArray();
            foreach (var card in all.Where(node => GraphLayers.IsParticle(node.Kind)))
            {
                if (!CpuParticleSchema.IsContainer(card.Kind) || RunsOnSetting.IsOnGpu(card)) _built.Add(card.Id, 0);
                foreach (var name in ParticleConnect.Topologies(card).SelectMany(ParticleConnect.Names)) _owners.TryAdd(name, card.Id);
            }
            if (_built.Count == 0) return;
            foreach (var node in all)
                foreach (var name in RibbonRendererSchema.Is(node.Kind) ? [TopologyLayer.Text(node, TopologyLayer.DrawParameter)] :
                         node.Kind == GraphLayers.ParticleConstraintKind ? ParticleConnect.Links(node) :
                         node.Kind.Value == PointSetTable.TopologyKind ? [TopologyLayer.Text(node, "topology")] : Array.Empty<string>())
                    if (name.Length > 0) foreach (var card in Cards(name)) _built[card] += Branches(name);
        }

        /// <summary>Whether a line along the topology has room; it takes it.</summary>
        public bool Takes(string topology)
        {
            var cards = Cards(topology);
            if (cards.Any(card => _built[card] + Branches(topology) > Everybody))
            {
                if (!Topologies.Contains(topology)) Topologies.Add(topology);
                return false;
            }
            foreach (var card in cards) _built[card] += Branches(topology);
            return true;
        }

        private Guid[] Cards(string topology) => _owners.TryGetValue(topology, out var owner) ? _built.ContainsKey(owner) ? [owner] : [] : [.. _built.Keys];
        private int Branches(string topology) => _branches.TryGetValue(topology, out var count) ? count : _branches[topology] = Math.Max(1, TopologyLayer.BranchCount(_root, topology));
        private static IEnumerable<GraphNodeSnapshot> Flat(GraphSnapshot graph) => graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? Flat(child).Prepend(node) : [node]);
    }

    private static GraphSnapshot Visit(GraphSnapshot scope, PreviewLines lines, IReadOnlySet<Guid> hidden, Left left)
    {
        var nodes = new List<GraphNodeSnapshot>();
        var added = new List<GraphNodeSnapshot>();
        var edges = scope.Connections.ToList();
        foreach (var node in scope.Nodes)
        {
            if (node.ChildGraph is not { } child || GraphLayers.IsLayer(node.Kind)) { nodes.Add(node); continue; }
            if (DirectDrawSchema.IsNode(node.Kind))
            {
                nodes.Add(!hidden.Contains(node.Id) && lines.HasFlag(PreviewLines.Order) ? Order(node, Drawn(child), left, added, edges) : node);
                continue;
            }
            if (!CpuParticleSchema.IsContainer(node.Kind)) { nodes.Add(node with { ChildGraph = Visit(child, lines, hidden, left) }); continue; }
            if (hidden.Contains(node.Id)) { nodes.Add(node); continue; }
            if (lines.HasFlag(PreviewLines.Shapes)) Shapes(scope, node, added, edges, left.Shapes);
            var card = lines.HasFlag(PreviewLines.Forces) ? Forces(node, left) : node;
            if (lines.HasFlag(PreviewLines.Speed)) card = With(card, Speed(node));
            if (lines.HasFlag(PreviewLines.Links)) card = Links(card, left);
            if (lines.HasFlag(PreviewLines.Order)) card = Order(card, ParticleConnect.Topologies(node).SelectMany(ParticleConnect.Names).Union(Drawn(child)), left, added, edges);
            nodes.Add(card);
        }
        return scope with { Nodes = [.. nodes, .. added], Connections = edges.ToArray() };
    }

    /// <summary>A line along the Velocity. At rest there is none.</summary>
    private static GraphNodeSnapshot Speed(GraphNodeSnapshot card) =>
        Line(card, "Speed", [.2, .9, 1, 1], b => Scaled(b, "way", new(b.Node(RenderGraphSchema.ParticleKind, "particle"), "velocity"), b.Float("seconds", Seconds)));

    /// <summary>
    /// A line along the change of the Velocity in the last step: everything that pushed the particle, a Constraint and a wall too. The Update of this
    /// copy of the card keeps the Velocity that it began with, and the length of its step, in two attributes behind the author's own.
    /// </summary>
    private static GraphNodeSnapshot Forces(GraphNodeSnapshot card, Left left)
    {
        const string before = Space + ".velocity", step = Space + ".step";
        var attributes = ParticleAttributeSchema.Read(card.Parameters);
        if (card.ChildGraph!.Nodes.FirstOrDefault(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleUpdate") is not { ChildGraph: { } update } stage ||
            update.Nodes.FirstOrDefault(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent") is not { } start || !HasRoom(card, attributes))
        {
            left.Forces.Add(card.Name);
            return card;
        }
        var (nodes, edges) = (update.Nodes.ToList(), update.Connections.ToList());
        var b = new CameraLoweringBuilder(Space, stage, nodes, edges);
        var self = b.Node("CpuParticleAttributesInput", "self");
        Guid Keep(string name, string type, string port)
        {
            var set = b.Node(ParticleAttributeSchema.SetKind, name, (ParticleAttributeSchema.Attribute, "string", name), (ParticleAttributeSchema.Type, "string", type));
            b.Wire(new(self, port), set, ParticleAttributeSchema.Value);
            return set;
        }
        var (first, second) = (Keep(before, "FloatX3", "velocity"), Keep(step, "Float", "stepDelta"));
        for (var index = 0; index < edges.Count; index++)
            if (edges[index].SourceNodeId == start.Id) edges[index] = edges[index] with { SourceNodeId = second, SourcePortId = "then" };
        b.Wire(new(start.Id, "then"), first, "signal");
        b.Wire(new(first, "then"), second, "signal");
        var kept = card with { ChildGraph = card.ChildGraph with { Nodes = [.. card.ChildGraph.Nodes.Select(node => node.Id == stage.Id ? stage with { ChildGraph = new(nodes.ToArray(), edges.ToArray()) } : node)] } };
        kept = ParticleAttributeSchema.Synchronize(kept with { Parameters = ParticleAttributeSchema.WithList(kept.Parameters, [.. attributes, new(before, "FloatX3"), new(step, "Float")]) },
            [.. attributes, new(before, "FloatX3"), new(step, "Float")]);
        return With(kept, Line(card, "Forces", [1, .2, .8, 1], line =>
        {
            CameraLoweringBuilder.Source Own(string name, string type) =>
                new(line.Node(RenderGraphSchema.ParticleCustomKind, name, (ParticleAttributeSchema.Attribute, "string", name), (ParticleAttributeSchema.Type, "string", type)), "value");
            var change = line.Op("SubtractVector3", "change", ("a", new(line.Node(RenderGraphSchema.ParticleKind, "particle"), "velocity")), ("b", Own(before, "FloatX3")));
            // A step of no time has no force; a wall gives back in one step what would be a line across the picture.
            var time = Own(step, "Float");
            var all = Scaled(line, "push", change, line.Op("Divide", "perStep", ("a", line.Op("Multiply", "moves", ("a", line.Op("Step", "any", ("a", time), ("b", line.Float("none", 1e-6)))), ("b", line.Float("scale", PerAcceleration)))),
                ("b", line.Op("Max", "time", ("a", time), ("b", line.Float("least", 1e-6))))));
            var longest = line.Float("longest", Longest);
            return Scaled(line, "way", all, line.Op("Divide", "cut", ("a", longest), ("b", line.Op("Max", "far", ("a", longest), ("b", line.Op("LengthVector3", "pushed", ("a", all)))))));
        }));
    }

    // A GPU particle has 512 bytes (the limit gpu-particle-stride): 16 numbers are its own, each Constraint takes 16, and four more go to the line. The rest is
    // counted with a loss of a quarter, which three numbers in a row of four can have.
    private static bool HasRoom(GraphNodeSnapshot card, IReadOnlyList<ParticleAttribute> attributes) =>
        !RunsOnSetting.IsOnGpu(card) || ParticleAttributeSchema.Layout(attributes).Count <= 72 - 16 * ParticleConnect.Constraints(card).Count();

    private static CameraLoweringBuilder.Source Scaled(CameraLoweringBuilder b, string role, CameraLoweringBuilder.Source vector, CameraLoweringBuilder.Source by) =>
        b.Op("MultiplyVector3", role, ("a", vector), ("b", b.Op("ScalarToVector3", role + ".by", ("a", by))));

    /// <summary>A sprite from the particle along <paramref name="of"/>, as long as that is.</summary>
    private static GraphNodeSnapshot Line(GraphNodeSnapshot card, string name, double[] color, Func<CameraLoweringBuilder, CameraLoweringBuilder.Source> of)
    {
        var (nodes, edges) = (new List<GraphNodeSnapshot>(), new List<GraphConnectionSnapshot>());
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        var b = new CameraLoweringBuilder(Space + "." + name, card, nodes, edges);
        CameraLoweringBuilder.Source Particle(string port) => new(b.Node(RenderGraphSchema.ParticleKind, "particle"), port);
        var way = of(b);
        var middle = b.Op("AddVector3", "middle", ("a", Particle("position")), ("b", Scaled(b, "half", way, b.Float("half.of", .5))));
        var length = b.Op("LengthVector3", "length", ("a", way));
        var capacity = CpuParticleCompilation.Parameter(card, "capacity").GetDouble();
        if (capacity > Most)
            length = b.Op("Multiply", "few", ("a", length), ("b", b.Op("Step", "picked", ("a", b.Float("share", Most / capacity)), ("b", Particle("seed")))));
        var size = b.Op("ComposeVector2", "size", ("x", b.Op("Multiply", "width", ("a", length), ("b", b.Float("slim", Slim)))), ("y", length));
        var facing = b.Node(RenderGraphOrientationLowering.FacingKind, "facing", ("mode", "enum:4e7d6a10-5c1f-4b7e-9a10-000000000e01", RenderGraphOrientationLowering.Velocity));
        b.Wire(middle, facing, "position");
        b.Wire(way, facing, "velocity");
        var output = b.Node(RenderGraphSchema.OutputKind, "output", (RenderGraphSchema.RendererTypeParameter, "string", definition.TypeId.ToString("D")));
        b.Wire(middle, output, "position");
        b.Wire(new(facing, "right"), output, "right");
        b.Wire(new(facing, "up"), output, "up");
        b.Wire(size, output, "size");
        b.Wire(new(b.Node("Color", "color", ("value", "color", color)), CameraLoweringBuilder.OutputPort("Color")), output, "color");
        return new(b.Id("renderer"), definition.Kind, name, card.X, card.Y, definition.PortType, definition.PortCategory, ChildGraph: new(nodes.ToArray(), edges.ToArray()));
    }

    private static GraphNodeSnapshot With(GraphNodeSnapshot card, params GraphNodeSnapshot[] nodes) =>
        card with { ChildGraph = card.ChildGraph! with { Nodes = [.. card.ChildGraph.Nodes, .. nodes] } };

    // The topologies that the container's Ribbon Renderers draw. A list of points that is wired to one is no topology.
    private static IEnumerable<string> Drawn(GraphSnapshot container) => container.Nodes.Where(node => RibbonRendererSchema.Is(node.Kind))
        .Select(node => TopologyLayer.Text(node, TopologyLayer.DrawParameter)).Where(name => name.Length > 0);

    /// <summary>The links that the system's Constraints hold. Where one broke the ribbon ends, as every ribbon along such a topology does.</summary>
    private static GraphNodeSnapshot Links(GraphNodeSnapshot card, Left left)
    {
        var solvers = ParticleConnect.Constraints(card).Select(ParticleConnect.Solver).OfType<GraphNodeSnapshot>().ToArray();
        IEnumerable<string> Named(string parameter) => solvers.Select(solver => TopologyLayer.Text(solver, parameter)).Where(name => name.Length > 0);
        var stretch = Named(ParticleConnect.LinkParameters[0]).Distinct().Where(left.Takes).ToArray();
        var bend = Named(ParticleConnect.LinkParameters[1]).Distinct().Except(stretch).Where(left.Takes).ToArray();
        var tethers = Named(ParticleConnect.LinkParameters[2]).Distinct().Except(stretch).Except(bend).Where(left.Takes);
        return With(card, [.. stretch.Select(name => Ribbon(card, "link", name, .01, [.5, 1, .2, 1])), .. bend.Select(name => Ribbon(card, "link", name, .006, [.8, .4, 1, 1])),
            .. tethers.Select(name => Ribbon(card, "link", name, .003, [1, .7, .2, 1]))]);
    }

    /// <summary>A line along each topology, green at its first point and red at its last.</summary>
    private static GraphNodeSnapshot Order(GraphNodeSnapshot card, IEnumerable<string> topologies, Left left, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        var ribbons = topologies.Distinct().Where(left.Takes).Select(name => Ribbon(card, "order", name, .02, [1, 1, 1, 1])).ToArray();
        if (ribbons.Length == 0) return card;
        var outside = new CameraLoweringBuilder(Space, card, nodes, edges);
        var material = outside.Node("ProceduralMaterial", "order", ("resolution", "int", 64), ("blend", "string", "opaque"), ("receivesFog", "bool", false));
        var (pixels, wires) = (new List<GraphNodeSnapshot>(), new List<GraphConnectionSnapshot>());
        var b = new CameraLoweringBuilder(Space + ".order", card, pixels, wires);
        var along = b.Op("ImageLinear", "along", ("uv", b.Op("ImageUV", "uv")));
        var ramp = b.Node("ImageColorRamp", "ramp", [.. new[] { ("startRed", 0), ("startGreen", 1), ("startBlue", .1), ("startAlpha", 1), ("endRed", 1), ("endGreen", 0), ("endBlue", .1), ("endAlpha", 1) }
            .Select(item => (item.Item1, "float", (object)item.Item2))]);
        b.Wire(along, ramp, "a");
        b.Wire(new(ramp, "value"), b.Node("ImageResult", "output"), "color");
        var at = nodes.FindIndex(node => node.Id == material);
        nodes[at] = nodes[at] with { ChildGraph = new(pixels.ToArray(), wires.ToArray()) };
        var child = card.ChildGraph!;
        foreach (var ribbon in ribbons)
        {
            var (inputs, inner) = RendererInputs.Create(ribbon, port => outside.Id(ribbon.Id.ToString("N") + port));
            child = child with { Nodes = [.. child.Nodes, ribbon, .. inputs], Connections = [.. child.Connections, .. inner] };
            edges.Add(new(material, card.Id, CpuParticleSchema.PortId(inputs.Single().Id), "value"));
        }
        return card with { ChildGraph = child };
    }

    // A ribbon along a topology, as wide and as bright at every particle, whatever size and color that has.
    private static GraphNodeSnapshot Ribbon(GraphNodeSnapshot card, string what, string topology, double width, double[] color)
    {
        var (nodes, edges) = (new List<GraphNodeSnapshot>(), new List<GraphConnectionSnapshot>());
        var b = new CameraLoweringBuilder($"{Space}.{what}:{topology}", card, nodes, edges);
        var definition = GraphNodeDefinition.Find(RibbonRendererSchema.CpuKind)!;
        var graph = Settled(b, RenderGraphSchema.CreateDefault(definition.Kind));
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind || CpuParticleSchema.Name(node.Kind) == RenderGraphSchema.OutputKind).Id;
        edges.AddRange(graph.Connections.Where(edge => edge.TargetPortId is not ("size" or "color")));
        b.Wire(new(b.Node("FloatX2", "size", ("value", "vector2", new[] { 1d, 1 })), CameraLoweringBuilder.OutputPort("FloatX2")), output, "size");
        b.Wire(new(b.Node("Color", "color", ("value", "color", color)), CameraLoweringBuilder.OutputPort("Color")), output, "color");
        return new(b.Id("renderer"), definition.Kind, topology, card.X, card.Y, definition.PortType, definition.PortCategory,
            Parameters: [new(TopologyLayer.DrawParameter, "string", JsonSerializer.SerializeToElement(topology)), new("width", "float", JsonSerializer.SerializeToElement(width))],
            ChildGraph: new([.. graph.Nodes, .. nodes], edges.ToArray()));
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
        var data = JsonSerializer.Serialize(points.Select(point => new { position = Short(point), width = 1d, color = new[] { 1d, 1, 1, 1 } }));
        if (!NodeParameter.IsValidValue("string", JsonSerializer.SerializeToElement(data))) return false;
        var width = kind == "CollidePlane" ? .02 : size.Wire is not null ? .01 : Math.Clamp(scale.Max() * .015, .002, .05);
        var b = new CameraLoweringBuilder(Space, shape, nodes, edges);
        var list = b.Node("RibbonPointList", "points", ("pointCount", "int", points.Length), ("pointData", "string", data));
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

    // A ball has 53 points, and a text of a card 4,096 characters: ten for each number, the sign and the point included.
    private static double[] Short(double[] point) =>
        [.. point.Select(value => Math.Round(value, Math.Clamp(7 - (int)Math.Floor(Math.Log10(Math.Max(Math.Abs(value), 1))), 0, 7)))];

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
