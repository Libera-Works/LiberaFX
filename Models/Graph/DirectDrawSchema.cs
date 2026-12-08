using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// Direct Draw: one drawn item at its Draw Matrix, described by renderer cards that each own a Render Graph.
/// It has no Emission or Update. Its child graph holds only renderers and the Material inputs they expose as pins.
/// Compilation lowers it into a CPU Particle holding exactly one particle at the origin of the Draw Matrix, so
/// every engine draws it with the CPU particle renderers, and a tagged effect publishes it to the World Field
/// (Collect Libera Particles) like any other particle.
/// </summary>
public static class DirectDrawSchema
{
    public const string KindName = "DirectDraw";
    public static readonly GraphNodeKind Kind = new(KindName);
    // The particle never dies while the effect plays (about 31 years).
    private const double Life = 1e9;

    public static bool IsNode(GraphNodeKind kind) => CpuParticleSchema.Name(kind) == KindName;

    /// <summary>A new Direct Draw starts with one Sprite renderer and its Material pin.</summary>
    public static GraphSnapshot CreateChild()
    {
        var spriteDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        var materialDefinition = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleInputMaterial");
        var draw = new GraphNodeSnapshot(Guid.NewGuid(), spriteDefinition.Kind, spriteDefinition.Name, 720, 80,
            spriteDefinition.PortType, spriteDefinition.PortCategory,
            ChildGraph: RenderGraphSchema.CreateDefault(spriteDefinition.Kind),
            Parameters: [new("blendMode", "string", JsonSerializer.SerializeToElement("Alpha"))]);
        var material = new GraphNodeSnapshot(Guid.NewGuid(), materialDefinition.Kind, materialDefinition.Name, 480, 220,
            materialDefinition.PortType, materialDefinition.PortCategory);
        return new([draw, material], [new(material.Id, draw.Id, "material", "value")]);
    }

    /// <summary>Only renderers, their Material inputs and comments live in a Direct Draw.</summary>
    public static void Validate(GraphNodeSnapshot node)
    {
        if (node.ChildGraph is not { } child)
            throw new InvalidDataException($"Direct Draw '{node.Name}' requires its renderer graph.");
        if (child.Nodes.Any(item => !CpuParticleSchema.IsRenderer(item.Kind) &&
                CpuParticleSchema.Name(item.Kind) != "CpuParticleInputMaterial" && item.Kind != GraphNodeKind.Comment))
            throw new InvalidDataException($"Direct Draw '{node.Name}' holds only renderers and their Material inputs.");
        var nodes = child.Nodes.ToDictionary(item => item.Id);
        if (!child.Connections.All(edge => nodes.TryGetValue(edge.SourceNodeId, out var source) &&
                nodes.TryGetValue(edge.TargetNodeId, out var target) &&
                CpuParticleSchema.Name(source.Kind) == "CpuParticleInputMaterial" &&
                CpuParticleSchema.IsRenderer(target.Kind) && edge.TargetPortId == "material"))
            throw new InvalidDataException($"Direct Draw '{node.Name}' connects only Material inputs to its renderers.");
    }

    /// <summary>Replaces every Direct Draw with its one-particle CPU Particle. The node id, pins and renderers are kept.</summary>
    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        if (!Contains(graph)) return graph;
        return graph with
        {
            Nodes = graph.Nodes.Select(node => IsNode(node.Kind) ? LowerNode(node)
                : node.ChildGraph is { } child ? node with { ChildGraph = Lower(child) } : node).ToArray()
        };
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
                Nodes = [emission, Stage("CpuParticleSpawn", Spawn(node.Id)), Stage("CpuParticleUpdate", Update(node.Id)), .. child.Nodes]
            },
            Parameters: [new("capacity", "int", JsonSerializer.SerializeToElement(1)),
                .. node.Parameters?.Where(parameter => parameter.Id == "fieldWrite") ?? []]);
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
