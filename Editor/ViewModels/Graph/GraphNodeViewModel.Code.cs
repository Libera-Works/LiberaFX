using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Language;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #612: how a Code node looks as a card: its first calculations, and what is wrong with its text.
public sealed partial class GraphNodeViewModel
{
    private const int CodeLinesShown = 3, CodeWidth = 300;

    public bool IsCode => ChildGraph?.Code is not null;

    /// <summary>The lines that calculate; the inputs are pins already, and what goes to an output stands at the end.</summary>
    internal IReadOnlyList<string> CodeLines => ChildGraph?.Code is not { } text ? []
        : [.. CodeText.Lines(text).Select(line => line.Trim()).Where(line => line.Length > 0 && !line.StartsWith("//", StringComparison.Ordinal) && CodePins.Of(line) is not [{ IsInput: true }])];

    internal (IReadOnlyList<string> First, string? More) CodeShown
    {
        get
        {
            var lines = CodeLines;
            var first = lines.Count <= CodeLinesShown + 1 ? lines : [.. lines.Take(CodeLinesShown)];
            return (first, lines.Count > first.Count ? LocalizationService.Shared.Get("Code.More", lines.Count - first.Count) : null);
        }
    }

    /// <summary>The first mistake of the text with its line; null for a good one.</summary>
    internal string? CodeMistake => ChildGraph is { Code: { } text } graph && graph.Nodes.Any(node => EffectReader.IsClosed(node.Kind)) && _workspace.CodePath(this) is { } path && _workspace.ReadCode(path) is { } read
        ? GraphWorkspaceViewModel.CodeProblem(read) : null;

    /// <summary>The card shows another text.</summary>
    internal event Action? CodeShownChanged;

    private void RaiseCode()
    {
        OnPropertyChanged(nameof(IsCode));
        OnPropertyChanged(nameof(HasInlineWorkspace));
        OnPropertyChanged(nameof(OriginalNodeName));
        CodeShownChanged?.Invoke();
    }
}
