using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #351 (docs/design/vertex-animation.md §3): the pin Animation on the Render Output of a Model Renderer that draws a Vertex
/// Animation: the place in the animation, 0 to 1. Without a wire the compiler puts nodes there that play it with the particle's
/// age. The pin is there while the renderer's Model is a Vertex Animation, and stays while something is wired to it.
/// </summary>
public static class VertexAnimationPins
{
    public const string NodeType = "VertexAnimation", PinId = "animation";
    /// <summary>Hidden on the Render Output: the pin is shown.</summary>
    public const string Parameter = "vertexAnimation";
    private const string DataParameter = "animationData", InfoParameter = "animationInfo", StartParameter = "start";
    private static readonly RenderGraphOutputDefinition Slot =
        new(PinId, "Animation", "Float", RenderGraphSpace.None, new RenderGraphOutputDefault(null, [0.0])) { DisplayNameKey = "RenderGraph.Port.Animation" };

    /// <summary>What the converter needs of a card's frames; the rest is in the file itself.</summary>
    private sealed record Playing(bool Loop, float Seconds);

    public static bool Is(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.TypeName == NodeType;
    public static bool Supports(GraphNodeKind renderer) =>
        GraphNodeDefinition.Find(renderer)?.TypeName is "CpuParticleModelDraw" or GpuRenderGraph.ModelRendererName;

    public static bool Shown(IReadOnlyList<NodeParameterSnapshot>? output) =>
        output?.FirstOrDefault(parameter => parameter.Id == Parameter)?.Value.ValueKind == JsonValueKind.True;

    /// <summary>The pin of a renderer's Render Output, or none.</summary>
    public static IReadOnlyList<RenderGraphOutputDefinition> Slots(IReadOnlyList<NodeParameterSnapshot>? output) => Shown(output) ? [Slot] : [];

    /// <summary>The parameters of a Render Output with or without the pin.</summary>
    public static IReadOnlyList<NodeParameterSnapshot> With(IReadOnlyList<NodeParameterSnapshot>? output, bool shown)
    {
        var others = (output ?? []).Where(parameter => parameter.Id != Parameter);
        return shown ? [.. others, new NodeParameterSnapshot(Parameter, "bool", JsonSerializer.SerializeToElement(true))] : [.. others];
    }

    /// <summary>Whether the renderer that owns the graph at <paramref name="path"/> draws a Vertex Animation. Null: it does not say, because the
    /// model comes from outside of a group.</summary>
    public static bool? Draws(GraphSnapshot root, IReadOnlyList<Guid> path)
    {
        if (path.Count < 2) return false;
        var graph = root;
        foreach (var id in path.Take(path.Count - 2))
        {
            if (graph.Nodes.FirstOrDefault(node => node.Id == id)?.ChildGraph is not { } child) return false;
            graph = child;
        }
        if (graph.Nodes.FirstOrDefault(node => node.Id == path[^2]) is not { } holder ||
            RendererInputs.OuterPin(holder.ChildGraph, path[^1], RendererInputs.ModelPort) is not { } pin) return false;
        var edge = graph.Connections.FirstOrDefault(item => item.TargetNodeId == holder.Id && item.TargetPortId == pin);
        for (var step = 0; edge is not null && step < 64; ++step)
        {
            if (graph.Nodes.FirstOrDefault(node => node.Id == edge.SourceNodeId) is not { } source) return false;
            if (Is(source.Kind)) return true;
            var type = GraphNodeDefinition.Find(source.Kind)?.TypeName;
            if (type is "EngineModel" or "ProceduralModel") return false;
            if (type != "Reroute") return null;
            edge = graph.Connections.FirstOrDefault(item => item.TargetNodeId == source.Id);
        }
        return false;
    }

    /// <summary>The frames of a card: the bytes of their file (LFBK).</summary>
    public static byte[] Frames(GraphNodeSnapshot card) => Text(card).TryGetBytesFromBase64(out var bytes) ? bytes : throw Damaged(card);

    private static JsonElement Text(GraphNodeSnapshot card) =>
        card.Parameters?.FirstOrDefault(parameter => parameter.Id == DataParameter)?.Value is { ValueKind: JsonValueKind.String } data && !data.ValueEquals("")
            ? data : throw new InvalidDataException($"'{card.Name}' has no animation yet. Choose its file.");

    /// <summary>
    /// The renderer as it is compiled. With a Vertex Animation (<paramref name="card"/>) its Render Output has the pin, and a pin without a wire
    /// gets nodes: the particle's age divided by the length, plus the particle's seed when Start is Random; a loop takes the
    /// fraction, and without a loop it stays at 1. Without a Vertex Animation the pin and its wire are dropped.
    /// </summary>
    public static GraphNodeSnapshot Prepare(GraphNodeSnapshot renderer, GraphNodeSnapshot? card)
    {
        if (card is null && renderer.ChildGraph is null) return renderer;
        renderer = RenderGraphSchema.WithDefault(renderer);
        var graph = renderer.ChildGraph!;
        if (graph.Nodes.FirstOrDefault(node => node.Kind.Value == RenderGraphSchema.OutputKind) is not { } output) return renderer;
        if (card is null && !Shown(output.Parameters)) return renderer;
        bool Wire(GraphConnectionSnapshot edge) => edge.TargetNodeId == output.Id && edge.TargetPortId == PinId;
        var nodes = graph.Nodes.Select(node => node.Id == output.Id ? node with { Parameters = With(node.Parameters, card is not null) } : node).ToList();
        var edges = graph.Connections.Where(edge => card is not null || !Wire(edge)).ToList();
        if (card is not null && !edges.Any(Wire)) Play(card, renderer, output, nodes, edges);
        return renderer with { ChildGraph = graph with { Nodes = nodes, Connections = edges } };
    }

    private static void Play(GraphNodeSnapshot card, GraphNodeSnapshot renderer, GraphNodeSnapshot output, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        Text(card); // a card without a file says so, before anything is called damaged
        var info = card.Parameters?.FirstOrDefault(parameter => parameter.Id == InfoParameter)?.Value is { ValueKind: JsonValueKind.String } text
            ? Read(card, text.GetString()!) : throw Damaged(card);
        if (info.Seconds <= 0) return; // one frame
        GraphNodeSnapshot Node(string type, params (string Id, double Value)[] values)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == type);
            var node = new GraphNodeSnapshot(Id($"LiberaFx.render.animation:{renderer.Id:D}:{type}"), definition.Kind, definition.Name,
                output.X - 200, output.Y, definition.PortType, definition.PortCategory,
                Parameters: values.Length == 0 ? null : [.. values.Select(value => new NodeParameterSnapshot(value.Id, "float", JsonSerializer.SerializeToElement(value.Value)))]);
            nodes.Add(node);
            return node;
        }
        void Connect(GraphNodeSnapshot from, GraphNodeSnapshot to, string port) =>
            edges.Add(new(from.Id, to.Id, port, GraphNodeDefinition.Find(from.Kind)!.OutputPorts is { Count: > 0 } ports ? ports[0].Id : null));
        var particle = Node(RenderGraphSchema.ParticleKind);
        var place = Node("Divide", ("b", info.Seconds));
        edges.Add(new(particle.Id, place.Id, "a", "age"));
        if (info.Loop)
        {
            var random = card.Parameters?.FirstOrDefault(parameter => parameter.Id == StartParameter)?.Value is { ValueKind: JsonValueKind.String } start && start.ValueEquals("random");
            if (random)
            {
                var sum = Node("Add");
                Connect(place, sum, "a");
                edges.Add(new(particle.Id, sum.Id, "b", "seed"));
                place = sum;
            }
            var fraction = Node("Fraction");
            Connect(place, fraction, "a");
            place = fraction;
        }
        else
        {
            var end = Node("Min", ("b", 1.0));
            Connect(place, end, "a");
            place = end;
        }
        Connect(place, output, PinId);
    }

    private static Guid Id(string seed) => new(SHA256.HashData(Encoding.UTF8.GetBytes(seed)).AsSpan(0, 16), true);

    private static Playing Read(GraphNodeSnapshot card, string text)
    {
        try { return JsonSerializer.Deserialize<Playing>(text, new JsonSerializerOptions(JsonSerializerDefaults.Web)) ?? throw Damaged(card); }
        catch (JsonException) { throw Damaged(card); }
    }

    private static InvalidDataException Damaged(GraphNodeSnapshot card) => new($"The frames of '{card.Name}' are damaged. Press Read Again.");
}
