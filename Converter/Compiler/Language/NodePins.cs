using System.Runtime.CompilerServices;
using System.Text.RegularExpressions;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>
/// The pins of one node as the text names them. A pin that comes from the graph inside the node has the name of the line in there
/// (<c>Life</c>, <c>spawn.Lift</c>, <c>ring.radius</c>), as the ids of the ports hold ids of nodes, which nobody could read or write.
/// A name that could mean two things is not used: that pin shows its id.
/// </summary>
internal sealed partial class NodePins
{
    private readonly Dictionary<string, string> _inputs = new(StringComparer.Ordinal), _outputs = new(StringComparer.Ordinal);
    private readonly Dictionary<string, string> _inputTexts = new(StringComparer.Ordinal), _outputTexts = new(StringComparer.Ordinal);
    // The ids of the pins that have another name in the text. Files from before 2027 have them.
    private readonly Dictionary<string, string> _former = new(StringComparer.Ordinal);
    private readonly Dictionary<string, Guid> _items = new(StringComparer.Ordinal);
    private readonly Dictionary<Guid, string> _itemTexts = [];

    [GeneratedRegex("[0-9a-f]{8}-?[0-9a-f]{4}-?[0-9a-f]{4}-?[0-9a-f]{4}-?[0-9a-f]{12}", RegexOptions.CultureInvariant)]
    private static partial Regex Id();

    /// <summary>Null when the definition of the node is missing: its pins are then only known by their wires.</summary>
    public GraphNodeDefinition? Definition { get; }

    /// <summary>The definition does not say which pins there are, as the renderer of this Render Output is not known. They keep their ids, like those of an unknown node.</summary>
    public bool Open { get; }

    private static readonly ConditionalWeakTable<GraphNodeDefinition, NodePins> Plain = new();

    /// <summary>The pins of a node. Those without a graph inside follow from the definition alone, so a definition of the catalog has them once.</summary>
    public static NodePins Of(GraphNodeDefinition? definition, GraphSnapshot? child, Func<Guid, string?> line) =>
        definition is not null && child is null && ReferenceEquals(GraphNodeDefinition.Find(definition.Kind), definition)
            ? Plain.GetValue(definition, static own => new(own, null, static _ => null)) : new(definition, child, line);

    /// <param name="definition">With the pins that the parameters and the inner graph give (<see cref="Effective"/>).</param>
    /// <param name="line">The name of the line of a node in the inner graphs.</param>
    private NodePins(GraphNodeDefinition? definition, GraphSnapshot? child, Func<Guid, string?> line)
    {
        Definition = definition;
        Open = definition?.Kind.Value == RenderGraphSchema.OutputKind && definition.InputPorts is null or { Count: 0 };
        Dictionary<Guid, string>? inside = null;
        string Text(string port, string? call)
        {
            if (child is null || !Id().Match(port).Success) return Words.Pin(call ?? port);
            if (inside is null) Collect(child, "", inside = [], 0);
            var match = Id().Match(port);
            if (!Guid.TryParse(match.Value, out var id) || !inside.TryGetValue(id, out var path)) return Words.Pin(port);
            var rest = port[(match.Index + match.Length)..];
            return rest.Length == 0 ? path : rest[0] is ':' or '_' && Words.IsPlain(rest[1..]) ? path + "." + Words.Pin(call ?? rest[1..]) : Words.Pin(port);
        }
        void Collect(GraphSnapshot graph, string path, Dictionary<Guid, string> into, int depth)
        {
            foreach (var node in graph.Nodes)
            {
                if (line(node.Id) is not { } name) continue;
                var text = path + Words.Pin(name);
                into.TryAdd(node.Id, text);
                if (node.ChildGraph is { } inner && depth < 1) Collect(inner, text + ".", into, depth + 1);
            }
        }
        void Add(IEnumerable<(string Id, string? Call)> ports, Dictionary<string, string> byText, Dictionary<string, string> byPort)
        {
            var all = ports.ToArray();
            var ids = all.Select(port => Words.Pin(port.Id)).ToHashSet(StringComparer.Ordinal);
            // The pins that the node itself has keep their names; one from the inner graph that has the same shows its id.
            foreach (var (port, call) in all.OrderBy(port => Id().IsMatch(port.Id)))
            {
                var (text, id) = (Text(port, call), Words.Pin(port));
                // The id of another pin stays free for that one, and a value of the node is no pin.
                if (text != id && (ids.Contains(text) || call is not null && definition!.Parameters.Any(parameter => Words.Pin(parameter.Id) == text)) || !byText.TryAdd(text, port))
                    byText.TryAdd(text = id, port);
                byPort.TryAdd(port, text);
            }
        }
        Add(definition?.InputPorts?.Select(port => (port.Id, port.Call)) ?? [], _inputs, _inputTexts);
        foreach (var port in definition?.InputPorts ?? [])
            if (port.Call is not null && !Id().IsMatch(port.Id) && _inputs.TryAdd(Words.Pin(port.Id), port.Id)) _former[Words.Pin(port.Id)] = _inputTexts[port.Id];
        foreach (var port in definition?.InputPorts ?? [])
            foreach (var word in port.FormerCalls)
                if (_inputs.TryAdd(Words.Pin(word), port.Id)) _former[Words.Pin(word)] = _inputTexts[port.Id];
        Add(definition?.OutputPorts?.Select(port => (port.Id, (string?)null)) ?? [], _outputs, _outputTexts);
        foreach (var item in child?.ExposedItems ?? [])
        {
            var text = string.IsNullOrWhiteSpace(item.Name) || definition?.Parameters.Any(parameter => parameter.Id == item.Name) == true
                ? Words.Pin(item.Id.ToString("D")) : Words.Pin(item.Name);
            if (!_items.TryAdd(text, item.Id)) _items.TryAdd(text = Words.Pin(item.Id.ToString("D")), item.Id);
            _itemTexts.TryAdd(item.Id, text);
        }
    }

    /// <summary>The definition with the pins that its parameters and its inner graph give. Throws InvalidDataException for parameters that say nonsense.</summary>
    public static GraphNodeDefinition Effective(GraphNodeSnapshot node) => GraphPolymorphism.ResolveAlone(node);

    /// <summary>The words of the text for a port, null for the one that has no id.</summary>
    public string InputText(string port) => _inputTexts.GetValueOrDefault(port) ?? Words.Pin(port);
    public string OutputText(string port) => _outputTexts.GetValueOrDefault(port) ?? Words.Pin(port);
    public string ItemText(Guid item) => _itemTexts.GetValueOrDefault(item) ?? Words.Pin(item.ToString("D"));

    /// <summary>The name of a value on the card: that of the pin that it stands for.</summary>
    public string ValueText(string parameter) => _former.GetValueOrDefault(Words.Pin(parameter)) ?? Words.Pin(parameter);
    /// <summary>The name of a value behind the name of its line (<c>clamp1.min</c>), where an output of that name goes first.</summary>
    public string ReadText(string parameter) => ValueText(parameter) is var text && Output(text) is null ? text : Words.Pin(parameter);
    public NodeParameterDefinition? Value(string text) => Definition?.Parameters.FirstOrDefault(item => Words.Pin(item.Id) is var id && (id == text || ValueText(item.Id) == Today(text)));
    /// <summary>The name that the text has today for a pin or a value.</summary>
    public string Today(string text) => _former.GetValueOrDefault(text) ?? text;
    /// <summary>The names of the inputs that files from before have, with those of today.</summary>
    public IReadOnlyDictionary<string, string> Former => _former;

    public string? Input(string text) => _inputs.GetValueOrDefault(text);
    public string? Output(string text) => _outputs.GetValueOrDefault(text);
    /// <summary>A pin that is gone, or whose name could mean two things, by the id that the printer gives it: nobody writes one of those by mistake.</summary>
    public static bool IsId(string text) => Id().IsMatch(text);
    public Guid? Item(string text) => _items.TryGetValue(text, out var id) ? id : null;
    public IEnumerable<string> Inputs => _inputTexts.Values;
    public IEnumerable<string> Outputs => _outputTexts.Values;
    public IEnumerable<string> Items => _itemTexts.Values;

    /// <summary>The input that starts the node when it stands in an <c>on</c>; null when it has none.</summary>
    public string? MainSignal => Definition is null ? "signal" : Definition.InputPorts?.FirstOrDefault(port => port.Category == GraphPortCategory.Signal)?.Id;
    /// <summary>The input of a value without a name: a, b, c … of a calculation, whatever the order in the definition is, or the only one, which has no id (null).</summary>
    public string? Positional(int index) => Definition?.InputPorts is not { } ports ? null : Lanes(ports) is { } lanes ? index < lanes.Length ? lanes[index].ToString() : "" : ((char)('a' + index)).ToString();
    /// <summary>A vector is made of its lanes in their order: <c>vector3(x, y, z)</c>.</summary>
    private static string? Lanes(IReadOnlyList<GraphInputPortDefinition> ports) => ports.Count is < 2 or > 4 ? null
        : new[] { "xyzw", "rgba" }.FirstOrDefault(lanes => ports.Select((port, index) => port.Id == lanes[index].ToString()).All(own => own));

    /// <summary>The output that the name of the line alone means. False when there is none of this category.</summary>
    public bool First(bool signal, out string? port)
    {
        port = null;
        if (Definition?.OutputPorts is not { } ports) return Definition is null || (Definition.PortCategory == GraphPortCategory.Signal) == signal;
        port = ports.FirstOrDefault(item => (item.Category == GraphPortCategory.Signal) == signal)?.Id;
        return port is not null;
    }
}
