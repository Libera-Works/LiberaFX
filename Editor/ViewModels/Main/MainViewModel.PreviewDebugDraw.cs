using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Main;

public partial class MainViewModel
{
    private bool _includePreviewDebugDraw;
    // Session-local transport option, not project data or an export preference.
    public bool IncludePreviewDebugDraw
    {
        get => _includePreviewDebugDraw;
        set => SetProperty(ref _includePreviewDebugDraw, value);
    }

    // #510: the lines over the effect (docs/design/preview-lines.md). Off at every start and not saved, as the switch above.
    private bool _showParticleSpeed, _showCollisionShapes;
    private string _undrawnShapes = "";
    public bool ShowParticleSpeed { get => _showParticleSpeed; set => SetProperty(ref _showParticleSpeed, value); }
    public bool ShowCollisionShapes { get => _showCollisionShapes; set => SetProperty(ref _showCollisionShapes, value); }
    public PreviewLines PreviewLines => (ShowParticleSpeed ? PreviewLines.Speed : 0) | (ShowCollisionShapes ? PreviewLines.Shapes : 0);

    /// <summary>The Collide cards without an outline, because each particle has a shape of its own; else empty.</summary>
    public string UndrawnShapes { get => _undrawnShapes; private set => SetProperty(ref _undrawnShapes, value); }

    internal void NameUndrawnShapes(GraphSnapshot graph) => UndrawnShapes = ShowCollisionShapes && PreviewLineCards.Undrawn(graph) is { Count: > 0 } names
        ? string.Format(LocalizationService.Shared.Get("PreviewLines.Undrawn"), string.Join(", ", names.Distinct())) : "";

    public PreviewVisibilityState PreviewVisibility { get; } = new();
}
