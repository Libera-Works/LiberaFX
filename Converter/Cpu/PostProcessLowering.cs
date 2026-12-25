using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// Post Process Screen (#112, docs/design/post-process.md §1.1): each Screen node at the top of the Effect Graph
// becomes eight FloatX4 rows (ComposeVector4) and two Game I/O ports of kind PostProcess. The runtime reads the
// rows every frame and merges them per drawing camera (libera_spawnable_host_post_process_entries).
//   values  = the 16 parameters in table order (exposure … distortion scale)
//   control = (weight, falloff start, falloff end, screen falloff) (priority, mode, blur centre at effect, 0) (0…) (0…)
internal static class PostProcessLowering
{
    public const string KindName = DrawLevelsTree.ScreenKindName;
    public const string PortPrefix = "__LFX_POST_PROCESS.";
    public const int MaxScreens = 16;

    internal static readonly string[] ValueInputs =
    [
        "exposure", "saturation", "contrast", "tintR", "tintG", "tintB", "vignette", "aberration",
        "flashR", "flashG", "flashB", "radialBlur", "blurCenterU", "blurCenterV", "bloom", "distortion"
    ];

    private static readonly string[] Channels = ["r", "g", "b", "a"];

    public const string OnlyAtTheTop = "Post Process Screen must be at the top of the Effect Graph, not inside a group, particle system or spawned group.";

    public static bool IsNode(GraphNodeKind kind) => kind.Value == KindName;

    private static Guid Id(Guid owner, string role) => new(SHA256.HashData(
        Encoding.UTF8.GetBytes($"LiberaFx.post-process.v1:{owner:D}:{role}")).AsSpan(0, 16), true);

    /// <summary>The first row of a Screen's values: the name Core knows it by (#391, "simulationStops").</summary>
    internal static Guid RowId(Guid screen) => Id(screen, "values-row0");

    // A Screen is effect-wide: only at the top of the Effect Graph (not in groups, particles or spawned children).
    public static void Validate(GraphSnapshot root)
    {
        static bool Nested(GraphSnapshot graph) => graph.Nodes.Any(node =>
            node.ChildGraph is { } child && (child.Nodes.Any(item => IsNode(item.Kind)) || Nested(child)));
        if (Nested(root))
            throw new InvalidDataException(OnlyAtTheTop);
        if (root.Nodes.Count(node => IsNode(node.Kind)) > MaxScreens)
            throw new InvalidDataException($"An effect can contain at most {MaxScreens} Post Process Screen nodes." + LimitRegistry.Cite("post-process-screens"));
    }

    public static (GraphSnapshot Graph, IReadOnlyList<GameIoPort> Ports) Lower(GraphSnapshot graph)
    {
        var screens = graph.Nodes.Where(node => IsNode(node.Kind)).ToArray();
        if (screens.Length == 0) return (graph, []);
        if (screens.Length > MaxScreens)
            throw new InvalidDataException($"An effect can contain at most {MaxScreens} Post Process Screen nodes." + LimitRegistry.Cite("post-process-screens"));
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == KindName);
        var compose = GraphNodeDefinition.All.Single(item => item.Kind.Value == "ComposeVector4");
        var screenIds = screens.Select(node => node.Id).ToHashSet();
        var nodes = graph.Nodes.Where(node => !screenIds.Contains(node.Id)).ToList();
        var edges = graph.Connections.Where(edge => !screenIds.Contains(edge.TargetNodeId)).ToList();
        if (graph.Connections.Any(edge => screenIds.Contains(edge.SourceNodeId)))
            throw new InvalidDataException("Post Process Screen has no outputs.");
        var ports = new List<GameIoPort>();
        for (var index = 0; index < screens.Length; ++index)
        {
            var screen = screens[index];
            double Value(string id)
            {
                var value = screen.Parameters?.FirstOrDefault(item => item.Id == id)?.Value ??
                    definition.Parameters.Single(item => item.Id == id).DefaultValue;
                return value.ValueKind switch
                {
                    JsonValueKind.True => 1,
                    JsonValueKind.False => 0,
                    JsonValueKind.Number => value.GetDouble(),
                    _ => throw new InvalidDataException($"Post Process Screen parameter '{id}' must be a number.")
                };
            }
            GraphNodeSnapshot Row(Guid id, IReadOnlyList<double> lanes) => new(id, compose.Kind, compose.Name, screen.X, screen.Y,
                compose.PortType, compose.PortCategory, Parameters: Channels.Select((channel, lane) =>
                    new NodeParameterSnapshot(channel, "float", JsonSerializer.SerializeToElement(lanes[lane]))).ToArray());
            var valueRows = Enumerable.Range(0, 4).Select(row => Id(screen.Id, "values-row" + row)).ToArray();
            var controlRows = Enumerable.Range(0, 4).Select(row => Id(screen.Id, "control-row" + row)).ToArray();
            for (var row = 0; row < 4; ++row)
                nodes.Add(Row(valueRows[row], ValueInputs.Skip(row * 4).Take(4).Select(Value).ToArray()));
            var falloffStart = Math.Max(0, Value("falloffStart"));
            var mode = Value("mode");
            if (mode is not (0 or 1)) throw new InvalidDataException("Post Process Screen mode must be Blend or Override.");
            nodes.Add(Row(controlRows[0], [Value("weight"), falloffStart, Value("falloffEnd"), Value("screenFalloff")]));
            nodes.Add(Row(controlRows[1], [Math.Round(Value("priority")), mode, Value("autoBlurCenter"), 0]));
            nodes.Add(Row(controlRows[2], [0, 0, 0, 0]));
            nodes.Add(Row(controlRows[3], [0, 0, 0, 0]));
            foreach (var edge in graph.Connections.Where(edge => edge.TargetNodeId == screen.Id))
            {
                var lane = Array.IndexOf(ValueInputs, edge.TargetPortId);
                if (edge.TargetPortId == "weight")
                    edges.Add(edge with { TargetNodeId = controlRows[0], TargetPortId = "r" });
                else if (lane >= 0)
                    edges.Add(edge with { TargetNodeId = valueRows[lane / 4], TargetPortId = Channels[lane % 4] });
                else
                    throw new InvalidDataException($"Post Process Screen has no input '{edge.TargetPortId}'.");
            }
            ports.Add(new GameIoPort(valueRows[0], $"{PortPrefix}{index}.values", GameIoPortKind.PostProcess, 16, false, valueRows));
            ports.Add(new GameIoPort(controlRows[0], $"{PortPrefix}{index}.control", GameIoPortKind.PostProcess, 16, false, controlRows));
        }
        if (nodes.Select(node => node.Id).Distinct().Count() != nodes.Count)
            throw new InvalidDataException("Post Process Screen row ID collision.");
        return (graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() }, ports);
    }
}
