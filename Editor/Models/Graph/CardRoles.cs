namespace LiberaFx.Models.Graph;

/// <summary>What a renderer card draws (node JSON "draws", #648): one card for CPU particles and one for GPU particles each, and both are asked as one.</summary>
public static class RendererDrawings
{
    public const string Sprite = "sprite", Model = "model", Decal = "decal", Light = "light", Metaball = "metaball", Ribbon = "ribbon", RadialBlur = "radialBlur";

    private static readonly Lazy<Dictionary<(string, bool), GraphNodeDefinition>> Cards = new(() =>
        GraphNodeDefinition.Core.Where(card => card.Roles.Draws is not null).ToDictionary(card => (card.Roles.Draws!, card.IsGpuRenderer)));

    /// <summary>The word of a renderer; null for a project's own one and for every other node.</summary>
    public static string? Of(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.Roles.Draws;
    public static bool Is(GraphNodeKind kind, string drawing) => Of(kind) == drawing;
    public static bool Is(GraphNodeKind kind, string drawing, bool gpu) => GraphNodeDefinition.Find(kind) is { } card && card.Roles.Draws == drawing && card.IsGpuRenderer == gpu;

    /// <summary>The card that draws it, for CPU or for GPU particles.</summary>
    public static GraphNodeDefinition Card(string drawing, bool gpu) => Cards.Value[(drawing, gpu)];
    /// <summary>The card for GPU particles that stands for one of CPU particles; null where there is none.</summary>
    public static GraphNodeKind? OnGpu(GraphNodeKind kind) => GraphNodeDefinition.Find(kind) is { IsCpuRenderer: true, Roles.Draws: { } drawing } ? Cards.Value.GetValueOrDefault((drawing, true))?.Kind : null;
}

/// <summary>The cards that stand for a resource of the game engine (node JSON "from": "engine", #648). Which resource it is, its output says.</summary>
public static class EngineCards
{
    public static bool Is(GraphNodeKind kind) => Output(kind) is not null;
    public static bool IsMaterial(GraphNodeKind kind) => Output(kind) == "Material";
    public static bool IsModel(GraphNodeKind kind) => Output(kind) == "Model";
    public static bool IsTexture(GraphNodeKind kind) => Output(kind) == "Texture";

    private static string? Output(GraphNodeKind kind) => GraphNodeDefinition.Find(kind) is { Roles.From: "engine" } card ? card.PortType : null;
}

/// <summary>What a card of the World Field collects (node JSON "collects", #648).</summary>
public static class FieldCollections
{
    public const string Particles = "particles", Fluids = "fluids", Fields = "fields", Game = "game";

    public static string? Of(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.Roles.Collects;
}
