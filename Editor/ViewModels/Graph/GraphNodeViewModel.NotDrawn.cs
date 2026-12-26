using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphNodeViewModel
{
    /// <summary>#391: what the project's checked renderers do with this node; null when there is nothing to say.</summary>
    public NotDrawnState? NotDrawn
    {
        get => _notDrawn;
        internal set
        {
            var (grey, marked, sentence) = (IsNotDrawn, HasNotDrawnMark, OnGpuText);
            if (!SetProperty(ref _notDrawn, value)) return;
            if (grey != IsNotDrawn) OnPropertyChanged(nameof(IsNotDrawn));
            if (marked != HasNotDrawnMark) OnPropertyChanged(nameof(HasNotDrawnMark));
            if (sentence != OnGpuText)
            {
                OnPropertyChanged(nameof(OnGpuText));
                OnPropertyChanged(nameof(HasOnGpuText));
            }
            RaiseNotDrawnText();
        }
    }
    private NotDrawnState? _notDrawn;

    /// <summary>The card is grey: a checked renderer does not draw this node, or a node inside it.</summary>
    public bool IsNotDrawn => _notDrawn is { IsGrey: true };
    public bool HasNotDrawnMark => _notDrawn is { IsNotDrawn: true };
    /// <summary>#562: the sentence on a card with nodes inside that do not run on the GPU.</summary>
    public string OnGpuText => _notDrawn?.OnGpu is { Inside.Count: > 0 } state ? state.Sentence : string.Empty;
    public bool HasOnGpuText => OnGpuText.Length > 0;
    public string NotDrawnText => _notDrawn?.Text ?? string.Empty;
    public string RendererNotes => _notDrawn?.Notes ?? string.Empty;
    public bool HasRendererNotes => _notDrawn?.Own is { Notes.Count: > 0 };

    /// <summary>The card is half transparent: drawn at none of the quality levels checked in the Outliner.</summary>
    public bool IsFaded { get => _isFaded; internal set => SetProperty(ref _isFaded, value); }
    private bool _isFaded;

    /// <summary>Drawn at no quality level at all, whatever is checked in the Outliner; the tooltip and the Inspector say so.</summary>
    public bool IsNeverDrawn
    {
        get => _isNeverDrawn;
        internal set
        {
            if (SetProperty(ref _isNeverDrawn, value)) RaiseNotDrawnText();
        }
    }
    private bool _isNeverDrawn;
    public string NeverDrawnText => _isNeverDrawn ? LocalizationService.Shared.Get("QualityView.OffEverywhere") : string.Empty;

    private void RaiseNotDrawnText()
    {
        OnPropertyChanged(nameof(NeverDrawnText));
        OnPropertyChanged(nameof(NotDrawnText));
        OnPropertyChanged(nameof(RendererNotes));
        OnPropertyChanged(nameof(HasRendererNotes));
        OnPropertyChanged(nameof(DiagnosticToolTip));
        OnPropertyChanged(nameof(HeaderHelp));
        OnPropertyChanged(nameof(HeaderHelpToolTip));
    }

    /// <summary>A click on the mark: the next node inside that is not drawn.</summary>
    internal void OpenNextNotDrawn() => _workspace.OpenNextNotDrawn(this);
}
