using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Language;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #612: how a Code node looks as a card: its first calculations, and what is wrong with its text.
public sealed partial class GraphNodeViewModel
{

    public bool IsCode => ChildGraph?.Code is not null;

    internal (IReadOnlyList<string> First, string? More) CodeShown => ChildGraph?.Code is not { } text ? ([], null)
        : CodeText.OnCard(text) is var (first, more) && more > 0 ? (first, LocalizationService.Shared.Get("Code.More", more)) : (first, null);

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
