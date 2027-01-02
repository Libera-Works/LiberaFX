using System.Collections.Concurrent;
using System.Runtime.CompilerServices;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>What a pin of a line reads: another line, or an input of the card.</summary>
internal readonly record struct ContentWire(string? Line, string? Port, string? Input);

/// <summary>One calculation of a content, and what its pins read.</summary>
internal sealed record ContentLine(GraphNodeSnapshot Node, int Place, IReadOnlyList<(string? Pin, ContentWire From)> Wires);

/// <summary>
/// The text of a content as lines, for one choice of its settings and one width of its <c>Any</c> (#648). It is read when a graph first has such a card, and kept: two cards with the same
/// settings have the same lines.
/// </summary>
internal sealed class ContentReading
{
    private const int MostKept = 64, MostChoices = 1024;
    // A reading belongs to the definitions of its moment, which are another list as soon as one comes: a name in the text can be another node then, or be one at last.
    private static readonly ConditionalWeakTable<IReadOnlyList<GraphNodeDefinition>, ConditionalWeakTable<GraphNodeDefinition, ConcurrentDictionary<string, ContentReading>>> Sets = [];
    private static ConditionalWeakTable<GraphNodeDefinition, ConcurrentDictionary<string, ContentReading>> Kept => Sets.GetOrCreateValue(GraphNodeDefinition.All);

    public IReadOnlyList<ContentLine> Lines { get; private init; } = [];
    /// <summary>What each output gives, by its id.</summary>
    public IReadOnlyDictionary<string, ContentWire> Outputs { get; private init; } = new Dictionary<string, ContentWire>();
    /// <summary>What an input reads while it has no wire, by its id.</summary>
    public IReadOnlyDictionary<string, ContentWire> Defaults { get; private init; } = new Dictionary<string, ContentWire>();
    /// <summary>The line of the text that has each input.</summary>
    public IReadOnlyDictionary<string, int> Inputs { get; private init; } = new Dictionary<string, int>();
    public EffectProblem? Problem { get; private init; }
    private CodeRead? Read { get; init; }
    private IReadOnlySet<string> Asked { get; init; } = new HashSet<string>();

    public static ContentReading Of(GraphNodeDefinition node, IReadOnlyDictionary<string, JsonElement> values, string width)
    {
        var settings = ContentText.Settings(node).ToDictionary(item => item.Id, item => values.TryGetValue(item.Id, out var own) && NodeParameter.IsValidValue(item.Type, own) ? own : item.DefaultValue);
        var key = new StringBuilder(width);
        foreach (var (id, value) in settings) key.Append('\n').Append(id).Append('=').Append(value.GetRawText());
        var kept = Kept.GetOrCreateValue(node);
        if (kept.TryGetValue(key.ToString(), out var known)) return known;
        // A setting can be any text. What is not kept is read again and is the same.
        if (kept.Count >= MostKept) kept.Clear();
        var made = Make(node, settings, width);
        // A mistake may say how a node pack is now, which changes without a new definition.
        return made.Problem is null ? kept[key.ToString()] = made : made;
    }

    private static ContentReading Make(GraphNodeDefinition node, IReadOnlyDictionary<string, JsonElement> settings, string width)
    {
        var content = new ContentText(node, settings, width);
        var read = CodeText.ReadContent(string.Join('\n', node.Content!.Lines), content);
        if (read.Problems.FirstOrDefault(problem => problem.Kind != EffectProblemKind.Note) is { } problem) return new() { Problem = problem, Asked = content.Asked };

        var byId = read.Graph.Nodes.ToDictionary(item => item.Id);
        var into = read.Graph.Connections.ToLookup(wire => wire.TargetNodeId);
        // A line that is only another name for a value is no calculation: whoever reads it reads that value.
        ContentWire From(GraphConnectionSnapshot wire)
        {
            var source = byId[wire.SourceNodeId];
            if (GroupBoundarySchema.IsInput(source.Kind)) return new(null, null, content.InputId(source.Name));
            return source.Kind == NamedValues.Declaration ? From(into[source.Id].Single()) : new(source.Name, wire.SourcePortId, null);
        }
        var inputs = read.Graph.Nodes.Where(item => GroupBoundarySchema.IsInput(item.Kind)).ToArray();
        var defaults = new Dictionary<string, ContentWire>(StringComparer.Ordinal);
        foreach (var input in inputs)
            if (read.Graph.Nodes.FirstOrDefault(item => item.Name == LineParser.DefaultLine(input.Name)) is { } reads)
                defaults.Add(content.InputId(input.Name), reads.Kind == NamedValues.Declaration ? From(into[reads.Id].Single()) : new(reads.Name, GraphNodeDefinition.Find(reads.Kind)!.OutputPorts?.FirstOrDefault()?.Id, null));
        var lines = read.Graph.Nodes.Where(item => item.Kind != GraphNodeKind.Comment && item.Kind != NamedValues.Declaration && !GroupBoundarySchema.IsInput(item.Kind) && !GroupBoundarySchema.IsOutput(item.Kind))
            .Select(item => new ContentLine(item, read.Places[item.Id].Line, [.. into[item.Id].Select(wire => (wire.TargetPortId, From(wire)))])).ToArray();
        var places = inputs.ToDictionary(item => content.InputId(item.Name), item => read.Places[item.Id].Line);
        return new()
        {
            Lines = lines, Defaults = defaults, Inputs = places, Read = read, Asked = content.Asked, Problem = Circle(lines, defaults, places),
            Outputs = read.Graph.Nodes.Where(item => GroupBoundarySchema.IsOutput(item.Kind)).ToDictionary(item => content.OutputId(item.Name["output ".Length..]), item => From(into[item.Id].Single()))
        };
    }

    // The reader sees an input as the beginning of something. Two that read each other while they have no wire never begin.
    private static EffectProblem? Circle(IReadOnlyList<ContentLine> lines, Dictionary<string, ContentWire> defaults, Dictionary<string, int> places)
    {
        var byName = lines.ToDictionary(line => line.Node.Name);
        var done = new HashSet<ContentWire>();
        var open = new List<string>();
        EffectProblem? Visit(ContentWire wire)
        {
            if (wire.Input is { } input)
            {
                if (open.Contains(input))
                    return new(EffectFile.Main, places[input], 1, $"Without wires these inputs need each other's values: {EffectReader.List(open.SkipWhile(name => name != input).Select(ContentText.Name))}.", EffectProblemKind.Wrong);
                if (!defaults.TryGetValue(input, out var reads) || !done.Add(wire)) return null;
                open.Add(input);
                var found = Visit(reads);
                open.RemoveAt(open.Count - 1);
                return found;
            }
            // Another output of the same line is the same calculation.
            return done.Add(wire with { Port = null }) ? byName[wire.Line!].Wires.Select(item => Visit(item.From)).FirstOrDefault(found => found is not null) : null;
        }
        return defaults.Keys.Select(input => Visit(new(null, null, input))).FirstOrDefault(found => found is not null);
    }

    /// <summary>The node that holds a value of this type of a card, or null.</summary>
    public static GraphNodeDefinition? Constant(string type) => type switch
    {
        "float" => "Float", "vector2" => "FloatX2", "vector3" => "FloatX3", "vector4" => "FloatX4", "color" => "Color", "int" => "Int32", "bool" => "Bool", _ => null
    } is { } kind ? GraphNodeDefinition.Find(new(kind)) : null;

    /// <summary>
    /// Every mistake of a content: with each choice that its text asks for, each width of <c>Any</c>, and each place where the node can stand. For the tests and for the author of a node; the
    /// converter reads only what a graph has.
    /// </summary>
    public static IReadOnlyList<string> Check(GraphNodeDefinition node)
    {
        if (node.Content is null) return [];
        var problems = new List<string>();
        var settings = ContentText.Settings(node).ToArray();
        var asked = new HashSet<string>(StringComparer.Ordinal);
        var seen = new HashSet<string>(StringComparer.Ordinal);
        var look = new Queue<Dictionary<string, JsonElement>>();
        void Look(Dictionary<string, JsonElement> values)
        {
            if (seen.Count < MostChoices && seen.Add(string.Join('\n', values.OrderBy(item => item.Key, StringComparer.Ordinal).Select(item => $"{item.Key}={item.Value.GetRawText()}")))) look.Enqueue(values);
        }
        Look([]);
        // A setting that is only handed on is tried alone; one that the text asks for together with the others.
        foreach (var setting in settings)
            foreach (var value in Values(setting)) Look(new() { [setting.Id] = value });
        while (look.TryDequeue(out var values))
        {
            foreach (var width in node.AnyPins.Count > 0 ? ContentText.Widths : [GraphPolymorphism.ScalarType])
            {
                var reading = Of(node, values, width);
                foreach (var setting in settings.Where(item => reading.Asked.Contains(item.Id)))
                    foreach (var value in Values(setting)) Look(new(values) { [setting.Id] = value });
                if (reading.Problem is { } problem) problems.Add($"Line {problem.Line}: {problem.Message}");
                if (reading.Read is not { } read || width != GraphPolymorphism.ScalarType) continue;
                foreach (var place in Enum.GetValues<NodePlace>().Where(node.Places.IsUsable))
                    foreach (var wrong in NodeAvailability.Problems(read.Graph, place, []).Where(wrong => !wrong.Plays && !GroupBoundarySchema.IsInput(wrong.Node.Kind) && !GroupBoundarySchema.IsOutput(wrong.Node.Kind)))
                        problems.Add($"Line {read.Places.GetValueOrDefault(wrong.Node.Id).Line}: {NodeAvailability.Describe(wrong)}");
            }
        }
        if (Around(node, []) is { } circle) problems.Add(circle);
        return [.. problems.Distinct()];
    }

    private static IEnumerable<JsonElement> Values(NodeParameterDefinition setting) => setting.Type switch
    {
        "bool" => [JsonSerializer.SerializeToElement(false), JsonSerializer.SerializeToElement(true)],
        "int" => new[] { setting.Editor?.Minimum, setting.DefaultValue.GetInt32(), setting.Editor?.Maximum }.OfType<double>().Distinct().Select(value => JsonSerializer.SerializeToElement((int)value)),
        "string" => setting.Editor?.Choices?.Select(choice => JsonSerializer.SerializeToElement(choice.Value)) ?? [setting.DefaultValue],
        _ => GraphEnumDefinition.TryGetTypeId(setting.Type, out var id) && GraphEnumDefinition.All.TryGetValue(id, out var values) ? values.Values.Select(item => JsonSerializer.SerializeToElement(item.Value)) : [setting.DefaultValue]
    };

    private static string? Around(GraphNodeDefinition node, IReadOnlyList<GraphNodeDefinition> open)
    {
        if (open.Contains(node)) return NodeContent.NeedEachOther(open, node);
        foreach (var inner in (Kept.TryGetValue(node, out var known) && !known.IsEmpty ? known.Values.ToArray() : [Of(node, new Dictionary<string, JsonElement>(), GraphPolymorphism.ScalarType)])
            .SelectMany(reading => reading.Lines).Select(line => GraphNodeDefinition.Find(line.Node.Kind)!).Where(item => item.Content is not null).Distinct())
            if (Around(inner, [.. open, node]) is { } circle) return circle;
        return null;
    }
}
