using System.ComponentModel;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>A page that shows a graph in its own way instead of on the canvas: the root, the layers, the fields of an effect, Draw Stack, Quality
/// and LOD. It follows the graph while it is in a window, and is drawn again once for all that changed in one go: an edit of the graph, a name
/// of <see cref="Follows"/>, another theme, another language (a hidden page waits with that until it is shown).</summary>
public abstract class GraphOverview : UserControl
{
    private bool _refreshQueued, _needsLanguageRefresh;
    private protected GraphWorkspaceViewModel? _graph;

    protected GraphOverview()
    {
        ActualThemeVariantChanged += (_, _) => QueueRefresh();
        AttachedToVisualTree += (_, _) => { IsAttached = true; Observe(); Refresh(); };
        DetachedFromVisualTree += (_, _) => { IsAttached = false; Observe(); };
    }

    private protected bool IsAttached { get; private set; }

    /// <summary>Makes the page again from <see cref="_graph"/>, or empties it.</summary>
    internal abstract void Refresh();

    /// <summary>Whether the page shows this property of the graph.</summary>
    private protected abstract bool Follows(string? property);

    /// <summary>An edit that the page itself is making: it is not drawn again under the hands of the author.</summary>
    private protected virtual bool IsEditing => false;

    /// <summary>What a page follows besides.</summary>
    private protected virtual void Follow(GraphWorkspaceViewModel graph) { }
    private protected virtual void Leave(GraphWorkspaceViewModel graph) { }

    protected override void OnDataContextChanged(EventArgs e)
    {
        base.OnDataContextChanged(e);
        Observe();
        Refresh();
    }

    private void Observe()
    {
        if (_graph is { } left)
        {
            left.PropertyChanged -= OnGraphChanged;
            left.History.StateChanged -= OnHistoryChanged;
            LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
            Leave(left);
        }
        _graph = IsAttached ? DataContext as GraphWorkspaceViewModel : null;
        if (_graph is not { } graph) return;
        graph.PropertyChanged += OnGraphChanged;
        graph.History.StateChanged += OnHistoryChanged;
        LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
        Follow(graph);
    }

    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (Follows(e.PropertyName)) QueueRefresh();
    }

    private void OnHistoryChanged(object? sender, EventArgs e)
    {
        if (!IsEditing) QueueRefresh();
    }

    private void OnLanguageChanged(object? sender, EventArgs e)
    {
        if (IsVisible) QueueRefresh();
        else _needsLanguageRefresh = true;
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property != IsVisibleProperty || !IsVisible || !_needsLanguageRefresh) return;
        _needsLanguageRefresh = false;
        QueueRefresh();
    }

    private protected void QueueRefresh()
    {
        if (_refreshQueued) return;
        _refreshQueued = true;
        Dispatcher.UIThread.Post(() => { _refreshQueued = false; Refresh(); }, DispatcherPriority.Background);
    }
}
