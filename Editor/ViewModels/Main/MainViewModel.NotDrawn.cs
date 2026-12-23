using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Main;

public partial class MainViewModel
{
    private IReadOnlyList<TargetRenderer> _shownRenderers = [];

    // #391: another choice of renderers makes other cards grey, in every open document.
    private void RefreshNotDrawn()
    {
        var renderers = TargetRenderers.Current;
        if (_shownRenderers.SequenceEqual(renderers)) return;
        _shownRenderers = renderers;
        foreach (var document in Documents) document.Workspace.RefreshTypeDiagnostics();
        if (ActiveDocument is not null && !ReferenceEquals(ActiveGraphProvider.Graph, ActiveDocument.Workspace))
            ActiveGraphProvider.Graph.RefreshTypeDiagnostics();
    }
}
