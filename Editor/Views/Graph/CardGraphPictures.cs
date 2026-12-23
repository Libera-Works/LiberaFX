using System.Collections.Specialized;
using System.ComponentModel;
using Avalonia;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Settings;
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
    private readonly Dictionary<GraphNodeViewModel, (string Key, Bitmap? Picture, Bitmap? Opaque)> _drawn = [];

    public CardGraphPictures() => _marks = new(_costs);

    /// <summary>Follows <paramref name="graph"/>; null stops and frees the pictures.</summary>
    public void Attach(GraphWorkspaceViewModel? graph)
    {
        if (ReferenceEquals(_graph, graph)) return;
        if (_graph is { } previous)
        {
            previous.History.StateChanged -= Changed;
            previous.Nodes.CollectionChanged -= NodesChanged;
            NodePictureSettingsService.Shared.PropertyChanged -= SettingChanged;
        }
        _work?.Cancel();
        _work = null;
        Forget(_ => true);
        _graph = graph;
        if (graph is null) return;
        graph.History.StateChanged += Changed;
        graph.Nodes.CollectionChanged += NodesChanged;
        NodePictureSettingsService.Shared.PropertyChanged += SettingChanged;
        Queue();
    }

    private void Changed(object? sender, EventArgs e) => Queue();
    private void NodesChanged(object? sender, NotifyCollectionChangedEventArgs e) => Queue();

    private void SettingChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(NodePictureSettingsService.OpaqueSingleValues))
            foreach (var node in _drawn.Keys) node.PictureSettingChanged();
    }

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
            node.ForgetPicture();
            node.PictureCosts = null;
            _drawn[node].Picture?.Dispose();
            _drawn[node].Opaque?.Dispose();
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
        if (current.Any(node => node.HasFramePicture)) await DrawFramesAsync(current);
        if (_graph != graph || graph.CardPictureSource() is not { } source) return;
        _ = _costs.Show(source.Owner, source.Around);
        foreach (var node in current.Where(node => node.HasPicture && !node.HasFramePicture)) node.PictureCosts = _marks;
        if (!PreviewNativeLibrary.TryResolveLibraryPath(out _, out var missing))
        {
            foreach (var node in current.Where(node => node.HasPicture && !node.HasFramePicture)) node.SetPicture(null, missing ?? "");
            return;
        }
        var work = _work = new CancellationTokenSource();
        var token = work.Token;
        ProceduralTexturePreviewFrame?[]? textures = null;
        var textureKey = "";
        foreach (var node in graph.Nodes.Where(node => node.HasPicture && !node.HasFramePicture).ToArray())
        {
            var id = node.Id;
            var known = _drawn.TryGetValue(node, out var drawn) ? drawn.Key : null;
            string key;
            ProceduralTexturePreviewFrame? frame = null;
            ProceduralMeshPreviewFrame? mesh = null;
            var problem = "";
            var single = false;
            try
            {
                (key, frame, mesh, single) = await Task.Run<(string, ProceduralTexturePreviewFrame?, ProceduralMeshPreviewFrame?, bool)>(() =>
                {
                    var shown = ProceduralGraph.IsResult(node.BaseDefinition.Kind) ? source.Owner : ProceduralGraph.Showing(source.Owner, id);
                    if (ProceduralGraph.IsModel(shown.Kind))
                    {
                        var plan = ProceduralMeshPreview.Key(shown);
                        return (plan, null, plan == known ? null : ProceduralMeshPreview.Render(shown, 0, token), false);
                    }
                    if (textures is null)
                    {
                        textures = source.Textures.Select(texture => texture is null ? null : ProceduralTexturePreview.Render(texture, 0, token, asInput: true)).ToArray();
                        textureKey = string.Join('|', source.Textures.Select(texture => texture is null ? "" : ProceduralTexturePreview.PictureKey(texture)));
                    }
                    // The Result is a colour, whatever is wired to it.
                    var one = !ProceduralGraph.IsResult(node.BaseDefinition.Kind) && SingleValueRule.Shows(ProceduralResourceSchema.ReadEffective(shown));
                    var program = ProceduralTexturePreview.PictureKey(shown) + (one ? "|1|" : "|4|") + textureKey;
                    return (program, program == known ? null : ProceduralTexturePreview.Render(shown, 0, token, Size, textures, partial: true), null, one);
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
            // A picture of values around 0 is opaque already.
            var opaque = single && frame is { ValueRange: null } ? Bitmap(OpaqueValue(frame)) : null;
            node.SetPicture(picture, problem, frame?.ValueRange, opaque);
            drawn.Picture?.Dispose();
            drawn.Opaque?.Dispose();
            _drawn[node] = (key, picture, opaque);
        }
    }

    /// <summary>A single value as an opaque grey. Its alpha is the value; its colours are the value times that alpha.</summary>
    internal static ProceduralTexturePreviewFrame OpaqueValue(ProceduralTexturePreviewFrame frame)
    {
        var pixels = new byte[frame.Pixels.Length];
        for (var at = 0; at < pixels.Length; at += 4)
        {
            pixels[at] = pixels[at + 1] = pixels[at + 2] = frame.Pixels[at + 3];
            pixels[at + 3] = 255;
        }
        return frame with { Pixels = pixels };
    }

    // #351: the middle frame of each Vertex Animation. It depends on nothing but the card's own frames.
    private async Task DrawFramesAsync(HashSet<GraphNodeViewModel> current)
    {
        var library = PreviewNativeLibrary.TryResolveLibraryPath(out var found, out var missing) ? found : null;
        foreach (var node in current.Where(node => node.HasFramePicture))
        {
            var parameters = node.Parameters;
            var card = new GraphNodeSnapshot(node.Id, node.BaseDefinition.Kind, node.Name, 0, 0, node.BaseDefinition.PortType, node.BaseDefinition.PortCategory, Parameters: parameters);
            // File, settings and what was read name the frames, without decoding them.
            var key = VertexAnimationCard.Info(card) is null ? "" : string.Join('|', parameters!.Where(item => VertexAnimationCard.IsSetting(item.Id) || item.Id == VertexAnimationCard.InfoParameter).Select(item => item.Value.ToString()));
            if (library is null) key = "!" + missing;
            if (_drawn.TryGetValue(node, out var drawn) && drawn.Key == key) continue;
            ProceduralMeshPreviewFrame? mesh = null;
            var problem = library is null ? missing ?? "" : "";
            try { if (library is not null && key.Length > 0) mesh = await Task.Run(() => VertexAnimationCard.Picture(card, library)); }
            catch (Exception error) when (error is IOException or InvalidDataException or DllNotFoundException or EntryPointNotFoundException or BadImageFormatException) { problem = error.Message; }
            // A newer edit draws it.
            if (_graph is not { } graph || !graph.Nodes.Contains(node) || !ReferenceEquals(node.Parameters, parameters)) continue;
            var picture = mesh is null ? null : Bitmap(mesh);
            node.SetPicture(picture, problem.Length > 0 || mesh is not null ? problem : LiberaFx.Services.Settings.LocalizationService.Shared.Get("VertexAnimation.Choose"));
            if (_drawn.TryGetValue(node, out var old)) old.Picture?.Dispose();
            _drawn[node] = (key, picture, null);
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
