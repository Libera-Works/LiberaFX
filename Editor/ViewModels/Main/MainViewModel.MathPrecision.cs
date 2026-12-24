using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Main;

// #361: the project's choice for Sin, Pow and the like, and the open effects that follow it.
public partial class MainViewModel
{
    private string _shownMathPrecision = MathPrecision.Current;

    // Changed in Settings, by MCP, in the file, or with the project: the cards say it, and the preview plays it.
    private void OnMathPrecisionChanged(object? sender, EventArgs e)
    {
        if (_shownMathPrecision == MathPrecision.Current) return;
        _shownMathPrecision = MathPrecision.Current;
        foreach (var document in Documents) document.Workspace.RefreshMathPrecision();
        if (ActiveDocument is not null && !ReferenceEquals(ActiveGraphProvider.Graph, ActiveDocument.Workspace))
            ActiveGraphProvider.Graph.RefreshMathPrecision();
        ActiveDocument?.Workspace.RequestPreviewRefresh();
        ScheduleEffectLength(force: true, reset: false);
    }
}
