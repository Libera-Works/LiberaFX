namespace LiberaFx.Models.Graph;

/// <summary>
/// #181 Every renderer card (CPU, GPU and Direct; Sprite, Model, Metaball, Ribbon, Decal) takes its Material, and a
/// model renderer its Model, through pins. Inside the card's container a renderer input node (Particle Input Material
/// / Particle Input Model) feeds the card's <c>material</c> / <c>model</c> port; the container shows it as an outer pin
/// (<see cref="CpuParticleSchema.PortId"/>). The pin takes an Engine Material or a Procedural Material, an Engine Model
/// or a Procedural Model. Textures reach a renderer only through its material.
/// </summary>
public static class RendererInputs
{
    public const string MaterialPort = "material";
    public const string ModelPort = "model";
    public const string MaterialInputTypeName = "CpuParticleInputMaterial";
    public const string ModelInputTypeName = "CpuParticleInputModel";

    /// <summary>The renderer input node type that feeds a card port of <paramref name="portType"/>, or null.</summary>
    public static string? InputTypeName(string? portType) => portType switch
    {
        "Material" => MaterialInputTypeName,
        "Model" => ModelInputTypeName,
        _ => null
    };

    /// <summary>A card's resource ports (Material, Model) in definition order.</summary>
    public static IEnumerable<GraphInputPortDefinition> Ports(GraphNodeKind card) =>
        (GraphNodeDefinition.Find(card)?.InputPorts ?? []).Where(port => InputTypeName(port.PortType) is not null);

    /// <summary>A node that holds renderer inputs for its cards: CPU Particle, GPU Particle or Direct Draw.</summary>
    public static bool IsHolder(GraphNodeKind kind) => RibbonRendererSchema.IsContainer(kind);

    /// <summary>A card whose resource ports are fed by renderer inputs (any renderer card, Ribbon cards included).</summary>
    public static bool IsCard(GraphNodeKind kind) =>
        CpuParticleSchema.IsRenderer(kind) || RibbonRendererSchema.Is(kind) || RenderGraphSchema.IsRenderer(kind);

    /// <summary>The container's outer pin that feeds <paramref name="card"/>'s <paramref name="port"/>, or null.</summary>
    public static string? OuterPin(GraphSnapshot? child, Guid card, string port) =>
        child?.Connections.FirstOrDefault(edge => edge.TargetNodeId == card && edge.TargetPortId == port) is { } edge &&
        child.Nodes.Any(node => node.Id == edge.SourceNodeId && CpuParticleSchema.IsRendererInput(node.Kind))
            ? CpuParticleSchema.PortId(edge.SourceNodeId) : null;

    /// <summary>
    /// The renderer input nodes and wires a new <paramref name="card"/> needs: one per resource port, left of the card.
    /// <paramref name="id"/> picks each input's id (deterministic for GPU renderers, whose cards follow the GPU state).
    /// </summary>
    public static (GraphNodeSnapshot[] Nodes, GraphConnectionSnapshot[] Connections) Create(GraphNodeSnapshot card,
        Func<string, Guid>? id = null)
    {
        var nodes = new List<GraphNodeSnapshot>();
        var connections = new List<GraphConnectionSnapshot>();
        var offset = 0.0;
        foreach (var port in Ports(card.Kind))
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == InputTypeName(port.PortType));
            var input = new GraphNodeSnapshot(id?.Invoke(port.Id) ?? Guid.NewGuid(), definition.Kind, definition.Name,
                card.X - 240, card.Y + offset, definition.PortType, definition.PortCategory);
            nodes.Add(input);
            connections.Add(new(input.Id, card.Id, port.Id, "value"));
            offset += 80;
        }
        return (nodes.ToArray(), connections.ToArray());
    }

    /// <summary>True when <paramref name="input"/> is a renderer input of the type <paramref name="card"/>'s <paramref name="port"/> takes.</summary>
    public static bool Feeds(GraphNodeSnapshot input, GraphNodeSnapshot card, string? port) =>
        CpuParticleSchema.IsRendererInput(input.Kind) && IsCard(card.Kind) &&
        Ports(card.Kind).Any(item => item.Id == port && InputTypeName(item.PortType) == CpuParticleSchema.Name(input.Kind));

    /// <summary>A card's resource ports that no renderer input feeds yet.</summary>
    public static IEnumerable<GraphInputPortDefinition> Missing(GraphSnapshot child, GraphNodeSnapshot card) =>
        Ports(card.Kind).Where(port => OuterPin(child, card.Id, port.Id) is null);
}
