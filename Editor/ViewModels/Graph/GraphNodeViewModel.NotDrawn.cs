namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphNodeViewModel
{
    /// <summary>#391: what the project's checked renderers do with this node; null when there is nothing to say.</summary>
    public NotDrawnState? NotDrawn
    {
        get => _notDrawn;
        internal set
        {
            var grey = IsNotDrawn;
            if (!SetProperty(ref _notDrawn, value)) return;
            if (grey != IsNotDrawn) OnPropertyChanged(nameof(IsNotDrawn));
            RaiseNotDrawnText();
        }
    }
    private NotDrawnState? _notDrawn;

    /// <summary>The card is grey: a checked renderer does not draw this node, or a node inside it.</summary>
    public bool IsNotDrawn => _notDrawn is { IsNotDrawn: true };
    public string NotDrawnText => _notDrawn?.Text ?? string.Empty;
    public string RendererNotes => _notDrawn?.Notes ?? string.Empty;
    public bool HasRendererNotes => _notDrawn?.Own is { Notes.Count: > 0 };

    private void RaiseNotDrawnText()
    {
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
