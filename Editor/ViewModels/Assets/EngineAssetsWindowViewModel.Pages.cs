using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Assets;

// #221: the engine sends its catalog in pages. The list is one long list, as in a file explorer: the next page comes
// when its end is on screen. An order by a column needs all assets, so it asks for the pages up to OrderedLimit at once.
public sealed partial class EngineAssetsWindowViewModel
{
    private const int PageSize = 64;
    // An engine looks through its whole project for each page. Ordering more than this would keep it busy for minutes.
    internal const int OrderedLimit = 5000;

    private CancellationTokenSource? _more;
    private List<EngineAsset> _arrived = [];
    private (string Query, string AssetClass, string Folder) _pagesSearch;
    private int _nextOffset;
    private Guid? _pagesPeer;

    /// <summary>#221: the form, size and order of the list.</summary>
    public ResourceListViewModel List { get; } = new("Content", ResourceListViewModel.UsualDetails);
    public Task MoreTask { get; private set; } = Task.CompletedTask;

    public string ListedText => Total == 0 ? "" : LocalizationService.Shared.Get(
        List.SortColumn is not null && _nextOffset < Total && _nextOffset >= OrderedLimit ? "Resources.ListedOrdered" : "Resources.Listed",
        _arrived.Count, Total);

    private void StartPages(EngineAssetPage page, Guid peer, (string, string, string) search)
    {
        ForgetPages();
        _pagesPeer = peer;
        _pagesSearch = search;
        _nextOffset = page.Offset + page.Assets.Count;
        _arrived = [.. page.Assets];
        ShowArrived();
    }

    private void ForgetPages()
    {
        _more?.Cancel();
        _more = null;
        _pagesPeer = null;
        _arrived = [];
        _nextOffset = 0;
    }

    private void RememberDetails(EngineAsset asset, EngineAsset details)
    {
        var index = _arrived.IndexOf(asset);
        if (index >= 0) _arrived[index] = details;
    }

    /// <summary>The end of the list is on screen: gets the next page, if there is one.</summary>
    public void LoadMore()
    {
        if (_disposed || _more is not null || _pagesPeer is not { } peer || _nextOffset >= Total) return;
        MoreTask = LoadMoreAsync(peer);
    }

    private async Task LoadMoreAsync(Guid peer)
    {
        using var request = new CancellationTokenSource();
        _more = request;
        var (query, assetClass, folder) = _pagesSearch;
        try
        {
            do
            {
                var page = await _main.PreviewAssets.CatalogAsync(query, assetClass, _nextOffset, PageSize, peer, request.Token, folder);
                if (_disposed || request.IsCancellationRequested) return;
                // The project may have changed between two pages: nothing is listed twice.
                var known = _arrived.Select(asset => asset.Path).ToHashSet(StringComparer.Ordinal);
                var fresh = page.Assets.Where(asset => known.Add(asset.Path)).ToArray();
                _arrived.AddRange(fresh);
                Total = page.Total;
                _nextOffset = page.Assets.Count == 0 ? page.Total : page.Offset + page.Assets.Count;
                if (List.SortColumn is null)
                    foreach (var asset in fresh)
                    {
                        Assets.Add(asset);
                        VirtualRootEntries.Add(RootEntry(asset, peer));
                    }
                OnPropertyChanged(nameof(ListedText));
            }
            while (List.SortColumn is not null && _nextOffset < Math.Min(Total, OrderedLimit));
            if (List.SortColumn is not null) ShowArrived();
        }
        catch (OperationCanceledException) { } // a new search, or the window closed
        catch (Exception error) when (error is InvalidOperationException or ArgumentException or IOException or
                                          InvalidDataException or TimeoutException)
        { if (!_disposed && !request.IsCancellationRequested) Status = LocalizationService.Shared.Get("Asset.RequestFailed", error.Message); }
        finally { if (ReferenceEquals(_more, request)) _more = null; }
    }

    private void OnSortChanged(object? sender, EventArgs e)
    {
        ShowArrived();
        LoadMore();
    }

    // The same assets in the order of the list; the chosen one stays chosen.
    private void ShowArrived()
    {
        _updatingAssetSelection = true;
        try { Assets.ReplaceAll(List.Sorted(_arrived)); }
        finally { _updatingAssetSelection = false; }
        RefreshVirtualRoot();
        OnPropertyChanged(nameof(ListedText));
        OnPropertyChanged(nameof(SelectedAsset));
    }
}
