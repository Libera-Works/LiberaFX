using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Platform.Storage;
using LiberaFx.Services.Procedural;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Procedural;

/// <summary>Where a picture is saved. The file is opened only when the PNG is ready, so a failure leaves an old file as it was.</summary>
internal sealed record PictureTarget(string Name, Func<Task<Stream>> OpenWrite);

/// <summary>#357: the picture of a card, on request as 2 × 2 tiles to see that it has no seams, and saved as a PNG file.</summary>
public sealed class CardPictureView : StackPanel
{
    private readonly Image _image = new() { Name = "CardPicture", Stretch = Stretch.Uniform };
    private readonly ToggleButton _tiles = new() { Name = "CardPictureTiles", Content = "2 × 2" };
    private readonly Button _save = new() { Name = "CardPictureSave", IsEnabled = false };
    private readonly TextBlock _status = new() { Name = "CardPictureStatus", FontSize = 11, TextWrapping = TextWrapping.Wrap, IsVisible = false };
    private readonly MenuFlyout _sizes = new() { Placement = PlacementMode.BottomEdgeAlignedLeft };
    private ProceduralTexturePreviewFrame? _frame;
    private WriteableBitmap? _bitmap;
    private CancellationTokenSource? _saving;

    public CardPictureView()
    {
        Spacing = 6;
        PickTarget = PickFile;
        Children.Add(new Border
        {
            HorizontalAlignment = HorizontalAlignment.Left, ClipToBounds = true,
            Child = new Grid { Width = 160, Height = 160, Children = { new ColorSwatch { Color = Colors.Transparent }, _image } }
        });
        Children.Add(new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6, Children = { _tiles, _save } });
        Children.Add(_status);
        _tiles.IsCheckedChanged += (_, _) => Draw();
        _save.Flyout = _sizes;
        PictureNodeText.Follow(this, ShowTexts);
        AttachedToVisualTree += (_, _) => Draw();
        DetachedFromVisualTree += (_, _) =>
        {
            _saving?.Cancel();
            _image.Source = null;
            _bitmap?.Dispose();
            _bitmap = null;
        };
    }

    /// <summary>Renders the picture for the file at a size in pixels; called away from the UI thread. Null: it cannot be saved.</summary>
    internal Func<int, CancellationToken, ProceduralTexturePreviewFrame>? RenderForFile { get; set; }
    /// <summary>The name that the file window suggests, without the extension.</summary>
    internal string FileName { get; set; } = "Texture";
    internal Func<string, Task<PictureTarget?>> PickTarget { get; set; }
    internal static IReadOnlyList<int> FileSizes { get; } = [256, 512, 1024, ProceduralPictureFile.MaximumSize];

    /// <summary>The picture now; null while there is none.</summary>
    internal void Show(ProceduralTexturePreviewFrame? frame)
    {
        _frame = frame is null ? null : frame with { Screen = null }; // values, as in the file that it saves
        Draw();
    }

    private void Draw()
    {
        var previous = _bitmap;
        _bitmap = _frame is null ? null : ProceduralPictureFile.ToBitmap(_tiles.IsChecked == true ? ProceduralPictureFile.Tile(_frame) : _frame);
        _image.Source = _bitmap;
        previous?.Dispose();
        ShowSave();
    }

    private void ShowSave() => _save.IsEnabled = _frame is not null && RenderForFile is not null && _saving is null;

    private void ShowTexts()
    {
        PictureNodeText.Describe(_tiles, PictureNodeText.Get("Picture.Tiles"), PictureNodeText.Get("Picture.TilesHelp"));
        _save.Content = PictureNodeText.Get("Picture.Save");
        PictureNodeText.Describe(_save, PictureNodeText.Get("Picture.Save"), PictureNodeText.Get("Picture.SaveHelp"));
        PictureNodeText.Describe(_image, PictureNodeText.Get("Picture.Name"));
        ToolTip.SetTip(_image, null);
        _sizes.Items.Clear();
        foreach (var size in FileSizes)
        {
            var item = new MenuItem { Header = $"{size} × {size}" };
            item.Click += async (_, _) => await SaveAsync(size);
            _sizes.Items.Add(item);
        }
    }

    internal async Task SaveAsync(int size)
    {
        if (RenderForFile is not { } render || _saving is not null) return;
        using var saving = _saving = new CancellationTokenSource();
        ShowSave();
        try
        {
            if (await PickTarget(FileName + ".png") is not { } target) return;
            Tell(PictureNodeText.Get("Picture.Saving"));
            var png = await Task.Run(() => ProceduralPictureFile.ToPng(render(size, saving.Token)), saving.Token);
            await using (var file = await target.OpenWrite()) await file.WriteAsync(png, saving.Token);
            Tell(PictureNodeText.Get("Picture.Saved", target.Name, size));
        }
        catch (OperationCanceledException) { Tell(null); } // the card was closed
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException or InvalidOperationException or
            ArgumentException or DllNotFoundException or EntryPointNotFoundException or BadImageFormatException)
        { Tell(PictureNodeText.Get("Picture.SaveFailed", error.Message)); }
        finally
        {
            _saving = null;
            ShowSave();
        }
    }

    private void Tell(string? text)
    {
        _status.Text = text;
        _status.IsVisible = !string.IsNullOrEmpty(text);
    }

    private async Task<PictureTarget?> PickFile(string suggested)
    {
        if (TopLevel.GetTopLevel(this) is not { } top) return null;
        var file = await top.StorageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
        {
            Title = PictureNodeText.Get("Picture.Save"), SuggestedFileName = suggested, DefaultExtension = "png",
            FileTypeChoices = [new FilePickerFileType("PNG") { Patterns = ["*.png"], MimeTypes = ["image/png"] }]
        });
        return file is null ? null : new(file.Name, file.OpenWriteAsync);
    }
}
