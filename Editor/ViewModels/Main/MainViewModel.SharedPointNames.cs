using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Main;

// #218: the project's shared names and the open effects that read them.
public partial class MainViewModel
{
    private string? _shownSharedPointNames;

    // The list changed in Settings, by MCP, or in the file: the cards show its names.
    private void OnSharedPointNamesChanged(object? sender, EventArgs e)
    {
        var list = SharedPointNames.Serialize(SharedPointNames.Current);
        if (_shownSharedPointNames == list) return;
        _shownSharedPointNames = list;
        foreach (var document in Documents) document.Workspace.RefreshSharedPointNames();
        if (ActiveDocument is not null && !ReferenceEquals(ActiveGraphProvider.Graph, ActiveDocument.Workspace))
            ActiveGraphProvider.Graph.RefreshSharedPointNames();
    }
}
