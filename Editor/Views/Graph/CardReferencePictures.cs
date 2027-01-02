using System.Collections.Specialized;
using System.ComponentModel;
using Avalonia;
using Avalonia.Threading;
using LiberaFx.Services.CardPictures;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>
/// #363: gives the cards of the graph on the canvas the pictures of what they refer to. What that is follows every edit; drawn is only what
/// open rows in view show.
/// </summary>
internal sealed class CardReferencePictures(Func<Rect?> visibleArea)
{
    private GraphWorkspaceViewModel? _graph;
    private ReferencePictures? _pictures;
    private bool _queued, _showQueued;

    /// <summary>What draws, for the tests.</summary>
    internal ReferencePictures? Pictures => _pictures;

    /// <summary>Follows <paramref name="graph"/>; null stops and frees the pictures.</summary>
    public void Attach(GraphWorkspaceViewModel? graph)
    {
        if (ReferenceEquals(_graph, graph)) return;
        if (_graph is { } previous)
        {
            previous.History.StateChanged -= Edited;
            previous.Nodes.CollectionChanged -= NodesChanged;
            NodePictureSettingsService.Shared.PropertyChanged -= SettingChanged;
            LocalizationService.Shared.LanguageChanged -= LanguageChanged;
            _pictures!.Dispose();
            _pictures = null;
        }
        _graph = graph;
        if (graph is null) return;
        graph.History.StateChanged += Edited;
        graph.Nodes.CollectionChanged += NodesChanged;
        NodePictureSettingsService.Shared.PropertyChanged += SettingChanged;
        LocalizationService.Shared.LanguageChanged += LanguageChanged;
        _pictures = new();
        _pictures.Changed += Show;
        Find();
    }

    private void Edited(object? sender, EventArgs e) => QueueFind();
    private void NodesChanged(object? sender, NotifyCollectionChangedEventArgs e) => QueueFind();
    private void LanguageChanged(object? sender, EventArgs e) => QueueShow();

    private void SettingChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName != NodePictureSettingsService.OpenPictures || _graph is not { } graph) return;
        foreach (var node in graph.Nodes) node.ReferencesFolded();
        QueueShow();
    }

    // Before the cards are measured, so that they come up in their full size.
    private void QueueFind()
    {
        if (_queued) return;
        _queued = true;
        Dispatcher.UIThread.Post(() => { _queued = false; Find(); }, DispatcherPriority.Normal);
    }

    /// <summary>After scrolling and zooming too.</summary>
    public void QueueShow()
    {
        if (_showQueued || _graph is null) return;
        _showQueued = true;
        Dispatcher.UIThread.Post(() => { _showQueued = false; Show(); }, DispatcherPriority.Background);
    }

    private void Find()
    {
        if (_graph is not { } graph) return;
        var found = graph.ReferencedByCards();
        foreach (var node in graph.Nodes)
        {
            var shown = found.GetValueOrDefault(node.Id) ?? [];
            if (shown.Count > 0 || node.References.Count > 0)
                node.SetReferences(shown, shown.Count > 0 && PictureRow.IsOpenAtFirst(node.ValuesOnly, shown));
        }
        QueueShow();
    }

    private void Show()
    {
        if (_graph is not { } graph || _pictures is not { } pictures || visibleArea() is not { } area) return;
        // The height of a card is not known here; a card that begins a little above the view may still reach into it.
        // A card whose own picture no engine has sent yet shows nothing, not even the button that unfolds it, so it asks although it is folded.
        var visible = graph.Nodes.Where(node => (node.ShowsReferences || node.References.Any(item => item.IsAwaited)) && node.DisplayX <= area.Right && node.DisplayX + node.RenderedWidth >= area.X &&
            node.DisplayY <= area.Bottom && node.DisplayY + Math.Max(node.RenderedHeight, 600) >= area.Y).SelectMany(node => node.References.Select(item => (Node: node, Item: item))).ToArray();
        pictures.Ask(visible.Select(card => card.Item.Resource));
        foreach (var (node, item) in visible)
            if (pictures.Get(item.Resource) is { } shown) node.ShowReference(item, shown.Picture, shown.Problem);
    }
}
