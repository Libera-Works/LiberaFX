using System.Collections.Specialized;
using Avalonia;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Procedural;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Procedural;
using LiberaFx.Views.Procedural;

namespace LiberaFx.Views.Graph;

/// <summary>
/// #114: the small picture of its result on each node of the graph on the canvas, when that is the graph of a Procedural
/// Texture, Material or Model, and the mark of a node that runs more than once (#357). Pictures follow every edit; one whose program did not change is not drawn again.
/// </summary>
internal sealed class CardGraphPictures
{
    private const int Size = 96;
    private GraphWorkspaceViewModel? _graph;
    private CancellationTokenSource? _work;
    private bool _queued;
    private readonly CompiledPictureCosts _costs = new();
    private readonly PictureCostViewModel _marks;
    private readonly Dictionary<GraphNodeViewModel, (string Key, Bitmap? Picture)> _drawn = [];

    public CardGraphPictures() => _marks = new(_costs);

    /// <summary>Follows <paramref name="graph"/>; null stops and frees the pictures.</summary>
    public void Attach(GraphWorkspaceViewModel? graph)
    {
        if (ReferenceEquals(_graph, graph)) return;
        if (_graph is { } previous)
        {
            previous.History.StateChanged -= Changed;
            previous.Nodes.CollectionChanged -= NodesChanged;
        }
        _work?.Cancel();
        _work = null;
        Forget(_ => true);
        _graph = graph;
        if (graph is null) return;
        graph.History.StateChanged += Changed;
        graph.Nodes.CollectionChanged += NodesChanged;
        Queue();
    }

    private void Changed(object? sender, EventArgs e) => Queue();
    private void NodesChanged(object? sender, NotifyCollectionChangedEventArgs e) => Queue();

    private void Queue()
    {
        if (_queued) return;
        _queued = true;
        Dispatcher.UIThread.Post(() => { _queued = false; _ = DrawAsync(); }, DispatcherPriority.Background);
    }

    private void Forget(Func<GraphNodeViewModel, bool> which)
    {
        foreach (var node in _drawn.Keys.Where(which).ToArray())
        {
            node.SetPicture(null);
            node.PictureCosts = null;
            _drawn[node].Picture?.Dispose();
            _drawn.Remove(node);
        }
    }

    private async Task DrawAsync()
    {
        _work?.Cancel();
        _work = null;
        if (_graph is not { } graph) return;
        var current = graph.Nodes.ToHashSet();
        Forget(node => !current.Contains(node));
        if (graph.CardPictureSource() is not { } source) return;
        _ = _costs.Show(source.Owner, source.Around);
        foreach (var node in current.Where(node => node.HasPicture)) node.PictureCosts = _marks;
        if (!PreviewNativeLibrary.TryResolveLibraryPath(out _, out var missing))
        {
            foreach (var node in current.Where(node => node.HasPicture)) node.SetPicture(null, missing ?? "");
            return;
        }
        var work = _work = new CancellationTokenSource();
        var token = work.Token;
        ProceduralTexturePreviewFrame?[]? textures = null;
        var textureKey = "";
        foreach (var node in graph.Nodes.Where(node => node.HasPicture).ToArray())
        {
            var id = node.Id;
            var known = _drawn.TryGetValue(node, out var drawn) ? drawn.Key : null;
            string key;
            ProceduralTexturePreviewFrame? frame = null;
            ProceduralMeshPreviewFrame? mesh = null;
            var problem = "";
            try
            {
                (key, frame, mesh) = await Task.Run<(string, ProceduralTexturePreviewFrame?, ProceduralMeshPreviewFrame?)>(() =>
                {
                    var shown = ProceduralGraph.IsResult(node.BaseDefinition.Kind) ? source.Owner : ProceduralGraph.Showing(source.Owner, id);
                    if (ProceduralGraph.IsModel(shown.Kind))
                    {
                        var plan = ProceduralMeshPreview.Key(shown);
                        return (plan, null, plan == known ? null : ProceduralMeshPreview.Render(shown, 0, token));
                    }
                    if (textures is null)
                    {
                        textures = source.Textures.Select(texture => texture is null ? null : ProceduralTexturePreview.Render(texture, 0, token, asInput: true)).ToArray();
                        textureKey = string.Join('|', source.Textures.Select(texture => texture is null ? "" : ProceduralTexturePreview.PictureKey(texture)));
                    }
                    var program = ProceduralTexturePreview.PictureKey(shown) + '|' + textureKey;
                    return (program, program == known ? null : ProceduralTexturePreview.Render(shown, 0, token, Size, textures, partial: true), null);
                }, token);
            }
            catch (OperationCanceledException) { return; } // a newer edit draws
            catch (Exception error) when (error is IOException or InvalidDataException or InvalidOperationException or
                ArgumentException or DllNotFoundException or EntryPointNotFoundException or BadImageFormatException)
            {
                key = "!" + error.Message;
                problem = error.Message;
            }
            if (token.IsCancellationRequested) return;
            if (key == known) continue;
            var picture = frame is not null ? Bitmap(frame) : mesh is not null ? Bitmap(mesh) : null;
            node.SetPicture(picture, problem, frame?.ValueRange);
            drawn.Picture?.Dispose();
            _drawn[node] = (key, picture);
        }
    }

    private static Bitmap Bitmap(ProceduralMeshPreviewFrame mesh)
    {
        var view = new ProceduralMeshPreviewView { ShowAxis = false };
        view.Show(mesh);
        view.Measure(new(Size, Size));
        view.Arrange(new(0, 0, Size, Size));
        var bitmap = new RenderTargetBitmap(new PixelSize(Size, Size));
        bitmap.Render(view);
        return bitmap;
    }

    internal static Bitmap Bitmap(ProceduralTexturePreviewFrame frame) => ProceduralPictureFile.ToBitmap(frame);
}
