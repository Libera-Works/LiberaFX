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
    private PreviewLines _previewLines;
    private string _undrawnLines = "";
    public PreviewLines PreviewLines { get => _previewLines; private set => SetProperty(ref _previewLines, value); }
    public bool ShowParticleSpeed { get => PreviewLines.HasFlag(PreviewLines.Speed); set => Show(PreviewLines.Speed, value); }
    public bool ShowParticleForces { get => PreviewLines.HasFlag(PreviewLines.Forces); set => Show(PreviewLines.Forces, value); }
    public bool ShowCollisionShapes { get => PreviewLines.HasFlag(PreviewLines.Shapes); set => Show(PreviewLines.Shapes, value); }
    public bool ShowConstraintLinks { get => PreviewLines.HasFlag(PreviewLines.Links); set => Show(PreviewLines.Links, value); }
    public bool ShowPointOrder { get => PreviewLines.HasFlag(PreviewLines.Order); set => Show(PreviewLines.Order, value); }

    private void Show(PreviewLines line, bool shown, [System.Runtime.CompilerServices.CallerMemberName] string name = "")
    {
        if (PreviewLines.HasFlag(line) == shown) return;
        PreviewLines ^= line;
        OnPropertyChanged(name);
    }

    /// <summary>What has no line though its switch is on, and why; else empty.</summary>
    public string UndrawnLines { get => _undrawnLines; private set => SetProperty(ref _undrawnLines, value); }

    internal void NameUndrawnLines(GraphSnapshot graph)
    {
        if (PreviewLines == PreviewLines.None) { UndrawnLines = ""; return; }
        var (shapes, topologies, forces) = PreviewLineCards.Undrawn(graph, PreviewLines);
        UndrawnLines = string.Join(Environment.NewLine, new[] { ("PreviewLines.Undrawn", shapes), ("PreviewLines.NoRoom", topologies), ("PreviewLines.NoForces", forces) }.Where(item => item.Item2.Count > 0)
            .Select(item => string.Format(LocalizationService.Shared.Get(item.Item1), string.Join(", ", item.Item2.Distinct()))));
    }

    public PreviewVisibilityState PreviewVisibility { get; } = new();
}
