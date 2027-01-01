using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Services.Language;

/// <summary>#612: the words of the text of a Code node. Behind the "=" of a line they are those of a formula (<see cref="FormulaCompletion"/>), with the names of the other lines; behind "input" the types.</summary>
internal sealed class CodeCompletion(GraphWorkspaceViewModel graph, Func<GraphSnapshot?> level) : ICompletionSource
{
    private (GraphSnapshot Level, string? Line, FormulaCompletion Words)? _known;

    public CompletionOffer? Offer(string text, int caret, bool asked)
    {
        var (start, line) = LineAt(text, caret);
        var at = caret - start;
        if (at > CodePins.CommentAt(line)) return null;
        var head = line[..at];
        var (own, inside) = CodeTurns.At(text, start + at);
        var begin = Begin(head, inside || own.Number <= text.AsSpan(0, start).Count('\n'));
        if (begin < 0) return Head(start, line, head, asked);
        if (!inside && head[..begin].Contains(':')) return null; // the value of an input is no calculation
        var offer = Words(own.Text).Offer(line[begin..], at - begin, asked);
        offer = offer is null ? null : offer with { Start = offer.Start + start + begin };
        var from = at;
        while (from > begin && Converter.Language.Words.IsPart(line[from - 1])) from--;
        offer = WithTurns(offer, own, inside, line, begin, from, at, start, asked);
        if (graph.IsPictureGraph) return offer; // it has no conditions
        // Behind a value "and" and "or" go on; before one stands "not".
        if (from == at || from > 0 && line[from - 1] is '.' or '`') return offer;
        var before = line[..from].TrimEnd();
        var behindValue = before.Length > 0 && (Converter.Language.Words.IsPart(before[^1]) || before[^1] is ')' or '`' or '}') && !(before.EndsWith(" and", StringComparison.Ordinal) || before.EndsWith(" or", StringComparison.Ordinal) || before.EndsWith(" not", StringComparison.Ordinal));
        var texts = LocalizationService.Shared;
        var signs = (behindValue ? new[] { "and", "or" } : ["not"]).Where(word => word.StartsWith(line[from..at], StringComparison.Ordinal) && word.Length > at - from)
            .Select(word => new CompletionEntry(word, word + " ", "", texts.Get("Code.Completion." + word), "")).ToArray();
        if (behindValue) return signs.Length == 0 ? null : new(start + from, at - from, signs);
        return signs.Length == 0 ? offer : offer is null ? new(start + from, at - from, signs) : offer with { Entries = [.. signs, .. offer.Entries] };
    }

    public CallHint? Hint(string text, int caret)
    {
        var (start, line) = LineAt(text, caret);
        var at = caret - start;
        if (at > CodePins.CommentAt(line)) return null;
        var (own, inside) = CodeTurns.At(text, start + at);
        var begin = Begin(line[..at], inside || own.Number <= text.AsSpan(0, start).Count('\n'));
        return begin < 0 || !inside && line[..begin].Contains(':') ? null : Words(own.Text).Hint(line[begin..], at - begin);
    }

    // Where the calculation begins that the end of this text stands in; -1 in front of the "=" of a line.
    private static int Begin(string head, bool inTurns)
    {
        var equals = head.IndexOf('=', StringComparison.Ordinal);
        var bracket = head.LastIndexOfAny(['{', '}', ';']);
        if (bracket < 0 && !inTurns) return equals < 0 ? -1 : equals + 1;
        // Between curly brackets a line may have a name or none.
        for (var at = bracket + 1; at < head.Length; at++)
            if (head[at] == '=') return at + 1 < head.Length && head[at + 1] == '=' || at > 0 && head[at - 1] is '<' or '>' or '!' ? bracket + 1 : at + 1;
        return bracket + 1;
    }

    // What counts only between curly brackets, and the four words that they follow.
    private static CompletionOffer? WithTurns(CompletionOffer? offer, CodeTurns.Line own, bool inside, string line, int begin, int from, int at, int start, bool asked)
    {
        var typed = line[from..at];
        if (typed.Length == 0 && !asked || from > 0 && line[from - 1] is '.' or '`') return offer;
        var before = line[begin..from].TrimEnd();
        if (before.Length > 0 && (Converter.Language.Words.IsPart(before[^1]) || before[^1] is ')' or '`' or '}')) return offer; // a value stands there
        var texts = LocalizationService.Shared;
        var found = new List<CompletionEntry>();
        if (inside)
        {
            var itself = begin > 0 && line[begin - 1] == '=' ? line[(line[..(begin - 1)].LastIndexOfAny(['{', '}', ';']) + 1)..(begin - 1)].Trim() : null;
            foreach (var name in CodeTurns.Names(own).Distinct().Select(name => Converter.Language.Words.Name(name)).Where(name => name != itself)) found.Add(new(name, name, "", texts.Get("Code.Completion.Inside"), ""));
            found.Add(new(CodeTurns.Index, CodeTurns.Index, "", texts.Get("Code.Completion.Index"), ""));
        }
        else
        {
            var margin = new string(' ', line.Length - line.TrimStart().Length);
            foreach (var word in CodeTurns.Words) found.Add(new($"{word} 8 {{ … }}", $"{word} 8 {{\n{margin}    \n{margin}}}", "", texts.Get("Code.Completion." + word), "", CaretBack: margin.Length + 2));
        }
        found.RemoveAll(entry => !entry.Label.StartsWith(typed, StringComparison.OrdinalIgnoreCase) || entry.Label == typed);
        if (found.Count == 0) return offer;
        if (offer is null) return new(start + from, at - from, found);
        // The names in the brackets first; the words behind what begins with the same letters.
        var place = inside ? 0 : typed.Length == 0 ? offer.Entries.Count : offer.Entries.TakeWhile(entry => entry.Label.StartsWith(typed, StringComparison.OrdinalIgnoreCase)).Count();
        return offer with { Entries = [.. offer.Entries.Take(place), .. found, .. offer.Entries.Skip(place)] };
    }

    private static (int Start, string Line) LineAt(string text, int caret)
    {
        caret = Math.Clamp(caret, 0, text.Length);
        var start = caret == 0 ? 0 : text.LastIndexOf('\n', caret - 1) + 1;
        var end = text.IndexOf('\n', caret);
        return (start, text[start..(end < 0 ? text.Length : end)].TrimEnd('\r'));
    }

    private static CompletionOffer? Head(int start, string line, string head, bool asked)
    {
        var from = head.Length;
        while (from > 0 && Converter.Language.Words.IsPart(head[from - 1])) from--;
        var end = head.Length;
        while (end < line.Length && Converter.Language.Words.IsPart(line[end])) end++;
        var typed = head[from..];
        var before = head[..from].TrimEnd();
        var text = LocalizationService.Shared;
        IEnumerable<CompletionEntry> entries = before.EndsWith("input", StringComparison.Ordinal) && before.Contains(':')
            ? CodePins.Types.Select(type => new CompletionEntry(type, type, "", text.Get("Code.Completion.Type"), ""))
            : before.EndsWith(':') ? [new("input", "input ", "", text.Get("Code.Completion.Input"), "")]
            : before.Length == 0 ? [new("output", "output ", "", text.Get("Code.Completion.Output"), "")] : [];
        if (typed.Length == 0 && !asked && !before.EndsWith("input", StringComparison.Ordinal)) return null;
        var found = entries.Where(entry => entry.Label.StartsWith(typed, StringComparison.OrdinalIgnoreCase) && entry.Label != typed).ToArray();
        return found.Length == 0 ? null : new(start + from, end - from, found);
    }

    private FormulaCompletion Words(string line)
    {
        var name = EffectReader.Guess(line);
        if (level() is not { } now) return new(graph, [], null);
        if (_known is { } known && ReferenceEquals(known.Level, now) && known.Line == name) return known.Words;
        // What needs this line cannot be read by it.
        var later = now.Nodes.FirstOrDefault(node => node.Name == name) is { } own ? ExpressionNodes.ReachableDownstream(own.Id, now.Connections) : [];
        var resolved = GraphPolymorphism.Resolve(now);
        var words = new FormulaCompletion(graph, [.. now.Nodes.Where(node => node.ExpressionOwner is null && !node.Name.Contains('#') && !EffectReader.IsClosed(node.Kind) && !GroupBoundarySchema.IsOutput(node.Kind) && !later.Contains(node.Id))
            .Select(node => (node.Name, node, resolved[node.Id], NodePins.Of(resolved[node.Id], null, static _ => null)))], null);
        _known = (now, name, words);
        return words;
    }
}
