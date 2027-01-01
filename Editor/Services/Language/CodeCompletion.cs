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
        var equals = head.IndexOf('=', StringComparison.Ordinal);
        if (equals < 0) return Head(start, line, head, asked);
        if (head[..equals].Contains(':')) return null; // the value of an input is no calculation
        var offer = Words(line).Offer(line[(equals + 1)..], at - equals - 1, asked);
        offer = offer is null ? null : offer with { Start = offer.Start + start + equals + 1 };
        if (graph.IsPictureGraph) return offer; // it has no conditions
        // Behind a value "and" and "or" go on; before one stands "not".
        var from = at;
        while (from > equals + 1 && Converter.Language.Words.IsPart(line[from - 1])) from--;
        if (from == at || from > 0 && line[from - 1] is '.' or '`') return offer;
        var before = line[..from].TrimEnd();
        var behindValue = before.Length > 0 && (Converter.Language.Words.IsPart(before[^1]) || before[^1] is ')' or '`') && !(before.EndsWith(" and", StringComparison.Ordinal) || before.EndsWith(" or", StringComparison.Ordinal) || before.EndsWith(" not", StringComparison.Ordinal));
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
        return line.IndexOf('=', StringComparison.Ordinal) is var equals && equals < 0 || at <= equals || at > CodePins.CommentAt(line) || line[..equals].Contains(':') ? null
            : Words(line).Hint(line[(equals + 1)..], at - equals - 1);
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
