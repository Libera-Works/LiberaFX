using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Direct Draw: one drawn item at its Draw Matrix, described by renderer cards that each own a Render Graph.
/// It has no Emission or Update. Its child graph holds only renderers and the Material inputs they expose as pins.
/// Compilation lowers it into a CPU Particle holding exactly one particle at the origin of the Draw Matrix, so
/// every engine draws it with the CPU particle renderers, and a tagged effect publishes it to the World Field
/// (Collect Libera Particles) like any other particle.
/// A Ribbon card (Direct Ribbon Renderer) draws the ◆ topology it names, or the point list wired to its Points pin on the
/// Direct Draw, with the node's Draw Matrix; its Render Graph places each point. Compilation draws it from the Direct
/// Draw's scope (RibbonRendererSchema.Lift).
/// </summary>
public static class DirectDrawSchema
{
    public const string KindName = "DirectDraw";
    public static readonly GraphNodeKind Kind = new(KindName);
    // The particle never dies while the effect plays (about 31 years).
    private const double Life = 1e9;
    /// <summary>Marks a lowered Direct Draw: the CPU package writes it as a persistent system (emission byte 2).</summary>
    public const string DirectDrawParameter = "liberafxDirectDraw";

    public static bool IsNode(GraphNodeKind kind) => CpuParticleSchema.Name(kind) == KindName;

    /// <summary>
    /// The renderers a Direct Draw offers: those whose definition declares a directDraw card (its name,
    /// e.g. "Direct Sprite Renderer"). Project-defined renderers join by declaring one.
    /// </summary>
    public static RendererCard? Card(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.Card(RendererCardContext.DirectDraw);

    /// <summary>A new Direct Draw starts with one Sprite renderer and its Material pin.</summary>
    public static GraphSnapshot CreateChild()
    {
        var spriteDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        var materialDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleInputMaterial");
        var draw = new GraphNodeSnapshot(Guid.NewGuid(), spriteDefinition.Kind, spriteDefinition.Card(RendererCardContext.DirectDraw)!.Name, 720, 80,
            spriteDefinition.PortType, spriteDefinition.PortCategory,
            ChildGraph: RenderGraphSchema.CreateDefault(spriteDefinition.Kind));
        var material = new GraphNodeSnapshot(Guid.NewGuid(), materialDefinition.Kind, materialDefinition.Name, 480, 220,
            materialDefinition.PortType, materialDefinition.PortCategory);
        return new([draw, material], [new(material.Id, draw.Id, "material", "value")]);
    }

    /// <summary>
    /// A Direct Draw child with one Model renderer and its Model and Material pins. <paramref name="modelPin"/> /
    /// <paramref name="materialPin"/> are the outer pin ids (wire an Engine Model / Procedural Model, and optionally a material).
    /// </summary>
    public static GraphSnapshot CreateModelChild(out string modelPin, out string materialPin)
    {
        GraphNodeSnapshot Node(string typeName, string? name, double x, double y)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == typeName);
            return new(Guid.NewGuid(), definition.Kind, name ?? definition.Name, x, y, definition.PortType, definition.PortCategory);
        }
        var modelDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleModelDraw");
        var draw = RenderGraphSchema.WithDefault(Node("CpuParticleModelDraw", modelDefinition.Card(RendererCardContext.DirectDraw)!.Name, 720, 80));
        var model = Node("CpuParticleInputModel", null, 480, 140);
        var material = Node("CpuParticleInputMaterial", null, 480, 220);
        modelPin = CpuParticleSchema.PortId(model.Id);
        materialPin = CpuParticleSchema.PortId(material.Id);
        return new([draw, model, material], [new(model.Id, draw.Id, "model", "value"), new(material.Id, draw.Id, "material", "value")]);
    }

    /// <summary>
    /// #171 a Direct Draw child with one Decal renderer (Direct Decal Renderer) and its Material pin;
    /// <paramref name="materialPin"/> is the outer pin id (wire an Engine Material, or leave it for the engine default).
    /// </summary>
    public static GraphSnapshot CreateDecalChild(out Guid card, out string materialPin)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == DecalRenderer.TypeName);
        var materialDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleInputMaterial");
        var draw = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Card(RendererCardContext.DirectDraw)!.Name, 720, 80,
            definition.PortType, definition.PortCategory, ChildGraph: RenderGraphSchema.CreateDefault(definition.Kind));
        var material = new GraphNodeSnapshot(Guid.NewGuid(), materialDefinition.Kind, materialDefinition.Name, 480, 220,
            materialDefinition.PortType, materialDefinition.PortCategory);
        card = draw.Id;
        materialPin = CpuParticleSchema.PortId(material.Id);
        return new([draw, material], [new(material.Id, draw.Id, "material", "value")]);
    }

    /// <summary>#150 a Direct Draw child with one Light renderer (Direct Light Renderer).</summary>
    public static GraphSnapshot CreateLightChild(out Guid card) => CreatePinlessChild(LightRenderer.TypeName, out card);

    /// <summary>#556 a Direct Draw child with one Radial Blur renderer (Direct Radial Blur Renderer).</summary>
    public static GraphSnapshot CreateRadialBlurChild(out Guid card) => CreatePinlessChild(RadialBlurRenderer.TypeName, out card);

    // A renderer without a pin of its own.
    private static GraphSnapshot CreatePinlessChild(string typeName, out Guid card)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == typeName);
        var draw = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Card(RendererCardContext.DirectDraw)!.Name, 720, 80,
            definition.PortType, definition.PortCategory, ChildGraph: RenderGraphSchema.CreateDefault(definition.Kind));
        card = draw.Id;
        return new([draw], []);
    }

    /// <summary>
    /// A Direct Draw child with one Ribbon card (Direct Ribbon Renderer) that draws <paramref name="topology"/> (◆ name),
    /// or, with an empty name, the point list wired to its Points pin (<see cref="RibbonRendererSchema.PointsPin"/>).
    /// </summary>
    public static GraphSnapshot CreateRibbonChild(string topology, out Guid card)
    {
        var definition = GraphNodeDefinition.Find(RibbonRendererSchema.CpuKind)!;
        var ribbon = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Card(RendererCardContext.DirectDraw)!.Name, 720, 80,
            definition.PortType, definition.PortCategory, ChildGraph: RenderGraphSchema.CreateDefault(definition.Kind),
            Parameters: topology.Length == 0 ? null : [new(TopologyLayer.DrawParameter, "string", JsonSerializer.SerializeToElement(topology))]);
        card = ribbon.Id;
        // #181: its Material pin, like every other card.
        var (inputs, wires) = RendererInputs.Create(ribbon);
        return new([ribbon, .. inputs], wires);
    }

    /// <summary>The outer Material pin of a Direct Draw child's first Sprite renderer.</summary>
    public static string? SpriteMaterialPin(GraphSnapshot child) =>
        child.Nodes.FirstOrDefault(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw") is { } sprite &&
        child.Connections.FirstOrDefault(edge => edge.TargetNodeId == sprite.Id && edge.TargetPortId == "material") is { } edge
            ? CpuParticleSchema.PortId(edge.SourceNodeId) : null;

    /// <summary>Only renderers (Sprite, Model, Metaball, Ribbon, Decal, Light), their Material inputs and comments live in a Direct Draw.</summary>
    public static void Validate(GraphNodeSnapshot node)
    {
        if (node.ChildGraph is not { } child)
            throw new InvalidDataException($"Direct Draw '{node.Name}' requires its renderer graph.");
        if (child.Nodes.Any(item => Card(item.Kind) is null &&
                !CpuParticleSchema.IsRendererInput(item.Kind) && item.Kind != GraphNodeKind.Comment))
            throw new InvalidDataException($"Direct Draw '{node.Name}' holds only renderers with a Direct Draw card and their Material inputs.");
        var nodes = child.Nodes.ToDictionary(item => item.Id);
        if (!child.Connections.All(edge => nodes.TryGetValue(edge.SourceNodeId, out var source) &&
                nodes.TryGetValue(edge.TargetNodeId, out var target) &&
                RendererInputs.Feeds(source, target, edge.TargetPortId)))
            throw new InvalidDataException($"Direct Draw '{node.Name}' connects only Material inputs to its renderers.");
    }

    /// <summary>
    /// Replaces every Direct Draw with its one-particle CPU Particle. The node id, pins and renderers are kept; Ribbon
    /// cards are drawn from the Direct Draw's scope (RibbonRendererSchema.Lift), and a Direct Draw left without
    /// renderers draws nothing.
    /// </summary>
    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        graph = RibbonRendererSchema.Lift(graph);
        if (!Contains(graph)) return graph;
        var nodes = new List<GraphNodeSnapshot>();
        var edges = graph.Connections.ToList();
        foreach (var node in graph.Nodes)
        {
            if (!IsNode(node.Kind))
            {
                nodes.Add(node.ChildGraph is { } nested ? node with { ChildGraph = Lower(nested) } : node);
                continue;
            }
            Validate(node);
            if (node.ChildGraph!.Nodes.Any(item => CpuParticleSchema.IsRenderer(item.Kind)))
                nodes.Add(LowerNode(node));
            else
                edges.RemoveAll(edge => edge.TargetNodeId == node.Id || edge.SourceNodeId == node.Id);
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    public static bool Contains(GraphSnapshot graph) =>
        graph.Nodes.Any(node => IsNode(node.Kind) || node.ChildGraph is { } child && Contains(child));

    private static GraphNodeSnapshot LowerNode(GraphNodeSnapshot node)
    {
        Validate(node);
        var particle = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticle");
        var child = node.ChildGraph!;
        var emission = ParticleEmission.Create(node.Id, 0, 1);
        GraphNodeSnapshot Stage(string kind, GraphSnapshot graph)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind);
            return new(ParticleEmission.DerivedId(node.Id, "direct:" + kind), definition.Kind, definition.Name, 80, 80,
                definition.PortType, definition.PortCategory, ChildGraph: graph);
        }
        return new GraphNodeSnapshot(node.Id, particle.Kind, node.Name, node.X, node.Y, particle.PortType, particle.PortCategory,
            ChildGraph: child with
            {
                Nodes = [emission, Stage("CpuParticleSpawn", Spawn(node.Id)), Stage("CpuParticleUpdate", Update(node.Id)),
                    .. child.Nodes.Select(ScaleByDrawMatrix)]
            },
            // DirectDrawParameter: the item has no lifetime of its own; it ends with its scope (Lifetime, stop).
            Parameters: [new("capacity", "int", JsonSerializer.SerializeToElement(1)),
                new(DirectDrawParameter, "bool", JsonSerializer.SerializeToElement(true)),
                .. node.Parameters?.Where(parameter => parameter.Id == "fieldWrite") ?? []]);
    }

    /// <summary>
    /// A Direct Draw's sprite and metaball take their size from the Draw Matrix as its models do: the Render Graph's Size is
    /// multiplied by the lengths of the matrix's X and Y columns, its Radius and Melt Width by the longest column. A length has no sign, so a
    /// mirroring scale only sizes. A particle system's Draw Matrix spaces its particles and leaves their size alone.
    /// </summary>
    private static GraphNodeSnapshot ScaleByDrawMatrix(GraphNodeSnapshot renderer)
    {
        if (!RenderGraphSchema.IsRenderer(renderer.Kind)) return renderer;
        var contract = RenderGraphSchema.Contract(renderer.Kind);
        var sprite = contract.Find("size") is { PortType: "FloatX2" };
        if (!sprite && contract.Find("radius") is not { PortType: "Float" }) return renderer;
        var slot = contract.Find(sprite ? "size" : "radius")!;
        var graph = RenderGraphSchema.WithDefault(renderer).ChildGraph!;
        var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var nodes = graph.Nodes.ToList();
        var edges = graph.Connections.ToList();
        GraphNodeSnapshot Add(string role, string kind, params NodeParameterSnapshot[] values)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
            var node = new GraphNodeSnapshot(ParticleEmission.DerivedId(renderer.Id, "direct:scale." + role), definition.Kind,
                definition.Name, output.X, output.Y, definition.PortType, definition.PortCategory, Parameters: values);
            nodes.Add(node);
            return node;
        }
        static string? Out(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)!.OutputPorts?.FirstOrDefault()?.Id;
        void Wire(GraphNodeSnapshot source, GraphNodeSnapshot target, string input, string? port = null) =>
            edges.Add(new(source.Id, target.Id, input, port ?? Out(source)));

        var context = Add("context", RenderGraphSchema.ContextKind);
        GraphNodeSnapshot Column(string name, double[] axis)
        {
            var column = Add(name, "TransformDirection", new NodeParameterSnapshot("direction", "vector3", JsonSerializer.SerializeToElement(axis)));
            Wire(context, column, "matrix", "drawMatrix");
            var length = Add(name + ".length", "LengthVector3");
            Wire(column, length, "a", "value");
            return length;
        }
        var x = Column("x", [1, 0, 0]);
        var y = Column("y", [0, 1, 0]);
        GraphNodeSnapshot scale;
        if (sprite)
        {
            scale = Add("size", "ComposeVector2");
            Wire(x, scale, "x");
            Wire(y, scale, "y");
        }
        else
        {
            var most = Add("most", "Max");
            Wire(x, most, "a");
            Wire(y, most, "b");
            scale = Add("longest", "Max");
            Wire(most, scale, "a");
            Wire(Column("z", [0, 0, 1]), scale, "b");
        }
        void Scale(RenderGraphOutputDefinition slot, string role)
        {
            var scaled = Add(role + "scaled", sprite ? "MultiplyVector2" : "Multiply");
            // The authored value: what is wired to the pin, or the slot's default.
            var wired = edges.FirstOrDefault(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == slot.Id);
            if (wired is not null) edges[edges.IndexOf(wired)] = wired with { TargetNodeId = scaled.Id, TargetPortId = "a" };
            else if (slot.Default.Particle is { } attribute) Wire(Add(role + "particle", RenderGraphSchema.ParticleKind), scaled, "a", attribute);
            else Wire(Add(role + "default", "Float", new NodeParameterSnapshot("value", "float", JsonSerializer.SerializeToElement(slot.Default.Value![0]))), scaled, "a");
            Wire(scale, scaled, "b");
            Wire(scaled, output, slot.Id);
        }
        Scale(slot, "");
        if (MetaballRenderer.Is(renderer.Kind) && MetaballRenderer.HasShape(renderer)) Scale(contract.Find("melt")!, "melt.");
        return renderer with { ChildGraph = graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() } };
    }

    private static GraphNodeSnapshot Value(Guid owner, string role, string kind, string type, object value)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind);
        return new(ParticleEmission.DerivedId(owner, "direct:" + role), definition.Kind, role, 400, 80, definition.PortType,
            definition.PortCategory, Parameters: [new("value", type, JsonSerializer.SerializeToElement(value))]);
    }

    private static GraphNodeSnapshot Boundary(Guid owner, string role, string kind)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind);
        return new(ParticleEmission.DerivedId(owner, "direct:" + role), definition.Kind, definition.Name, 80, 60,
            definition.PortType, definition.PortCategory);
    }

    // Born at the origin of the Draw Matrix, at rest, 1 m wide, white, and alive while the effect plays.
    private static GraphSnapshot Spawn(Guid owner)
    {
        var entry = Boundary(owner, "spawn.entry", "CpuParticleStageEvent");
        var output = Boundary(owner, "spawn.output", "CpuParticleAttributesOutput");
        var position = Value(owner, "position", "FloatX3", "vector3", new double[] { 0, 0, 0 });
        var velocity = Value(owner, "velocity", "FloatX3", "vector3", new double[] { 0, 0, 0 });
        var life = Value(owner, "life", "Float", "float", Life);
        var size = Value(owner, "size", "FloatX2", "vector2", new double[] { 1, 1 });
        var color = Value(owner, "color", "Color", "color", new double[] { 1, 1, 1, 1 });
        return new([entry, position, velocity, life, size, color, output],
        [
            new(entry.Id, output.Id, "signal", "then"),
            new(position.Id, output.Id, "position", null),
            new(velocity.Id, output.Id, "velocity", null),
            new(life.Id, output.Id, "life", null),
            new(size.Id, output.Id, "size", null),
            new(color.Id, output.Id, "color", null)
        ]);
    }

    // Nothing changes after birth.
    private static GraphSnapshot Update(Guid owner)
    {
        var entry = Boundary(owner, "update.entry", "CpuParticleStageEvent");
        var output = Boundary(owner, "update.output", "CpuParticleAttributesOutput");
        return new([entry, output], [new(entry.Id, output.Id, "signal", "then")]);
    }
}
