using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Panels;

// #289: the effect's game tags (root only; docs/design/instance-tags-and-time.md). Free text, separate from effect tags.
public sealed partial class NodePropertiesPaneViewModel
{
    public string RootGameTags
    {
        get => GameTags.Format(_graph.GameTags);
        set
        {
            if (!CanEditRootWarmup) return;
            try
            {
                _graph.SetRootGameTags(GameTags.Parse(value));
            }
            catch (ArgumentException)
            {
                _graph.ReportStatus(LocalizationService.Shared.Get("GameTags.Invalid"));
            }
            RaiseGameTagsChanged();
        }
    }

    private void RaiseGameTagsChanged() => OnPropertyChanged(nameof(RootGameTags));
}
