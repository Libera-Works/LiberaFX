using Avalonia.Media;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.CardPictures;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Graph;

/// <summary>
/// #363: the pictures of what the cards of one graph refer to. Every source is drawn once, however many cards show it, and again only
/// when it was edited. The work is away from the UI thread; what must be on it (drawing a mesh, making the image) is one
/// picture at a time, so that the editor answers in between. Nothing is saved: pictures can always be made again.
/// </summary>
internal sealed class ReferencePictures : IDisposable
{
    public const int PointsWidth = 96, PointsHeight = 64;
    /// <summary>So many pictures are kept for cards that are out of view.</summary>
    internal const int MaximumKept = 128;

    /// <summary>A picture, or why there is none; both empty for an asset that the engine sent no picture of, which shows its name and icon.</summary>
    public sealed record Shown(IImage? Picture, string Problem = "");

    private sealed class Entry
    {
        public ReferencedResource? Drawn;
        public string Key = "";
        public Shown? Shown;
        public long Used;
    }

    private readonly Dictionary<Guid, Entry> _entries = [];
    private readonly Dictionary<Guid, (PointSetStats Stats, IImage? Picture)> _points = [];
    private readonly CancellationTokenSource _closed = new();
    private List<ReferencedResource> _wanted = [];
    private (ReferencedResource Resource, CancellationTokenSource Stop)? _drawing;
    private long _use;

    public ReferencePictures()
    {
        PointSetCardStats.Changed += PointsChanged;
        EngineThumbnails.Shared.Changed += PointsChanged;
    }

    /// <summary>A picture came or changed; on the UI thread.</summary>
    public event Action? Changed;

    /// <summary>The work that <see cref="Ask"/> started.</summary>
    internal Task Work { get; private set; } = Task.CompletedTask;

    /// <summary>How many results were evaluated, for the tests.</summary>
    internal int Evaluated { get; private set; }

    /// <summary>What to show now; null while it is being made for the first time. After an edit the old picture stays until the new one is there.</summary>
    public Shown? Get(ReferencedResource resource)
    {
        if (resource.Kind is ReferencedKind.NotFound or ReferencedKind.Unfinished or ReferencedKind.WhilePlaying)
            return new(null, LocalizationService.Shared.Get("PictureNodes.Reference." + resource.Kind));
        if (resource.Source is not { } source) return new(null);
        switch (resource.Kind)
        {
            case ReferencedKind.Points:
                // Two outputs may choose different points of one source.
                var id = resource.Chain?.Nodes[0].Id ?? source.Id;
                if (!PointSetCardStats.TryGet(source, resource.Chain, out var stats)) return _points.TryGetValue(id, out var before) ? new(before.Picture) : null;
                return stats is null ? new(null, LocalizationService.Shared.Get(LiberaFx.Converter.Cpu.GeometryPointSetBinding.ReadsPointSets(source)
                    ? "Procedural.PointSetPreview" : "PictureNodes.Reference.NoPoints")) : new(Points(id, stats), stats.Error ?? "");
            case ReferencedKind.Engine:
                // An Engine Mesh whose points the connected engine has sent, else the engine's own picture of the asset (#481), else the name.
                return new(PointSetCardStats.Get(source) is { } sent ? Points(source.Id, sent) : resource.Asset is { } asset ? EngineThumbnails.Shared.Get(asset) : null);
            case ReferencedKind.Procedural:
                if (!_entries.TryGetValue(source.Id, out var entry)) return null;
                entry.Used = ++_use;
                return entry.Shown;
            default:
                return new(null);
        }
    }

    /// <summary>The resources of the cards in view. Those that have no picture yet, or an old one, are drawn or asked of the engine, and no others.</summary>
    public void Ask(IEnumerable<ReferencedResource> visible)
    {
        ReferencedResource[] shown = [.. visible];
        if (!_closed.IsCancellationRequested)
            EngineThumbnails.Shared.Ask(this, shown.Where(resource => resource is { Asset: not null, Source: { } source } && PointSetCardStats.Get(source) is null).Select(resource => resource.Asset!));
        _wanted = [.. shown.Where(resource => resource is { Kind: ReferencedKind.Procedural, Source: not null }).DistinctBy(resource => resource.Source!.Id)];
        // What is drawn now is of no use when its card was edited.
        if (_drawing is { } drawing && _wanted.FirstOrDefault(resource => resource.Source!.Id == drawing.Resource.Source!.Id) is { } newer && !drawing.Resource.IsDrawnFromSame(newer))
            drawing.Stop.Cancel();
        if (Work.IsCompleted && !_closed.IsCancellationRequested && Next() is not null) Work = DrawAsync();
    }

    private ReferencedResource? Next() => _wanted.FirstOrDefault(resource =>
        !_entries.TryGetValue(resource.Source!.Id, out var entry) || entry.Drawn is not { } drawn || !drawn.IsDrawnFromSame(resource));

    private async Task DrawAsync()
    {
        while (!_closed.IsCancellationRequested && Next() is { } resource)
        {
            var source = resource.Source!;
            if (!_entries.TryGetValue(source.Id, out var entry)) entry = new();
            var known = entry.Key;
            var lines = Services.CardPictures.ReferencedResources.PictureLines(resource.LinesOf);
            ResultPicture.Drawing drawing;
            Shown? shown = null;
            using var stop = CancellationTokenSource.CreateLinkedTokenSource(_closed.Token);
            _drawing = (resource, stop);
            try
            {
                if (!PreviewNativeLibrary.TryResolveLibraryPath(out _, out var missing)) throw new DllNotFoundException(missing);
                drawing = await Task.Run(() => ResultPicture.Draw(lines(source), () => ResultPicture.Textures(resource.Textures ?? [], stop.Token, lines), known, stop.Token));
                // Typing and moving come first; then one picture.
                await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);
                if (_closed.IsCancellationRequested) return;
                if (drawing.Key != known) shown = new(ResultPicture.ToBitmap(drawing));
            }
            catch (OperationCanceledException) when (!_closed.IsCancellationRequested) { continue; } // it was edited: the loop takes the newer one
            catch (OperationCanceledException) { return; } // the graph was closed
            catch (Exception error) when (ResultPicture.IsProblem(error))
            {
                drawing = new("!" + error.Message, null, null);
                if (drawing.Key != known) shown = new(null, error.Message);
            }
            finally { _drawing = null; }
            if (_closed.IsCancellationRequested) return;
            if (drawing.Frame is not null || drawing.Mesh is not null) Evaluated++;
            entry.Drawn = resource;
            entry.Key = drawing.Key;
            entry.Used = ++_use;
            if (shown is not null) entry.Shown = shown;
            _entries[source.Id] = entry;
            Forget();
            if (shown is not null) Changed?.Invoke();
        }
    }

    // A card may still hold a picture that is forgotten here, so it is left to the garbage collector.
    private void Forget()
    {
        if (_entries.Count <= MaximumKept) return;
        var wanted = _wanted.Select(resource => resource.Source!.Id).ToHashSet();
        foreach (var id in _entries.Where(item => !wanted.Contains(item.Key)).OrderBy(item => item.Value.Used).Take(_entries.Count - MaximumKept).Select(item => item.Key).ToArray())
            _entries.Remove(id);
    }

    private IImage? Points(Guid source, PointSetStats stats)
    {
        if (_points.TryGetValue(source, out var known) && ReferenceEquals(known.Stats, stats)) return known.Picture;
        if (_points.Count >= MaximumKept) _points.Clear();
        var picture = PointPicture.Create(stats, PointsWidth, PointsHeight);
        _points[source] = (stats, picture);
        return picture;
    }

    private void PointsChanged() => Dispatcher.UIThread.Post(() => { if (!_closed.IsCancellationRequested) Changed?.Invoke(); }, DispatcherPriority.Background);

    public void Dispose()
    {
        if (_closed.IsCancellationRequested) return;
        PointSetCardStats.Changed -= PointsChanged;
        EngineThumbnails.Shared.Changed -= PointsChanged;
        EngineThumbnails.Shared.Ask(this, []);
        _closed.Cancel();
        _wanted = [];
        _entries.Clear();
        _points.Clear();
    }
}
