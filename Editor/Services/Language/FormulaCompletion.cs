using System.Globalization;
using System.Text.Json;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Services.Language;

/// <summary>
/// #621: the words of a formula. The calls, their arguments and their texts come from the node definitions, the names from the graph that the field stands in, so there is no
/// list to keep in step with them. What does not fit the type that is wanted at the caret stands below what does.
/// </summary>
internal sealed class FormulaCompletion : ICompletionSource
{
    private const int Most = 60;
    private readonly GraphWorkspaceViewModel _graph;
    private readonly string? _wanted;
    private readonly Func<GraphNodeKind, bool> _can;
    private readonly IReadOnlyList<(string Name, GraphNodeSnapshot Node, GraphNodeDefinition Definition, NodePins Pins)> _names;
    private readonly IReadOnlyList<(string Call, GraphNodeDefinition Definition)> _calls;
    private readonly bool _picture; // the text of a Code node in the graph of a picture, which has words of its own (CodePictures)

    /// <param name="wanted">The type of the field, or of the one number that the formula is for.</param>
    public FormulaCompletion(GraphWorkspaceViewModel graph, GraphNodeViewModel node, string wanted)
    {
        (_graph, _wanted, _can) = (graph, wanted, kind => graph.CanCreateNode(kind, out _));
        _names = graph.FormulaNames(node);
        _calls = [.. GraphConversionRegistry.Offered(graph.AvailableNodeDefinitions)
            .Where(definition => IsFunction(definition) && graph.CanCreateNode(definition.Kind, out _))
            .Select(definition => (EffectCalls.Name(definition.Kind), definition)).Where(item => item.Item1 is not null).Select(item => (item.Item1!, item.definition))];
    }

    /// <summary>For the text of a Code node: the names are those of its lines.</summary>
    internal FormulaCompletion(GraphWorkspaceViewModel graph, IReadOnlyList<(string Name, GraphNodeSnapshot Node, GraphNodeDefinition Definition, NodePins Pins)> names, string? wanted)
    {
        _picture = CodePictures.IsPlace(graph.CurrentPlace);
        // The text says and, or, not, a > b and c ? a : b with signs of its own.
        (_graph, _wanted, _names, _can) = (graph, wanted, names, kind => GraphNodeDefinition.TryFind(kind.Value, out var found, graph.AvailableNodeDefinitions) && NodeAvailability.IsUsable(found!, graph.CurrentPlace));
        _calls = [.. GraphConversionRegistry.Offered(graph.AvailableNodeDefinitions)
            .Where(definition => IsFunction(definition) && CodeText.Refusal(definition) is null && definition.TypeName is not ("And" or "Or" or "Not") && _can(definition.Kind) && (!_picture || ImageNodeCatalog.Has(definition.Kind)))
            .Select(definition => (Said(definition), definition)).Where(item => item.Item1 is not null).Select(item => (item.Item1!, item.definition))];
    }

    private string? Said(GraphNodeDefinition definition) => EffectCalls.Name(definition.Kind) is { } call ? _picture ? CodePictures.Short(call) : call : null;
    private GraphNodeDefinition? Called(string call) => EffectCalls.Find(_picture ? CodePictures.Resolve(call) : call);

    private static bool IsFunction(GraphNodeDefinition definition) => !UnknownNodes.IsUnknown(definition) && definition.Kind != GraphNodeKind.Comment &&
        !EffectReader.NeedsGraph(definition.Kind) && !EffectReader.IsClosed(definition.Kind) && definition.Kind.Value is not ("Reroute" or "NamedRerouteDeclaration" or "NamedRerouteUsage") &&
        !ConstantFormula.Is(definition.Kind) && Output(definition) is not null;

    // The type of the first value that comes out.
    private static string? Output(GraphNodeDefinition definition) => definition.OutputPorts is not { } ports ? definition.PortCategory == GraphPortCategory.Signal ? null : definition.PortType
        : ports.FirstOrDefault(port => (port.Category ?? definition.PortCategory) != GraphPortCategory.Signal) is { } port ? port.PortType ?? definition.PortType : null;

    private static bool IsAnyType(GraphNodeDefinition definition) => GraphPolymorphism.TryFamily(definition.Kind, out var family) && family.Variants.Count > 1 && family.Variants.Values.Any(item => Output(item) != Output(definition));

    private static bool Fits(string? type, string? wanted, bool any) => any || wanted is null || type == wanted;

    public CompletionOffer? Offer(string text, int caret, bool asked)
    {
        caret = Math.Clamp(caret, 0, text.Length);
        if (Place(text, caret) is not { InNumber: false } place) return null;
        var word = text[place.Start..caret];
        if (word.Length == 0 && !asked && place.Owner is null || word.Length > 0 && char.IsAsciiDigit(word[0])) return null;
        // The letters behind the caret belong to the word as well.
        var end = caret;
        while (end < text.Length && Words.IsPart(text[end])) end++;
        if (place.Quoted && end < text.Length && text[end] == '`') end++;
        var entries = place.Owner is { } owner ? Pins(owner) : [.. Names(place.Type), .. Attributes(place.Type), .. Calls(place.Type), .. Arguments(place)];
        var typed = word.TrimStart('`');
        var found = entries.Select(entry => (Entry: entry, Rank: Rank(entry, typed))).Where(item => item.Rank < 9)
            .OrderBy(item => item.Rank / 2).ThenByDescending(item => item.Entry.Fits).ThenBy(item => item.Rank).ThenBy(item => item.Entry.Label.Length).ThenBy(item => item.Entry.Label, StringComparer.OrdinalIgnoreCase)
            .Take(Most).Select(item => item.Entry).ToArray();
        if (typed.Length == 0) found = [.. found.OrderByDescending(entry => entry.Fits)];
        // The word is complete already: a list with only this one is in the way.
        if (found.Length == 0 || !asked && found.Length == 1 && found[0].Insert == text[place.Start..end]) return null;
        // A bracket that is there already is not written again.
        if (end < text.Length && text[end] == '(') found = [.. found.Select(entry => entry.Insert.EndsWith("()", StringComparison.Ordinal) ? entry with { Insert = entry.Insert[..^2], CaretBack = 0 } : entry)];
        return new(place.Start, end - place.Start, found);
    }

    // 0: the word starts so; 2: the part behind its dot does; 4: it is somewhere in it; 9: no. Only what can be written counts, so that everybody sees why a word is there.
    private static int Rank(CompletionEntry entry, string typed)
    {
        if (typed.Length == 0) return 0;
        if (entry.Label.StartsWith(typed, StringComparison.Ordinal)) return 0;
        if (entry.Label.StartsWith(typed, StringComparison.OrdinalIgnoreCase)) return 1;
        var last = entry.Label[(entry.Label.LastIndexOf('.') + 1)..];
        if (last.StartsWith(typed, StringComparison.OrdinalIgnoreCase)) return 2;
        return entry.Label.Contains(typed, StringComparison.OrdinalIgnoreCase) ? 4 : 9;
    }

    private IEnumerable<CompletionEntry> Names(string? wanted) => _names.Where(item => Output(item.Definition) is not null || item.Definition.Parameters.Any(CanBeRead))
        .Select(item => new CompletionEntry(Words.Name(item.Name), Words.Name(item.Name), Type(Output(item.Definition)), LocalizationService.Shared.Get("Formula.Completion.Card", Title(item.Definition)), LocalizationService.Shared.Get("Formula.Completion.Node", Title(item.Definition)),
            Output(item.Definition) is { } type && Fits(type, wanted, false)));

    private static bool CanBeRead(NodeParameterDefinition parameter) => !parameter.Hidden && ParameterReads.Constant(parameter.Type) is not null;

    // Behind "name.": its outputs, the numbers on its card, and the parts of a vector.
    private List<CompletionEntry> Pins(string owner)
    {
        var entries = new List<CompletionEntry>();
        if (_names.FirstOrDefault(item => item.Name == owner) is not { Name: not null } found) return entries;
        foreach (var port in found.Definition.OutputPorts ?? [])
            if ((port.Category ?? found.Definition.PortCategory) != GraphPortCategory.Signal)
                entries.Add(new(found.Pins.OutputText(port.Id), found.Pins.OutputText(port.Id), Type(port.PortType ?? found.Definition.PortType), port.Name, port.ToolTip, Fits(port.PortType ?? found.Definition.PortType, _wanted, false)));
        if (_picture)
            foreach (var (part, name) in CodePictures.PartsOf(Output(found.Definition)))
                if (entries.All(entry => entry.Label != part)) entries.Add(new(part, part, Type("Float"), LocalizationService.Shared.Get("Code.Completion.Part", name), LocalizationService.Shared.Get("Code.Completion.Part", name), Fits("Float", _wanted, false)));
        foreach (var parameter in found.Definition.Parameters.Where(item => CanBeRead(item) && (!_picture || item.Type is "float" or "int")))
        {
            var name = found.Pins.ReadText(parameter.Id);
            if (entries.Any(entry => entry.Label == name)) continue;
            var label = LocalizationService.Shared.GetOrDefault(parameter.DisplayNameKey, parameter.Name);
            entries.Add(new(name, name, Type(ParameterReads.Constant(parameter.Type)!.PortType), label, LocalizationService.Shared.Get("Formula.Completion.Value", label, Title(found.Definition)),
                Fits(ParameterReads.Constant(parameter.Type)!.PortType, _wanted, false)));
        }
        return entries;
    }

    // The attributes that somebody made, and the variables, are read by a call that nobody wants to type.
    private IEnumerable<CompletionEntry> Attributes(string? wanted)
    {
        CompletionEntry? Read(string kind, string parameter, string name, string type, string about) =>
            _can(new(kind)) && EffectCalls.Name(new(kind)) is { } call
                ? new(name, $"{call}({parameter}: {Words.Text(name)}{(type == "Float" ? "" : ", type: " + Words.Text(type))})", Type(type), about, LocalizationService.Shared.Get("Formula.Completion.Attribute", name), Fits(type, wanted, false)) : null;
        foreach (var attribute in _graph.ParticleAttributes())
            if (Read(ParticleAttributeSchema.ReadKind, ParticleAttributeSchema.Attribute, attribute.Name, attribute.Type, LocalizationService.Shared.Get("Formula.Completion.AttributeOf")) is { } entry) yield return entry;
        foreach (var name in _graph.VariableNames())
            if (Read("ReadVariable", VariableSchema.Name, name, _graph.VariableTypeOf(name), LocalizationService.Shared.Get("Formula.Completion.Variable")) is { } entry) yield return entry;
    }

    private IEnumerable<CompletionEntry> Calls(string? wanted) => _calls.Select(item =>
    {
        var alone = (_picture ? CodePictures.Alone(CodePictures.Resolve(item.Call)) : ExpressionNodes.Alone(item.Call)) is not null;
        return new CompletionEntry(item.Call, alone ? item.Call : item.Call + "()", IsAnyType(item.Definition) ? "" : Type(Output(item.Definition)), Short(item.Definition), Help(item.Definition),
            Fits(Output(item.Definition), wanted, IsAnyType(item.Definition)), alone ? 0 : 1);
    });

    // The names of the other arguments, which may stand before their value.
    private static IEnumerable<CompletionEntry> Arguments(CaretPlace place)
    {
        if (place.Call is not { } call || place.HasName || call.InputPorts is null && call.Parameters.Count == 0) yield break;
        foreach (var argument in ArgumentsOf(call).Skip(place.Argument))
            yield return new(argument.Name + ":", argument.Name + ": ", argument.Type, LocalizationService.Shared.Get("Formula.Completion.Argument"), argument.Default is { } value ? LocalizationService.Shared.Get("Formula.Completion.Default", value) : "", Fits: false);
    }

    public CallHint? Hint(string text, int caret)
    {
        if (Place(text, Math.Clamp(caret, 0, text.Length)) is not { Call: { } call } place) return null;
        var arguments = ArgumentsOf(call);
        if (arguments.Count == 0) return null;
        var current = place.ArgumentName is { } name ? arguments.ToList().FindIndex(item => item.Name == NodePins.Of(call, null, static _ => null).Today(name)) : place.Argument;
        return new(Said(call) ?? call.Name, Help(call), arguments, current < arguments.Count ? current : -1);
    }

    private static IReadOnlyList<CallArgument> ArgumentsOf(GraphNodeDefinition definition)
    {
        var pins = NodePins.Of(definition, null, static _ => null);
        string? Default(string? id) => definition.Parameters.FirstOrDefault(item => item.Id == id && !item.Hidden) is { } parameter ? Say(parameter.DefaultValue) : null;
        var inputs = (definition.InputPorts ?? []).Where(port => !port.Hidden && (port.Category ?? definition.PortCategory) != GraphPortCategory.Signal).ToList();
        var any = IsAnyType(definition);
        // Those that need no name stand in the order in which they are written.
        var order = Enumerable.Range(0, inputs.Count).Select(index => pins.Input(pins.Positional(index) ?? "")).ToList();
        return
        [
            .. inputs.OrderBy(port => order.IndexOf(port.Id) is var at && at < 0 ? int.MaxValue : at).Select(port => new CallArgument(pins.InputText(port.Id), any && port.PortType is null or "Float" ? "" : Type(port.PortType ?? definition.PortType), Default(port.Id))),
            .. definition.Parameters.Where(item => !item.Hidden && inputs.All(port => port.Id != item.Id)).Select(item => new CallArgument(Words.Pin(item.Id), "", Say(item.DefaultValue)))
        ];
    }

    private static string? Say(JsonElement value) => value.ValueKind switch
    {
        JsonValueKind.Number => Say(value.GetDouble()),
        JsonValueKind.True => "true", JsonValueKind.False => "false",
        JsonValueKind.String => value.GetString() is { Length: > 0 and < 16 } text ? text : null,
        JsonValueKind.Array when value.GetArrayLength() <= 4 && value.EnumerateArray().All(item => item.ValueKind == JsonValueKind.Number) =>
            "(" + string.Join(", ", value.EnumerateArray().Select(item => Say(item.GetDouble()))) + ")",
        _ => null
    };

    // As somebody would type it: 1 and 0.5, not 1.00 and 0.500.
    private static string Say(double value) => value != 0 && Math.Abs(value) < .0001 ? value.ToString("G3", CultureInfo.InvariantCulture) : value.ToString("0.####", CultureInfo.InvariantCulture);

    private static string Type(string? port) => port is null ? "" : GraphNodeDefinition.DisplayPortType(port);
    private static string Title(GraphNodeDefinition definition) => LocalizationService.Shared.GetNodeLabel(
        GraphPolymorphism.TryFamily(definition.Kind, out var family) && family.DisplayNameKey is { } key ? key : definition.DisplayNameKey, definition.Name);
    private static string Help(GraphNodeDefinition definition) => LocalizationService.Shared.GetOrDefault(definition.DescriptionKey, "");

    /// <summary>What a function does in a few words: the first sentence of the help of its node, or the text that its help has for this (".Short") where that sentence
    /// is long. The name of the node where there is no help.</summary>
    internal static string Short(GraphNodeDefinition definition)
    {
        if (definition.DescriptionKey is { } key && LocalizationService.Shared.GetOrDefault(key + ".Short", "") is { Length: > 0 } brief) return brief;
        var help = Help(definition);
        var depth = 0;
        for (var at = 0; at < help.Length; at++)
        {
            if (help[at] is '(' or '（') depth++;
            else if (help[at] is ')' or '）') depth--;
            else if (help[at] is '\n' || depth == 0 && (help[at] is '。' || help[at] is '.' && (at + 1 == help.Length || help[at + 1] is ' ' or '\n'))) return help[..at];
        }
        return help.Length > 0 ? help : Title(definition);
    }

    /// <summary>The nearest word to one that nobody knows, for its mistake; null when none is near.</summary>
    public string? Near(string word)
    {
        var most = Math.Max(1, word.Length / 3);
        return _names.Select(item => item.Name).Concat(_calls.Select(item => item.Call)).Select(name => (Name: name, Steps: Steps(word, name, most)))
            .Where(item => item.Steps <= most).OrderBy(item => item.Steps).ThenBy(item => item.Name.Length).Select(item => Words.Name(item.Name)).FirstOrDefault();
    }

    // Letters to change, add, take away or swap with the next one, up to a most.
    private static int Steps(string left, string right, int most)
    {
        if (Math.Abs(left.Length - right.Length) > most) return int.MaxValue;
        var rows = new int[left.Length + 1, right.Length + 1];
        for (var i = 0; i <= left.Length; i++)
            for (var j = 0; j <= right.Length; j++)
            {
                if (i == 0 || j == 0) { rows[i, j] = i + j; continue; }
                var same = char.ToLowerInvariant(left[i - 1]) == char.ToLowerInvariant(right[j - 1]);
                rows[i, j] = Math.Min(Math.Min(rows[i - 1, j], rows[i, j - 1]) + 1, rows[i - 1, j - 1] + (same ? 0 : 1));
                if (i > 1 && j > 1 && left[i - 1] == right[j - 2] && left[i - 2] == right[j - 1]) rows[i, j] = Math.Min(rows[i, j], rows[i - 2, j - 2] + 1);
            }
        return rows[left.Length, right.Length];
    }

    // ---- Where the caret is

    /// <param name="Owner">The name before the dot.</param>
    /// <param name="Call">The call whose brackets the caret is in.</param>
    private sealed record CaretPlace(int Start, bool Quoted, string? Owner, GraphNodeDefinition? Call, int Argument, string? ArgumentName, bool HasName, string? Type, bool InNumber);

    // A formula that is being typed is no good formula yet, so its letters are read and not its meaning. Null inside a text.
    private CaretPlace? Place(string text, int caret)
    {
        var open = new Stack<(string Call, int Argument, string? Name)>();
        var (call, argument, name) = ("", 0, (string?)null);
        var word = ""; // the last whole word with its dots
        var start = caret;
        var (quoted, inNumber) = (false, false);
        for (var at = 0; at < caret;)
        {
            var c = text[at];
            if (c is '\'' or '`')
            {
                var end = at + 1;
                while (end < caret && text[end] != c) end += text[end] == '\\' ? 2 : 1;
                if (end >= caret)
                {
                    if (c == '\'') return null;
                    (start, quoted) = (at, true);
                    break;
                }
                word = word.EndsWith('.') ? word + text[at..(end + 1)] : text[at..(end + 1)];
                at = end + 1;
                if (at == caret) start = caret - word.Length + word.LastIndexOf('.') + 1;
            }
            else if (Words.IsStart(c))
            {
                var end = at;
                while (end < caret && Words.IsPart(text[end])) end++;
                if (end == caret) { start = at; if (!word.EndsWith('.')) word = ""; break; }
                word = word.EndsWith('.') ? word + text[at..end] : text[at..end];
                at = end;
            }
            else if (char.IsAsciiDigit(c))
            {
                var end = at;
                while (end < caret && (char.IsAsciiLetterOrDigit(text[end]) || text[end] == '.')) end++;
                inNumber = end == caret;
                (word, at) = ("", end);
            }
            else
            {
                switch (c)
                {
                    case '.': word = word.Length > 0 ? word + "." : ""; break;
                    case '(': open.Push((call, argument, name)); (call, argument, name, word) = (word, 0, null, ""); break;
                    case ')': (call, argument, name) = open.TryPop(out var outer) ? outer : ("", 0, null); word = ")"; break;
                    case ',': (argument, name, word) = (argument + 1, null, ""); break;
                    case ':': (name, word) = (word, ""); break;
                    case ' ': break;
                    default: word = ""; break;
                }
                at++;
            }
        }
        // particle.age is a call with a dot in its name, and noise1.frequency a value of a node.
        string? owner = null;
        if (word.EndsWith('.') && word.Length > 1)
        {
            var before = Words.Raw(word[..^1]) ?? "";
            if (_names.Any(item => item.Name == before)) owner = before;
            else if (_calls.Any(item => item.Call.StartsWith(word, StringComparison.Ordinal))) start -= word.Length;
            else return null;
        }
        var definition = call.Length > 0 ? Called(call) : null;
        return new(start, quoted, owner, definition, argument, name, name is not null, definition is null ? open.Count > 0 && call.Length == 0 || open.Count == 0 ? _wanted : null : Wanted(definition, argument, name), inNumber);
    }

    // The type of an argument; any one for a calculation that takes them all.
    private static string? Wanted(GraphNodeDefinition definition, int argument, string? name)
    {
        if (IsAnyType(definition)) return null;
        var pins = NodePins.Of(definition, null, static _ => null);
        var port = pins.Input(name ?? pins.Positional(argument) ?? "");
        return definition.GetInputPortType(port);
    }
}
