using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Procedural;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Procedural;

public sealed partial class ProceduralWorkspaceView
{
    private readonly StackPanel _texturePreview = new() { Name = "LocalTexturePreview", Margin = new Thickness(12, 8), Spacing = 4 };
    private readonly ColorSwatch _previewCheckerboard = new() { Color = Colors.Transparent };
    private readonly Border _previewSolidBackground = new() { Background = new SolidColorBrush(Color.Parse("#181A20")), IsVisible = false };
    private readonly CheckBox _previewCheckerToggle = new() { IsChecked = true, MinHeight = 26, VerticalAlignment = VerticalAlignment.Center };
    private readonly Image _textureImage = new() { Name = "TexturePreviewImage", Stretch = Stretch.Uniform, HorizontalAlignment = HorizontalAlignment.Stretch, VerticalAlignment = VerticalAlignment.Stretch };
    private readonly ProceduralMeshPreviewView _meshPreview = new() { Name = "MeshPreview", HorizontalAlignment = HorizontalAlignment.Stretch, VerticalAlignment = VerticalAlignment.Stretch };
    private readonly TextBlock _texturePreviewTitle = new();
    private readonly TextBlock _texturePreviewStatus = new() { FontSize = 11, TextWrapping = TextWrapping.Wrap };
    private readonly NumericUpDown _texturePreviewTime = new() { Minimum = 0, Maximum = 1_000_000, Value = 0, Increment = .1m, ShowButtonSpinner = false, Width = 68, Height = 26, MinHeight = 26, Padding = new Thickness(6, 3), VerticalAlignment = VerticalAlignment.Center, VerticalContentAlignment = VerticalAlignment.Center };
    private readonly IconButton _texturePreviewPlay = new() { Icon = Models.Appearance.EditorIcon.Play, Width = 26, Height = 26, MinWidth = 26, MinHeight = 26, Padding = new Thickness(0), VerticalAlignment = VerticalAlignment.Center };
    private readonly DispatcherTimer _texturePreviewTimer = new() { Interval = TimeSpan.FromMilliseconds(100) };
    private readonly Stopwatch _texturePreviewClock = new();
    private double _texturePreviewEpoch;
    private WriteableBitmap? _textureBitmap;
    private readonly List<WriteableBitmap> _stageBitmaps = [];
    private CancellationTokenSource? _texturePreviewCancellation;
    private int _texturePreviewGeneration;
    private bool _texturePreviewBusy;

    private Control CreateTexturePreview()
    {
        var image = new Grid { Height = 220, Children = { _previewSolidBackground, _previewCheckerboard, _textureImage, _meshPreview } };
        _previewCheckerToggle.Content = T("PreviewCheckerboard");
        _previewCheckerToggle.IsCheckedChanged += (_, _) =>
        {
            var showChecker = _previewCheckerToggle.IsChecked != false;
            _previewCheckerboard.IsVisible = showChecker;
            _previewSolidBackground.IsVisible = !showChecker;
        };
        _texturePreview.Children.Add(_texturePreviewTitle);
        _texturePreview.Children.Add(image);
        var controls = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,Auto,*"), ColumnSpacing = 6 };
        Grid.SetColumn(_texturePreviewTime, 1);
        Grid.SetColumn(_previewCheckerToggle, 2);
        controls.Children.Add(_texturePreviewPlay);
        controls.Children.Add(_texturePreviewTime);
        controls.Children.Add(_previewCheckerToggle);
        _texturePreview.Children.Add(controls);
        _texturePreview.Children.Add(_texturePreviewStatus);
        _texturePreviewTime.ValueChanged += (_, _) => { if (IsVisible) QueueTexturePreview(); };
        _texturePreviewPlay.Click += (_, _) =>
        {
            if (_texturePreviewTimer.IsEnabled)
            {
                _texturePreviewTimer.Stop(); _texturePreviewClock.Stop();
                _texturePreviewPlay.Icon = Models.Appearance.EditorIcon.Play;
            }
            else
            {
                _texturePreviewEpoch = (double)(_texturePreviewTime.Value ?? 0);
                _texturePreviewClock.Restart(); _texturePreviewTimer.Start();
                _texturePreviewPlay.Icon = Models.Appearance.EditorIcon.Pause;
            }
        };
        _texturePreviewTimer.Tick += (_, _) =>
        {
            if (IsVisible && !_texturePreviewBusy)
                _texturePreviewTime.Value = (decimal)Math.Min(1_000_000, _texturePreviewEpoch + _texturePreviewClock.Elapsed.TotalSeconds);
        };
        _texturePreview.AttachedToVisualTree += (_, _) => { if (IsVisible && _nodeId != Guid.Empty) QueueTexturePreview(); };
        return _texturePreview;
    }

    private void RefreshTexturePreview()
    {
        _texturePreview.IsVisible = true;
        _textureImage.IsVisible = !Model;
        _meshPreview.IsVisible = Model;
        _texturePreviewTitle.Text = T(Model ? "MeshPreview" : "TexturePreview");
        ToolTip.SetTip(_texturePreviewTime, T("PreviewTime"));
        ToolTip.SetTip(_texturePreviewPlay, T("PreviewPlay"));
        QueueTexturePreview();
    }
    private async void QueueTexturePreview()
    {
        if (!IsVisible) return;
        _texturePreviewCancellation?.Cancel();
        _texturePreviewCancellation?.Dispose();
        var cancellation = _texturePreviewCancellation = new CancellationTokenSource();
        var token = cancellation.Token;
        var generation = ++_texturePreviewGeneration;
        if (!PreviewNativeLibrary.TryResolveLibraryPath(out _, out var nativeError))
        {
            _meshPreview.Show(null);
            _textureImage.Source = null; _textureBitmap?.Dispose(); _textureBitmap = null;
            _texturePreviewStatus.Text = T("PreviewUnavailable") + " " + nativeError;
            return;
        }
        var node = _node;
        var snapshot = new GraphNodeSnapshot(node.Id, node.BaseDefinition.Kind, node.Name, 0, 0,
            node.PortType, node.BaseDefinition.PortCategory, Parameters: node.Parameters);
        var time = (double)(_texturePreviewTime.Value ?? 0);
        _texturePreviewBusy = true;
        try
        {
            if (Model)
            {
                var mesh = await Task.Run(() => ProceduralMeshPreview.Render(snapshot, time, token));
                if (token.IsCancellationRequested || generation != _texturePreviewGeneration || !IsVisible) return;
                _meshPreview.Show(mesh);
                _texturePreviewStatus.Text = T("MeshPreviewHelp");
                await RenderExpandedStagePreviewsAsync(node, snapshot, time, token, generation, renderedInputs: null);
                return;
            }
            var textureInputs = new GraphNodeSnapshot?[4];
            if (ProceduralResourceSchema.Name(node.BaseDefinition.Kind) == "ProceduralMaterial")
            {
                for (var slot = 0; slot < 4; slot++)
                {
                    var edge = _workspace.Connections.FirstOrDefault(e => e.Target.Id == node.Id && e.TargetPortId == "texture" + slot);
                    if (edge?.Source is { } src && ProceduralResourceSchema.Name(src.BaseDefinition.Kind) == "ProceduralTexture")
                    {
                        textureInputs[slot] = new GraphNodeSnapshot(src.Id, src.BaseDefinition.Kind, src.Name, 0, 0,
                            src.PortType, src.BaseDefinition.PortCategory, Parameters: src.Parameters);
                    }
                }
            }
            ProceduralTexturePreviewFrame?[]? renderedInputs = null;
            var frame = await Task.Run(() =>
            {
                renderedInputs = new ProceduralTexturePreviewFrame?[4];
                for (var slot = 0; slot < 4; slot++)
                    if (textureInputs[slot] is { } texSnap)
                        renderedInputs[slot] = ProceduralTexturePreview.Render(texSnap, time, token);
                return ProceduralTexturePreview.Render(snapshot, time, token, textures: renderedInputs);
            });
            if (token.IsCancellationRequested || generation != _texturePreviewGeneration || !IsVisible) return;
            var bitmap = ToBitmap(frame);
            var previous = _textureBitmap;
            _textureBitmap = bitmap; _textureImage.Source = bitmap; previous?.Dispose();
            _texturePreviewStatus.Text = _workspace.Connections.Any(edge => edge.Target.Id == node.Id &&
                edge.TargetPortId?.StartsWith("stage_", StringComparison.Ordinal) == true)
                ? T("PreviewDefaults") : T("PreviewLocal");
            await RenderExpandedStagePreviewsAsync(node, snapshot, time, token, generation, renderedInputs);
        }
        catch (OperationCanceledException) { } // superseded by a newer request, or the view closed: nothing to report
        catch (Exception error) when (error is IOException or InvalidDataException or InvalidOperationException or
            ArgumentException or DllNotFoundException or EntryPointNotFoundException or BadImageFormatException)
        {
            if (generation != _texturePreviewGeneration || !IsVisible) return;
            _meshPreview.Show(null);
            _textureImage.Source = null; _textureBitmap?.Dispose(); _textureBitmap = null;
            _texturePreviewStatus.Text = T("PreviewUnavailable") + " " + error.Message;
        }
        finally { if (generation == _texturePreviewGeneration) _texturePreviewBusy = false; }
    }
    private static WriteableBitmap ToBitmap(ProceduralTexturePreviewFrame frame)
    {
        var bitmap = new WriteableBitmap(new PixelSize(frame.Width, frame.Height), new Vector(96, 96),
            PixelFormat.Bgra8888, AlphaFormat.Premul);
        using var buffer = bitmap.Lock();
        for (var row = 0; row < frame.Height; row++)
            Marshal.Copy(frame.Pixels, row * frame.Width * 4, buffer.Address + row * buffer.RowBytes, frame.Width * 4);
        return bitmap;
    }

    private async Task RenderExpandedStagePreviewsAsync(GraphNodeViewModel node, GraphNodeSnapshot snapshot, double time,
        CancellationToken token, int generation, ProceduralTexturePreviewFrame?[]? renderedInputs)
    {
        if (_stagePreviewSlots.Count == 0) return;
        var baseRecipe = ProceduralResourceSchema.ReadEffective(node.BaseDefinition, node.Parameters);
        var baseParams = (node.Parameters ?? []).Where(p => p.Id != "proceduralState").ToList();
        var slots = _stagePreviewSlots.ToArray();
        ClearStageBitmaps();
        foreach (var (_, slot) in slots)
        {
            if (token.IsCancellationRequested || generation != _texturePreviewGeneration || !IsVisible) return;
            var sliced = Model
                ? baseRecipe with { Modifiers = slot.StageIndex < 0 ? [] : baseRecipe.Modifiers[..(slot.StageIndex + 1)] }
                : baseRecipe with { Operations = baseRecipe.Operations[..(slot.StageIndex + 1)], OutputRegister = (uint)(slot.StageIndex + 1), OutputChannels = null };
            var stageParams = new List<NodeParameterSnapshot>(baseParams)
            {
                new("proceduralState", "proceduralState", JsonSerializer.SerializeToElement(ProceduralResourceSchema.Encode(sliced)))
            };
            var stageSnapshot = snapshot with { Parameters = stageParams };
            try
            {
                if (slot.MeshPreview is { } meshView)
                {
                    var mesh = await Task.Run(() => ProceduralMeshPreview.Render(stageSnapshot, time, token));
                    if (token.IsCancellationRequested || generation != _texturePreviewGeneration || !IsVisible) return;
                    meshView.Show(mesh);
                    slot.Status.IsVisible = false;
                }
                else if (slot.TextureImage is { } img)
                {
                    var stageFrame = await Task.Run(() => ProceduralTexturePreview.Render(stageSnapshot, time, token, size: 96, textures: renderedInputs));
                    if (token.IsCancellationRequested || generation != _texturePreviewGeneration || !IsVisible) return;
                    var bmp = ToBitmap(stageFrame);
                    _stageBitmaps.Add(bmp);
                    img.Source = bmp;
                    slot.Status.IsVisible = false;
                }
            }
            catch (OperationCanceledException) { return; }
            catch (Exception error) when (error is IOException or InvalidDataException or InvalidOperationException or
                ArgumentException or DllNotFoundException or EntryPointNotFoundException or BadImageFormatException)
            {
                if (generation != _texturePreviewGeneration || !IsVisible) return;
                slot.MeshPreview?.Show(null);
                if (slot.TextureImage is not null) slot.TextureImage.Source = null;
                slot.Status.Text = error.Message;
                slot.Status.IsVisible = true;
            }
        }
    }

    private void ClearStageBitmaps()
    {
        foreach (var slot in _stagePreviewSlots.Values)
            if (slot.TextureImage is not null) slot.TextureImage.Source = null;
        foreach (var bmp in _stageBitmaps) bmp.Dispose();
        _stageBitmaps.Clear();
    }

    private void ClearTexturePreview()
    {
        ++_texturePreviewGeneration;
        _texturePreviewCancellation?.Cancel(); _texturePreviewCancellation?.Dispose(); _texturePreviewCancellation = null;
        _texturePreviewTimer.Stop(); _texturePreviewClock.Stop(); _texturePreviewBusy = false;
        _texturePreviewPlay.Icon = Models.Appearance.EditorIcon.Play;
        _textureImage.Source = null; _textureBitmap?.Dispose(); _textureBitmap = null;
        ClearStageBitmaps();
        _meshPreview.Show(null);
    }
}
