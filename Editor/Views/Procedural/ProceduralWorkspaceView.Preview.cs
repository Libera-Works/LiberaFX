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
using LiberaFx.ViewModels.Procedural;
using LiberaFx.Views.Controls;
using LiberaFx.Models.Appearance;

namespace LiberaFx.Views.Procedural;

public sealed partial class ProceduralWorkspaceView
{
    private readonly StackPanel _texturePreview = new() { Name = "LocalTexturePreview", Margin = new Thickness(12, 8), Spacing = 4 };
    private readonly ColorSwatch _previewCheckerboard = new() { Color = Colors.Transparent };
    private readonly Border _previewSolidBackground = new() { Background = new SolidColorBrush(Color.Parse("#181A20")), IsVisible = false };
    private readonly CheckBox _previewCheckerToggle = new() { IsChecked = true, VerticalAlignment = VerticalAlignment.Center };
    private readonly Image _textureImage = new() { Name = "TexturePreviewImage", Stretch = Stretch.Uniform, HorizontalAlignment = HorizontalAlignment.Stretch, VerticalAlignment = VerticalAlignment.Stretch };
    private readonly ProceduralMeshPreviewView _meshPreview = new() { Name = "MeshPreview", HorizontalAlignment = HorizontalAlignment.Stretch, VerticalAlignment = VerticalAlignment.Stretch };
    private readonly TextBlock _texturePreviewTitle = new() { VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis };
    private readonly Button _previewModeResult = new() { MinHeight = 22, Height = 22, Padding = new Thickness(7, 1), FontSize = 11 };
    private readonly Button _previewModeSelected = new() { MinHeight = 22, Height = 22, Padding = new Thickness(7, 1), FontSize = 11 };
    private bool _previewSelectedStage;
    private readonly CompiledPictureCosts _costs = new();
    private readonly PictureCostViewModel _pictureCost;
    private readonly TextBlock _texturePreviewStatus = new() { Name = "TexturePreviewStatus", FontSize = 11, TextWrapping = TextWrapping.Wrap };
    private readonly NumericUpDown _texturePreviewTime = new() { Minimum = 0, Maximum = 1_000_000, Value = 0, Increment = .1m, FormatString = "0.0##", ShowButtonSpinner = false, Width = 68, VerticalAlignment = VerticalAlignment.Center, VerticalContentAlignment = VerticalAlignment.Center };
    private readonly IconButton _texturePreviewPlay = new() { Icon = Models.Appearance.EditorIcon.Play, Width = InputSize.Height, Height = InputSize.Height, MinWidth = InputSize.Height, MinHeight = InputSize.Height, Padding = new Thickness(0), VerticalAlignment = VerticalAlignment.Center };
    private readonly DispatcherTimer _texturePreviewTimer = new() { Interval = TimeSpan.FromMilliseconds(100) };
    private readonly Stopwatch _texturePreviewClock = new();
    private double _texturePreviewEpoch;
    private WriteableBitmap? _textureBitmap;
    private readonly Dictionary<Guid, WriteableBitmap> _stageBitmaps = [];
    private CancellationTokenSource? _texturePreviewCancellation;
    private int _texturePreviewGeneration;
    private bool _texturePreviewBusy;
    /// <summary>The previews that still run, also those whose result nobody waits for. A test ends when there are none.</summary>
    internal int RunningPreviews { get; private set; }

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
        _previewModeResult.Click += (_, _) =>
        {
            if (!_previewSelectedStage) return;
            _previewSelectedStage = false;
            RefreshTexturePreview();
        };
        _previewModeSelected.Click += (_, _) =>
        {
            if (_previewSelectedStage) return;
            _previewSelectedStage = true;
            RefreshTexturePreview();
        };
        var modeSwitch = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            Spacing = 4,
            VerticalAlignment = VerticalAlignment.Center,
            Children = { _previewModeResult, _previewModeSelected }
        };
        var titleRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 6 };
        Grid.SetColumn(modeSwitch, 1);
        titleRow.Children.Add(_texturePreviewTitle);
        titleRow.Children.Add(modeSwitch);
        _texturePreview.Children.Add(titleRow);
        _pictureCost.TextureRequested += () => _workspace.RunAuthoringAction(() => _workspace.MakePictureTexture(_node));
        _pictureCost.NodeRequested += node => _workspace.ShowPictureNode(_node, node);
        _texturePreview.Children.Add(new PictureCostView(_pictureCost) { Name = "PictureCost" });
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

    private void UpdatePreviewModeButtons(bool canPreviewSelected)
    {
        _previewModeResult.Content = T("PreviewResult");
        _previewModeSelected.Content = T("PreviewSelected");
        _previewModeSelected.IsEnabled = canPreviewSelected;
        var showSelected = _previewSelectedStage && canPreviewSelected;
        void StyleToggle(Avalonia.Controls.Button button, bool active)
        {
            button.BorderThickness = new Thickness(active ? 1.5 : 1);
            button.Bind(Avalonia.Controls.Primitives.TemplatedControl.BorderBrushProperty, button.GetResourceObservable(active ? "EffectSelectionBorderBrush" : "EffectBorderBrush"));
            button.Bind(Avalonia.Controls.Primitives.TemplatedControl.BackgroundProperty, button.GetResourceObservable(active ? "EffectSurfaceBrush" : "EffectWindowBackgroundBrush"));
        }
        StyleToggle(_previewModeResult, !showSelected);
        StyleToggle(_previewModeSelected, showSelected);
    }

    private void RefreshTexturePreview()
    {
        _texturePreview.IsVisible = true;
        _textureImage.IsVisible = !Model;
        _meshPreview.IsVisible = Model;
        var canPreviewSelected = _selected >= 0 || (_selected == -1 && Model);
        UpdatePreviewModeButtons(canPreviewSelected);
        var title = T(Model ? "MeshPreview" : "TexturePreview");
        if (_previewSelectedStage && canPreviewSelected)
        {
            var r = Recipe;
            var stageTitle = _selected == -1
                ? T(KindKey(_rows[0]))
                : Model
                    ? StageLabel(_selected, KindKey(_rows[_selected + 1]), _rows[_selected + 1].CustomName)
                    : StageLabel(_selected, "Pixel." + ProceduralResourceSchema.PixelNames[r.Operations[_selected].Kind], r.Operations[_selected].Name);
            title = $"{title} · {stageTitle}";
        }
        _texturePreviewTitle.Text = title;
        _ = _costs.Show(new GraphNodeSnapshot(_nodeId, _node.BaseDefinition.Kind, _node.Name, 0, 0, _node.PortType,
            _node.BaseDefinition.PortCategory, ChildGraph: _node.ChildGraph, Parameters: _node.Parameters),
            Services.CardPictures.ReferencedResources.WithoutReroutes(_workspace.CreateCurrentSnapshot()).Connections, _workspace.PictureLines());
        ToolTip.SetTip(_texturePreviewTime, T("PreviewTime"));
        ToolTip.SetTip(_texturePreviewPlay, T("PreviewPlay"));
        QueueTexturePreview();
    }
    private async void QueueTexturePreview()
    {
        if (!IsVisible) return;
        _texturePreviewCancellation?.Cancel();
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
            node.PortType, node.BaseDefinition.PortCategory, ChildGraph: node.ChildGraph, Parameters: node.Parameters);
        var canPreviewSelected = _selected >= 0 || (_selected == -1 && Model);
        var mainSnapshot = _previewSelectedStage && canPreviewSelected
            ? BuildSlicedSnapshot(snapshot, _selected)
            : snapshot;
        var time = (double)(_texturePreviewTime.Value ?? 0);
        _texturePreviewBusy = true;
        ++RunningPreviews;
        try
        {
            if (Model)
            {
                var mesh = await Task.Run(() => ProceduralMeshPreview.Render(mainSnapshot, time, token));
                if (token.IsCancellationRequested || generation != _texturePreviewGeneration || !IsVisible) return;
                _meshPreview.Show(mesh);
                _texturePreviewStatus.Text = T("MeshPreviewHelp");
                await RenderExpandedStagePreviewsAsync(snapshot, time, token, generation, renderedInputs: null);
                return;
            }
            var textureInputs = new GraphNodeSnapshot?[ProceduralResourceSchema.TextureSlots];
            if (ProceduralResourceSchema.Name(node.BaseDefinition.Kind) == "ProceduralMaterial")
            {
                // A wire may come by a Reroute.
                var level = Services.CardPictures.ReferencedResources.WithoutReroutes(_workspace.CreateCurrentSnapshot());
                for (var slot = 0; slot < textureInputs.Length; slot++)
                {
                    var edge = level.Connections.FirstOrDefault(e => e.TargetNodeId == node.Id && e.TargetPortId == "texture" + slot);
                    if (edge is not null && level.Nodes.FirstOrDefault(item => item.Id == edge.SourceNodeId) is { } source && ProceduralResourceSchema.Name(source.Kind) == "ProceduralTexture") textureInputs[slot] = source;
                }
            }
            ProceduralTexturePreviewFrame?[]? renderedInputs = null;
            var lines = _workspace.PictureLines();
            var frame = await Task.Run(() =>
            {
                renderedInputs = new ProceduralTexturePreviewFrame?[textureInputs.Length];
                for (var slot = 0; slot < textureInputs.Length; slot++)
                    if (textureInputs[slot] is { } texSnap)
                        renderedInputs[slot] = ProceduralTexturePreview.Render(lines(texSnap), time, token, asInput: true);
                return ProceduralTexturePreview.Render(lines(mainSnapshot), time, token, textures: renderedInputs);
            });
            if (token.IsCancellationRequested || generation != _texturePreviewGeneration || !IsVisible) return;
            var bitmap = ProceduralPictureFile.ToBitmap(ReferenceEquals(mainSnapshot, snapshot) ? frame : AsNumber(mainSnapshot, frame));
            var previous = _textureBitmap;
            _textureBitmap = bitmap; _textureImage.Source = bitmap; previous?.Dispose();
            _texturePreviewStatus.Text = _workspace.Connections.Any(edge => edge.Target.Id == node.Id &&
                edge.TargetPortId?.StartsWith("stage_", StringComparison.Ordinal) == true)
                ? T("PreviewDefaults") : T("PreviewLocal");
            ToolTip.SetTip(_texturePreviewStatus, ProceduralResourceSchema.Name(mainSnapshot.Kind) == "ProceduralMaterial" ? T("PictureExample") : null);
            if (frame.ValueRange is { } range) _texturePreviewStatus.Text += "\n" + string.Format(T("PictureValues"), $"{range:0.###}") + ". " + T("PictureValuesHelp");
            await RenderCardPictureAsync(snapshot, time, token, generation, renderedInputs);
            await RenderExpandedStagePreviewsAsync(snapshot, time, token, generation, renderedInputs);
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
        finally
        {
            --RunningPreviews;
            if (generation == _texturePreviewGeneration) _texturePreviewBusy = false;
        }
    }
    private GraphNodeSnapshot BuildSlicedSnapshot(GraphNodeSnapshot snapshot, int stageIndex)
    {
        if (Model) return ProceduralGraph.Showing(snapshot, _rows[stageIndex + 1].Id);
        var baseRecipe = ProceduralResourceSchema.ReadEffective(snapshot);
        return ProceduralGraph.WithRecipe(snapshot, baseRecipe with
        {
            // The Normal slot and the steps of a Repeat may stand after the stage. A stage that feeds it sees the surface's own normal.
            Operations = baseRecipe.NormalRegister != 0 || baseRecipe.Repeat is not null ? baseRecipe.Operations : baseRecipe.Operations[..(stageIndex + 1)], OutputRegister = (uint)(stageIndex + 1), OutputChannels = null,
            NormalRegister = snapshot.ChildGraph is { } graph && NormalSlot.Feeds(graph, baseRecipe.Operations[stageIndex].Id) ? 0 : baseRecipe.NormalRegister
        });
    }

    // A step that gives one number is a number, not a colour, as on its card: nothing is converted for the screen.
    private static ProceduralTexturePreviewFrame AsNumber(GraphNodeSnapshot stage, ProceduralTexturePreviewFrame frame) =>
        frame.Screen is not null && SingleValueRule.Shows(ProceduralResourceSchema.ReadEffective(stage)) ? frame with { Screen = null } : frame;

    private async Task RenderExpandedStagePreviewsAsync(GraphNodeSnapshot snapshot, double time,
        CancellationToken token, int generation, ProceduralTexturePreviewFrame?[]? renderedInputs)
    {
        if (_stagePreviewSlots.Count == 0) return;
        var slots = _stagePreviewSlots.ToArray();
        var lines = _workspace.PictureLines();
        // The last picture of a stage stays until its new one is there.
        foreach (var gone in _stageBitmaps.Keys.Except(slots.Select(item => item.Key)).ToArray()) ShowStage(gone, null, null);
        foreach (var (stage, slot) in slots)
        {
            if (token.IsCancellationRequested || generation != _texturePreviewGeneration || !IsVisible) return;
            var stageSnapshot = BuildSlicedSnapshot(snapshot, slot.StageIndex);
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
                    var stageFrame = await Task.Run(() => ProceduralTexturePreview.Render(lines(stageSnapshot), time, token, size: 96, textures: renderedInputs, partial: true));
                    if (token.IsCancellationRequested || generation != _texturePreviewGeneration || !IsVisible) return;
                    var bmp = ProceduralPictureFile.ToBitmap(AsNumber(stageSnapshot, stageFrame));
                    ShowStage(stage, img, bmp);
                    slot.Status.Text = stageFrame.ValueRange is { } values ? string.Format(T("PictureValues"), $"{values:0.###}") : "";
                    slot.Status.IsVisible = stageFrame.ValueRange is not null;
                }
            }
            catch (OperationCanceledException) { return; }
            catch (Exception error) when (error is IOException or InvalidDataException or InvalidOperationException or
                ArgumentException or DllNotFoundException or EntryPointNotFoundException or BadImageFormatException)
            {
                if (generation != _texturePreviewGeneration || !IsVisible) return;
                slot.MeshPreview?.Show(null);
                if (slot.TextureImage is not null) ShowStage(stage, slot.TextureImage, null);
                slot.Status.Text = error.Message;
                slot.Status.IsVisible = true;
            }
        }
    }

    private void ShowStage(Guid stage, Image? image, WriteableBitmap? bitmap)
    {
        if (image is not null) image.Source = bitmap;
        if (_stageBitmaps.Remove(stage, out var before)) before.Dispose();
        if (bitmap is not null) _stageBitmaps[stage] = bitmap;
    }

    private void ClearStageBitmaps()
    {
        foreach (var slot in _stagePreviewSlots.Values)
            if (slot.TextureImage is not null) slot.TextureImage.Source = null;
        foreach (var bmp in _stageBitmaps.Values) bmp.Dispose();
        _stageBitmaps.Clear();
    }

    private void ClearTexturePreview()
    {
        ++_texturePreviewGeneration;
        _texturePreviewCancellation?.Cancel(); _texturePreviewCancellation = null;
        _texturePreviewTimer.Stop(); _texturePreviewClock.Stop(); _texturePreviewBusy = false;
        _texturePreviewPlay.Icon = Models.Appearance.EditorIcon.Play;
        _textureImage.Source = null; _textureBitmap?.Dispose(); _textureBitmap = null;
        ClearStageBitmaps();
        _meshPreview.Show(null);
    }
}
