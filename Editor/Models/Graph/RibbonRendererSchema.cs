namespace LiberaFx.Models.Graph;

/// <summary>
/// #155 Ribbon renderers: cards like Sprite, Model and Metaball. The CPU Ribbon Renderer sits in a CPU Particle (card
/// "CPU Ribbon Renderer") or a Direct Draw (card "Direct Ribbon Renderer"); the GPU Ribbon Renderer sits in a GPU
/// Particle. A card draws the ◆ topology it names, or, in a Direct Draw, the Ribbon Point List / Point History wired to
/// the Direct Draw's Points pin for that card. Its Render Graph places each strip point (a strip contract: the Tangent
/// attribute and the ribbon facing presets).
///
/// The points come from the card's scope, not from its own particles: a named topology may use any producer of the
/// scope (the particle itself, another particle, a Field or a Point Set). Compilation therefore draws each card from
/// its container's scope (<see cref="Lift"/>), and the draw travels with the other CPU renderers in the render
/// configuration (cpuParticles[], kind "ribbon") or, for GPU particles' topologies, with the GPU program.
/// </summary>
public static class RibbonRendererSchema
{
    public const string CpuKindName = "CpuParticleRibbonRenderer";
    public const string GpuKindName = "GpuParticleRibbonRenderer";
    public static readonly GraphNodeKind CpuKind = new(CpuKindName);
    public static readonly GraphNodeKind GpuKind = new(GpuKindName);

    /// <summary>The engine white texture the samples and tests give a ribbon (an engine asset identity).</summary>
    public const string WhiteTexture = "/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture";

    /// <summary>
    /// #286: set by <see cref="Lift"/> on a card lifted out of a Direct Draw. One Draw Matrix per point, the drawer's: such a
    /// card places every point it draws (a list, a history, a Point Set, Field or particle ◆) with the Direct Draw's Draw
    /// Matrix once; a particle ◆ reaches it in the producer's simulation space, without the producer's Draw Matrix.
    /// </summary>
    public const string DirectParameter = "liberafxDirectRibbon";
    /// <summary>#494: compile-time, the particle a card was lifted out of: only its points have the attributes the card names.</summary>
    public const string OwnerParameter = "liberafxRibbonOwner";
    public static Guid? Owner(GraphNodeSnapshot card) =>
        card.Parameters?.FirstOrDefault(parameter => parameter.Id == OwnerParameter)?.Value.GetString() is { } id ? Guid.Parse(id) : null;

    public static bool IsDirect(GraphNodeSnapshot card) =>
        card.Parameters?.FirstOrDefault(parameter => parameter.Id == DirectParameter) is { } flag &&
        flag.Value.ValueKind == System.Text.Json.JsonValueKind.True;

    public static bool Is(GraphNodeKind kind) => kind == CpuKind || kind == GpuKind;
    public static bool IsGpu(GraphNodeKind kind) => kind == GpuKind;

    /// <summary>The nodes that hold Ribbon renderer cards: CPU Particle, GPU Particle and Direct Draw.</summary>
    public static bool IsContainer(GraphNodeKind kind) => GraphLayers.IsParticle(kind) || DirectDrawSchema.IsNode(kind);

    /// <summary>The Direct Draw pin that feeds a Ribbon card's points (a Ribbon Point List or Point History).</summary>
    public static string PointsPin(Guid card) => CpuParticleSchema.PortId(card);

    /// <summary>The Direct Draw pin that feeds a Ribbon card's value input (Width, Tint, a material parameter).</summary>
    public static string InputPin(Guid card, string port) => PointsPin(card) + ":" + port;

    // Inputs a Direct Draw does not forward: the Points pin stands for points, the card's Material pin is its own
    // (#181), and the Direct Draw's own Draw Matrix places every card.
    private static bool Forwarded(string port) => port is not (TopologyLayer.DrawPort or RendererInputs.MaterialPort or "drawMatrix");

    /// <summary>
    /// The pins a Direct Draw shows for one Ribbon card: Points (hidden while the card names a ◆ topology) and the
    /// card's value inputs, so an Effect Graph value can drive its Width, Tint or a material parameter.
    /// </summary>
    public static IEnumerable<GraphInputPortDefinition> DirectPins(GraphNodeSnapshot card)
    {
        var definition = RenderNodeSchema.Effective(GraphNodeDefinition.Find(card.Kind)!, card.Parameters);
        foreach (var port in definition.InputPorts ?? [])
        {
            if (port.Id == TopologyLayer.DrawPort)
                yield return port with { Id = PointsPin(card.Id), Name = $"{card.Name}: {port.Name}", DisplayNameKey = null, GroupHeader = null };
            else if (Forwarded(port.Id))
                yield return port with
                {
                    Id = InputPin(card.Id, port.Id), Name = $"{card.Name}: {port.Name}", DisplayNameKey = null, GroupHeader = null,
                    DefaultValue = null, Advanced = true
                };
        }
    }

    public static bool Contains(GraphSnapshot scope) => scope.Nodes.Any(node =>
        !GraphLayers.IsLayer(node.Kind) && node.ChildGraph is { } child &&
        (IsContainer(node.Kind) && child.Nodes.Any(item => Is(item.Kind)) || Contains(child)));

    /// <summary>
    /// #647 (docs/design/plain-material.md): what a CPU card without a material draws with, a white Procedural Material, which the
    /// engines multiply by the colour of the point. It takes the camera's exposure out as the card says. The cards of a scope with the same exposure share one. A GPU card still draws
    /// with its own strip shader.
    /// </summary>
    internal static GraphNodeSnapshot Plain(GraphNodeSnapshot card)
    {
        var amount = card.Parameters?.FirstOrDefault(parameter => parameter.Id == "exposureCompensation")?.Value.GetDouble() ?? 0;
        if (amount is not (>= 0 and <= 1)) throw new InvalidDataException($"Ribbon renderer '{card.Name}' needs an exposure compensation of 0 to 1.");
        var definition = GraphNodeDefinition.All.Single(item => ProceduralResourceSchema.Name(item.Kind) == "ProceduralMaterial");
        Guid Id(string role) => new(System.Security.Cryptography.SHA256.HashData(
            System.Text.Encoding.UTF8.GetBytes($"LiberaFx.plain-ribbon.v1:{card.Id:D}:{role}")).AsSpan(0, 16), true);
        var white = ProceduralResourceSchema.CreatePixel(1, 0) with { Id = Id("colour") }; // the engines multiply by the ribbon's colour
        var ends = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.ExposureCompensationKind, 1) with { Id = Id("exposure") };
        ends.Values[0] = (float)amount;
        return ProceduralGraph.WithRecipe(new(Id("material"), definition.Kind, "Plain ribbon", card.X - 240, card.Y, definition.PortType, definition.PortCategory),
            ProceduralResourceSchema.Default("ProceduralMaterial") with { Operations = amount == 0 ? [white] : [white, ends], OutputRegister = amount == 0 ? 1u : 2 });
    }

    /// <summary>
    /// For compilation: every Ribbon renderer card is drawn from its container's scope. The card moves next to its
    /// container with the wires that feed it: the Direct Draw's Points pin for the card (to the card's Points), the
    /// Material inputs it uses (their outer wires) and, in a Direct Draw, the Draw Matrix. A topology card keeps the
    /// identity instead of the Draw Matrix the world-origin pass added (its points are already in effect world). A
    /// particle's card that names no topology yet draws nothing. Running it again changes nothing.
    /// </summary>
    public static GraphSnapshot Lift(GraphSnapshot scope) => Lift(scope, null);

    // group: the group this scope is in; null for the effect.
    private static GraphSnapshot Lift(GraphSnapshot scope, Guid? group)
    {
        if (!Contains(scope)) return scope;
        var byId = scope.Nodes.ToDictionary(node => node.Id);
        // In a Spawnable Group the matrix of the world-origin pass is already split into rows and put together again.
        var composed = group is { } groupId ? SpawnInputMatrixLowering.ComposeId(WorldOriginLowering.InputId(groupId)) : (Guid?)null;
        bool IsWorldIdentity(Guid source) => source == composed || byId.TryGetValue(source, out var provider) && WorldOriginLowering.IsProvider(provider);
        var nodes = new List<GraphNodeSnapshot>();
        var connections = scope.Connections.ToList();
        var plain = new Dictionary<double, GraphNodeSnapshot>(); // by the exposure that is taken out
        foreach (var original in scope.Nodes)
        {
            var node = original;
            if (!GraphLayers.IsLayer(node.Kind) && node.ChildGraph is { } nested && !IsContainer(node.Kind))
            {
                node = node with { ChildGraph = Lift(nested, node.Id) };
            }
            if (IsContainer(node.Kind) && node.ChildGraph is { } child && child.Nodes.Any(item => Is(item.Kind)))
            {
                var direct = DirectDrawSchema.IsNode(node.Kind);
                var cards = child.Nodes.Where(item => Is(item.Kind)).ToArray();
                var ids = cards.Select(item => item.Id).ToHashSet();
                var feeds = child.Connections.Where(edge => ids.Contains(edge.TargetNodeId)).ToArray();
                // Material inputs that only feed Ribbon cards leave with them.
                var inputs = feeds.Select(edge => edge.SourceNodeId).Distinct()
                    .Where(id => child.Connections.All(edge => edge.SourceNodeId != id || ids.Contains(edge.TargetNodeId))).ToHashSet();
                var matrix = direct
                    ? scope.Connections.Where(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "drawMatrix").ToArray()
                    : [];
                foreach (var (card, index) in cards.Select((item, index) => (item, index)))
                {
                    var named = TopologyLayer.Text(card, TopologyLayer.DrawParameter).Length > 0;
                    if (!direct && !named)
                    {
                        continue;
                    }
                    // #286: a card lifted out of a Direct Draw draws with the Direct Draw's Draw Matrix alone (DirectParameter).
                    nodes.Add(card with
                    {
                        X = node.X + 320, Y = node.Y + 160 * (index + 1),
                        Parameters = direct
                            ? [.. (card.Parameters ?? []).Where(parameter => parameter.Id != DirectParameter),
                                new(DirectParameter, "bool", System.Text.Json.JsonSerializer.SerializeToElement(true))]
                            : [.. (card.Parameters ?? []).Where(parameter => parameter.Id != OwnerParameter),
                                new(OwnerParameter, "string", System.Text.Json.JsonSerializer.SerializeToElement(node.Id.ToString("D")))]
                    });
                    foreach (var feed in feeds.Where(edge => edge.TargetNodeId == card.Id))
                    {
                        connections.AddRange(scope.Connections
                            .Where(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == CpuParticleSchema.PortId(feed.SourceNodeId))
                            .Select(edge => edge with { TargetNodeId = card.Id, TargetPortId = feed.TargetPortId }));
                    }
                    connections.AddRange(scope.Connections
                        .Where(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == PointsPin(card.Id))
                        .Select(edge => edge with { TargetNodeId = card.Id, TargetPortId = TopologyLayer.DrawPort }));
                    var prefix = PointsPin(card.Id) + ":";
                    connections.AddRange(scope.Connections
                        .Where(edge => edge.TargetNodeId == node.Id && edge.TargetPortId?.StartsWith(prefix, StringComparison.Ordinal) == true)
                        .Select(edge => edge with { TargetNodeId = card.Id, TargetPortId = edge.TargetPortId![prefix.Length..] }));
                    // #396: in a placed effect those points count from the effect's place.
                    var topology = !named || !direct ? null
                        : scope.Connections.FirstOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == EffectPlaceLowering.TopologyMatrixPort);
                    // The one wire of the card: beside it the Direct Draw has the world identity only, which may be split into rows here.
                    if (card.Kind == CpuKind && !connections.Any(edge => edge.TargetNodeId == card.Id && edge.TargetPortId == RendererInputs.MaterialPort))
                    {
                        var exposure = card.Parameters?.FirstOrDefault(parameter => parameter.Id == "exposureCompensation")?.Value.GetDouble() ?? 0;
                        if (!plain.TryGetValue(exposure, out var material))
                        {
                            plain.Add(exposure, material = Plain(card));
                            nodes.Add(material);
                        }
                        connections.Add(new(material.Id, card.Id, RendererInputs.MaterialPort, "value"));
                    }
                    if (topology is not null) connections.Add(topology with { TargetNodeId = card.Id, TargetPortId = "drawMatrix" });
                    else connections.AddRange(matrix
                        .Where(edge => !named || !IsWorldIdentity(edge.SourceNodeId))
                        .Select(edge => edge with { TargetNodeId = card.Id }));
                }
                var ports = inputs.Select(CpuParticleSchema.PortId).Concat(cards.Select(card => PointsPin(card.Id)))
                    .ToHashSet(StringComparer.Ordinal);
                connections.RemoveAll(edge => edge.TargetNodeId == node.Id && (edge.TargetPortId == EffectPlaceLowering.TopologyMatrixPort || ports.Contains(edge.TargetPortId ?? "") ||
                    cards.Any(card => edge.TargetPortId?.StartsWith(PointsPin(card.Id) + ":", StringComparison.Ordinal) == true)));
                var rest = child with
                {
                    Nodes = child.Nodes.Where(item => !ids.Contains(item.Id) && !inputs.Contains(item.Id)).ToArray(),
                    Connections = child.Connections.Where(edge => !ids.Contains(edge.TargetNodeId) && !inputs.Contains(edge.SourceNodeId)).ToArray()
                };
                node = node with { ChildGraph = GraphLayers.IsParticle(node.Kind) ? Lift(rest) : rest };
            }
            else if (GraphLayers.IsParticle(node.Kind) && node.ChildGraph is { } inner)
            {
                node = node with { ChildGraph = Lift(inner) };
            }
            nodes.Add(node);
        }
        return scope with { Nodes = nodes.ToArray(), Connections = connections.ToArray() };
    }
}
