using System.Collections.Specialized;
using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Procedural;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>
/// #114: the small picture of its result on each node of the graph on the canvas, when that is the graph of a Procedural
/// Texture or Material. Pictures follow every edit; one whose program did not change is not drawn again.
/// </summary>
internal sealed class CardGraphPictures
{
    private const int Size = 96;
    private GraphWorkspaceViewModel? _graph;
    private CancellationTokenSource? _work;
    private bool _queued;
    private readonly Dictionary<GraphNodeViewModel, (string Key, WriteableBitmap? Picture)> _drawn = [];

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
            var problem = "";
            try
            {
                (key, frame) = await Task.Run(() =>
                {
                    if (textures is null)
                    {
                        textures = source.Textures.Select(texture => texture is null ? null : ProceduralTexturePreview.Render(texture, 0, token, asInput: true)).ToArray();
                        textureKey = string.Join('|', source.Textures.Select(texture => texture is null ? "" : ProceduralTexturePreview.Key(texture)));
                    }
                    var shown = ProceduralPixelGraph.IsResult(node.BaseDefinition.Kind) ? source.Owner : ProceduralPixelGraph.Showing(source.Owner, id);
                    var program = ProceduralTexturePreview.Key(shown) + '|' + textureKey;
                    return (program, program == known ? null : ProceduralTexturePreview.Render(shown, 0, token, Size, textures));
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
            var picture = frame is null ? null : Bitmap(frame);
            node.SetPicture(picture, problem, frame?.ValueRange);
            drawn.Picture?.Dispose();
            _drawn[node] = (key, picture);
        }
    }

    internal static WriteableBitmap Bitmap(ProceduralTexturePreviewFrame frame)
    {
        var bitmap = new WriteableBitmap(new PixelSize(frame.Width, frame.Height), new Vector(96, 96), PixelFormat.Bgra8888, AlphaFormat.Premul);
        using var buffer = bitmap.Lock();
        for (var row = 0; row < frame.Height; row++)
            Marshal.Copy(frame.Pixels, row * frame.Width * 4, buffer.Address + row * buffer.RowBytes, frame.Width * 4);
        return bitmap;
    }
}
