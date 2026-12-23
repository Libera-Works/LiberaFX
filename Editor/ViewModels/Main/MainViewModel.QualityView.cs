using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Main;

public partial class MainViewModel
{
    /// <summary>#391: the quality levels checked in the Outliner. Of this window and this session, like Solo and Mute: never saved.</summary>
    public QualityViewState QualityView { get; } = new();

    private void OnQualityViewChanged(object? sender, EventArgs e)
    {
        foreach (var document in Documents) document.Workspace.RefreshQualityFade();
        ActiveGraphProvider.Graph.RefreshQualityFade();
    }
}
