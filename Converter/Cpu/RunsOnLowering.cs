using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #562 (docs/design/cpu-gpu-parity.md §4): a Particle card with Runs on = GPU becomes a GPU particle with kernels, when an effect is
/// compiled. Its Spawn and Update graphs become the kernels and its renderer cards the ones that draw GPU particles, with the same ids and
/// Render Graphs. Everything behind this step knows a GPU particle only, so a package has no trace of the way it was made.
/// </summary>
public static class RunsOnLowering
{
    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        if (!RunsOnSetting.Uses(graph)) return graph;
        // The shapes are looked up by name in the effect that a card is in.
        return EffectNodeSchema.EachEffect(graph, (own, _) => Visit(EmitShapeLowering.Lower(own, RunsOnSetting.OnGpu), []));
    }

    /// <summary>
    /// What the kernels say of the cards on the GPU, without compiling the effect (docs/design/cpu-gpu-parity.md §4): the first node of each
    /// card that they cannot compute, with the place of the card. Nothing when the document itself cannot be read; the compiler says why.
    /// </summary>
    public static IReadOnlyList<(GraphNodeSnapshot Card, IReadOnlyList<Guid> Path, InvalidDataException Error)> Refused(GraphSnapshot document) => Seen(document).Refused;

    /// <summary>
    /// The graph as the compiler sees its particles, for the hints of an open effect: never throws, and a card that is not finished stays a
    /// Particle card. The same graph when nothing runs on the GPU. Many hints ask for the same graph, which is worked out once.
    /// </summary>
    public static GraphSnapshot InEditor(GraphSnapshot graph) => Seen(graph).Graph;

    private sealed record Looked(GraphSnapshot Graph, IReadOnlyList<(GraphNodeSnapshot Card, IReadOnlyList<Guid> Path, InvalidDataException Error)> Refused);

    private static readonly System.Runtime.CompilerServices.ConditionalWeakTable<GraphSnapshot, Looked> Known = [];

    private static Looked Seen(GraphSnapshot document)
    {
        static bool Uses(GraphSnapshot graph) => graph.Nodes.Any(node => RunsOnSetting.IsOnGpu(node) || node.ChildGraph is { } child && Uses(child));
        return Uses(document) ? Known.GetValue(document, Look) : new(document, []);
    }

    private static Looked Look(GraphSnapshot document)
    {
        var refused = new List<(GraphNodeSnapshot, IReadOnlyList<Guid>, InvalidDataException)>();
        try
        {
            var graph = VariableLowering.Lower(GroupExposedItems.Materialize(FixedChoiceLowering.Lower(GpuKernelGroups.Expand(ConstraintMatrixLowering.Lower(EventBurstLowering.Lower(document))))));
            return new(Visit(EffectNodeSchema.EachEffect(graph, (own, _) => EmitShapeLowering.Lower(own, RunsOnSetting.OnGpu)), [], (card, path, error) => refused.Add((card, path, error))), refused);
        }
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or KeyNotFoundException) { }
        return new(document, refused);
    }

    private static GraphSnapshot Visit(GraphSnapshot graph, IReadOnlyList<Guid> path, Action<GraphNodeSnapshot, IReadOnlyList<Guid>, InvalidDataException>? refused = null)
    {
        var nodes = graph.Nodes.Where(node => !RunsOnSetting.OnGpu(node)).Select(node => node.ChildGraph is { } child ? node with { ChildGraph = Visit(child, [.. path, node.Id], refused) } : node).ToList();
        if (nodes.Count == graph.Nodes.Count) return graph with { Nodes = nodes.ToArray() };
        var edges = WithoutSignalPins(graph).Connections.ToList();
        var made = new List<(GraphNodeSnapshot Particle, GpuStageInputs? Inputs)>();
        foreach (var card in graph.Nodes.Where(RunsOnSetting.OnGpu))
        {
            var pins = ValueInputs(card.ChildGraph!).ToDictionary(input => CpuParticleSchema.PortId(input.Id), input => input.Id);
            var wires = edges.Where(edge => edge.TargetNodeId == card.Id && pins.ContainsKey(edge.TargetPortId ?? "")).ToDictionary(edge => pins[edge.TargetPortId!]);
            edges.RemoveAll(wires.Values.Contains);
            made.Add(Made(card, wires, path, refused));
        }
        nodes.AddRange(made.Select(item => item.Particle));
        foreach (var (particle, inputs) in made) inputs?.Wire(particle, nodes, edges);
        var order = graph.Nodes.Select((node, index) => (node.Id, index)).ToDictionary(item => item.Id, item => item.index);
        return graph with { Nodes = nodes.OrderBy(node => order.GetValueOrDefault(node.Id, int.MaxValue)).ToArray(), Connections = edges.ToArray() };
    }

    /// <summary>Without the wires of the Signal pins of cards on the GPU: those pins are not there any more.</summary>
    private static GraphSnapshot WithoutSignalPins(GraphSnapshot graph)
    {
        var pins = graph.Nodes.Where(RunsOnSetting.OnGpu).SelectMany(card => card.ChildGraph!.Nodes.Where(stage => CpuParticleSchema.IsStage(stage.Kind))
            .SelectMany(stage => Boundaries(stage.ChildGraph!)).Where(NodeAvailability.IsSignalOnly).Select(node => (card.Id, CpuParticleSchema.PortId(node.Id)))).ToHashSet();
        return pins.Count == 0 ? graph : graph with
        {
            Connections = graph.Connections.Where(edge => !pins.Contains((edge.TargetNodeId, edge.TargetPortId ?? "")) && !pins.Contains((edge.SourceNodeId, edge.SourcePortId ?? ""))).ToArray()
        };
    }

    private static (GraphNodeSnapshot, GpuStageInputs?) Made(GraphNodeSnapshot card, IReadOnlyDictionary<Guid, GraphConnectionSnapshot> wires, IReadOnlyList<Guid> path, Action<GraphNodeSnapshot, IReadOnlyList<Guid>, InvalidDataException>? refused)
    {
        try { return Particle(card, wires, path); }
        catch (InvalidDataException error) when (refused is not null) { refused(card, path, error); return (card, null); }
    }

    private static (GraphNodeSnapshot, GpuStageInputs) Particle(GraphNodeSnapshot card, IReadOnlyDictionary<Guid, GraphConnectionSnapshot> wires, IReadOnlyList<Guid> path)
    {
        InvalidDataException Refuse(GraphNodeSnapshot node, string why) =>
            NodeAvailability.NodeError($"'{card.Name}' runs on the GPU: '{node.Name}' {why} Node {node.Id:D}.", node.Id, [.. path, card.Id]);
        var definition = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var (program, inputs) = Program(card, wires, path);
        if (GpuRenderGraph.ReadsId(card.ChildGraph!)) program = GpuBirthNumber.Keep(program);
        var flow = program.Flow.Where(step => step.Kind != FlowKind.RenderSprite).ToList();
        var settings = new Dictionary<string, GpuRendererSettings>(StringComparer.Ordinal);
        var nodes = new List<GraphNodeSnapshot>();
        if (Unread(card.ChildGraph!) is { } pin) throw Refuse(pin, "is a pin that GPU particles do not have. Run the card on the CPU.");
        foreach (var node in card.ChildGraph!.Nodes)
        {
            if (CpuParticleSchema.IsStage(node.Kind)) continue; // a kernel now
            if (GraphNodeDefinition.Find(node.Kind) is not { RendererTarget: "Cpu" } renderer) { nodes.Add(Shared(node, program)); continue; }
            var kind = RendererKind(renderer.TypeName) ?? throw Refuse(node, "does not draw GPU particles.");
            var parameters = Links(RendererBounds.OnGpu(node), program, Refuse);
            if (!RibbonRendererSchema.Is(kind))
            {
                var step = node.Id.ToString("N");
                flow.Add(new() { Id = step, Kind = FlowKind.RenderSprite });
                settings.Add(step, Settings(node, kind));
                parameters = [.. parameters, new(GpuRenderGraph.FlowIdParameter, "string", JsonSerializer.SerializeToElement(step))];
            }
            nodes.Add(node with { Kind = kind, Parameters = parameters, ChildGraph = Shared(node with { ChildGraph = RenderGraphSchema.Retarget(node.ChildGraph, kind) }, program).ChildGraph });
        }
        var child = card.ChildGraph with { Nodes = nodes.ToArray() };
        // What a GPU particle has in its program, or has no use for.
        var kept = (card.Parameters ?? []).Where(parameter => parameter.Id is not (RunsOnSetting.ParameterId or ParticleAttributeSchema.List or
            "capacity" or "seed" or "rate" or "burst" or "queueCapacity" or "liberafxCpuSpriteTopology")).ToArray();
        var state = GpuParticleEditorService.WithEmissionDefaults(new GpuEditorState { Program = program with { Flow = flow }, RendererSettings = settings }, child);
        return (GpuKernelGroups.Expand(GpuParticleEditorService.WithState(
            card with { Kind = definition.Kind, PortType = definition.PortType, PortCategory = definition.PortCategory, Parameters = kept, ChildGraph = child }, state)), inputs);
    }

    private static (GpuProgram, GpuStageInputs) Program(GraphNodeSnapshot card, IReadOnlyDictionary<Guid, GraphConnectionSnapshot> wires, IReadOnlyList<Guid> path)
    {
        try
        {
            var program = GpuKernelGroups.LowerStages(card, (uint)CpuParticleCompilation.Parameter(card, "seed").GetDouble(), CpuParticleCompilation.Parameter(card, "capacity").GetUInt32(), wires, out var inputs);
            var missing = ParticleAttributeSchema.Read(card.Parameters).Select(item => new AttributeDeclaration(GpuKernelGroups.AttributeId(item.Name, GpuKernelGroups.AttributeType(item.Type)), GpuKernelGroups.AttributeType(item.Type)))
                .Where(item => program.Attributes.All(known => known.Id != item.Id));
            return (program with { Id = "gpu_" + card.Id.ToString("N"), PlacesOfEffect = true, Attributes = [.. program.Attributes, .. missing] }, inputs);
        }
        catch (InvalidDataException error) when (!NodeAvailability.TryGetNode(error, out _, out _))
        {
            var text = $"'{card.Name}' cannot run on the GPU: {CodeText.Where(card.ChildGraph, error)}{error.Message}";
            // #612: a line of a Code node is found in its text.
            throw NodeAvailability.Marked(error) is { } node && CodeText.Find(card.ChildGraph, node) is { } line
                ? NodeAvailability.NodeError(text, node, [.. path, card.Id, .. line.Path.SkipLast(1)]) : NodeAvailability.NodeError(text, card.Id, path);
        }
    }

    /// <summary>A pin of the card that GPU particles do not have. A Signal of a stage is left out there, and the rest plays.</summary>
    private static GraphNodeSnapshot? Unread(GraphSnapshot card)
    {
        var known = card.Nodes.Where(node => CpuParticleSchema.IsStage(node.Kind)).SelectMany(stage => Boundaries(stage.ChildGraph!)).Where(NodeAvailability.IsSignalOnly).Concat(ValueInputs(card)).Select(node => node.Id).ToHashSet();
        return Boundaries(card).FirstOrDefault(node => !known.Contains(node.Id));
    }

    /// <summary>The values of the Effect Graph that the Spawn and the Update read.</summary>
    private static IEnumerable<GraphNodeSnapshot> ValueInputs(GraphSnapshot card) =>
        card.Nodes.Where(node => CpuParticleSchema.IsStage(node.Kind)).SelectMany(stage => Boundaries(stage.ChildGraph!)).Where(GpuStageInputs.Is);

    private static IEnumerable<GraphNodeSnapshot> Boundaries(GraphSnapshot graph) => graph.Nodes.SelectMany(node =>
        CpuParticleSchema.IsBoundary(node.Kind) && !CpuParticleSchema.IsRendererInput(node.Kind) ? [node] : node.ChildGraph is { } child ? Boundaries(child) : []);

    internal static GraphNodeKind? RendererKind(string name) => name switch
    {
        "CpuParticleSpriteDraw" => GpuRenderGraph.SpriteRendererKind,
        "CpuParticleModelDraw" => GpuRenderGraph.ModelRendererKind,
        "CpuParticleMetaballRenderer" => GpuRenderGraph.MetaballRendererKind,
        "CpuParticleDecalRenderer" => GpuRenderGraph.DecalRendererKind,
        LightRenderer.TypeName => GpuRenderGraph.LightRendererKind,
        "CpuParticleRibbonRenderer" => new("GpuParticleRibbonRenderer"),
        _ => null
    };

    private static GpuRendererSettings Settings(GraphNodeSnapshot node, GraphNodeKind kind)
    {
        JsonElement? Value(string id) => node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value;
        var sprite = kind == GpuRenderGraph.SpriteRendererKind;
        return new(SizeScale: sprite && Value("drawScale") is { ValueKind: JsonValueKind.Number } scale ? scale.GetDouble() : 1,
            SpriteAnimation: sprite ? SpriteAnimationData.Deserialize(Value("spriteData") ?? default) : null,
            SpriteComposition: sprite ? SpriteCompositionData.Deserialize(Value("compositionData") ?? default) : null,
            Renderer: kind == GpuRenderGraph.ModelRendererKind ? GpuSpriteRenderer.Model : kind == GpuRenderGraph.MetaballRendererKind ? GpuSpriteRenderer.Metaball
                : kind == GpuRenderGraph.DecalRendererKind ? GpuSpriteRenderer.Decal : kind == GpuRenderGraph.LightRendererKind ? GpuSpriteRenderer.Light : GpuSpriteRenderer.Sprite) { Name = node.Name };
    }

    /// <summary>The parameters of a renderer: the ones of a sprite's pictures are settings now, and a material link names an attribute by its key.</summary>
    private static IReadOnlyList<NodeParameterSnapshot> Links(GraphNodeSnapshot node, GpuProgram program, Func<GraphNodeSnapshot, string, InvalidDataException> refuse)
    {
        var parameters = (node.Parameters ?? []).Where(parameter => parameter.Id is not ("spriteData" or "compositionData" or "spriteLibrary" or "drawScale" or "topologyId")).ToArray();
        var links = ParticleMaterialBindings.ReadAll(parameters);
        if (links.All(link => ParticleAttributeSchema.NameIn(link.Attribute) is null)) return parameters;
        links = [.. links.Select(link => ParticleAttributeSchema.NameIn(link.Attribute) is not { } name ? link : link with
        {
            Attribute = ParticleMaterialBindings.GpuAttribute(GpuKernelGroups.FindAttribute(program, name)
                ?? throw refuse(node, $"has a material link to '{name}', which the particle does not have."))
        })];
        return [.. parameters.Where(parameter => parameter.Id != ParticleMaterialBindings.ParameterId),
            new(ParticleMaterialBindings.ParameterId, "string", ParticleMaterialBindings.WriteAll(links))];
    }

    /// <summary>The cards that read a custom attribute by its name, in Render Graphs and topologies.</summary>
    private static GraphNodeSnapshot Shared(GraphNodeSnapshot node, GpuProgram program)
    {
        if (RenderParticleCustomSchema.Is(node.Kind) && RenderParticleCustomSchema.Name(node.Parameters) is { Length: > 0 } name &&
            GpuKernelGroups.FindAttribute(program, name) is { } attribute)
            return node with { Parameters = RenderParticleCustomSchema.Choose(node.Parameters, attribute.Id, attribute.Type) };
        return node.ChildGraph is { } child ? node with { ChildGraph = child with { Nodes = child.Nodes.Select(item => Shared(item, program)).ToArray() } } : node;
    }
}
