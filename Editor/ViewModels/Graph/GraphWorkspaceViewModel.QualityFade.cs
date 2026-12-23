using System.Collections.Frozen;
using Avalonia.Threading;

namespace LiberaFx.ViewModels.Graph;

// #391 (docs/design/target-renderers.md §15): what is drawn at none of the quality levels checked in the Outliner is half transparent. All are
// checked at first, so what is off at every level always is.
public sealed partial class GraphWorkspaceViewModel
{
    private QualityViewState? _qualityView;
    private bool _fadeScheduled;

    /// <summary>The window's checked quality levels.</summary>
    public QualityViewState? QualityView
    {
        get => _qualityView ?? (_document != this ? _document.QualityView : null);
        set => _qualityView = value;
    }

    /// <summary>The nodes of the whole effect that are half transparent. Views with cards of their own refresh when it changes.</summary>
    public IReadOnlySet<Guid> FadedNodes { get; private set; } = FrozenSet<Guid>.Empty;

    /// <summary>The nodes of the whole effect that are drawn at no quality level at all.</summary>
    public IReadOnlySet<Guid> NeverDrawnNodes { get; private set; } = FrozenSet<Guid>.Empty;

    /// <summary>After an edit or another graph on the canvas. The walk waits until that is complete, because a snapshot reads the canvas.</summary>
    private void ScheduleQualityFade()
    {
        MarkFaded();
        if (_document._fadeScheduled || QualityView is null) return;
        _document._fadeScheduled = true;
        Dispatcher.UIThread.Post(() =>
        {
            _document._fadeScheduled = false;
            RefreshQualityFade();
        }, DispatcherPriority.Background);
    }

    internal void RefreshQualityFade()
    {
        if (!ReferenceEquals(_document, this)) { _document.RefreshQualityFade(); return; }
        if (QualityView is not { } view) return;
        var root = CreateSnapshot();
        var never = QualityFade.Of(root, view.EveryLevel);
        ShowFaded(view.IsActive ? QualityFade.Of(root, view.Mask) : never, never);
        foreach (var weak in _inlineWorkspaces.Values)
            if (weak.TryGetTarget(out var workspace)) workspace.ShowFaded(FadedNodes, NeverDrawnNodes);
    }

    private void ShowFaded(IReadOnlySet<Guid> faded, IReadOnlySet<Guid> never)
    {
        var changed = !FadedNodes.SetEquals(faded);
        (FadedNodes, NeverDrawnNodes) = (changed ? faded : FadedNodes, never);
        MarkFaded();
        if (changed) OnPropertyChanged(nameof(FadedNodes));
    }

    private void MarkFaded()
    {
        foreach (var node in Nodes)
        {
            node.IsFaded = FadedNodes.Contains(node.Id);
            node.IsNeverDrawn = NeverDrawnNodes.Contains(node.Id);
        }
    }
}
