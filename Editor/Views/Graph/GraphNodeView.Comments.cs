using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Documents;
using Avalonia.Controls.Primitives;
using Avalonia.Data;
using Avalonia.Input;
using Avalonia.Threading;
using Avalonia.LogicalTree;
using Avalonia.VisualTree;
using Avalonia.Media.Imaging;
using Avalonia.Platform.Storage;
using Avalonia.Interactivity;
using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Figures;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Graph;

public partial class GraphNodeView : UserControl
{
    // The parts of a comment: a card of another kind does not have them (LazyPart). The fields that are generated from
    // the names in the markup are null for the same reason: use these.
    private TextBox SourceBox => Part<TextBox>("CommentSource")!;
    private CommentMarkupView FormattedText => Part<CommentMarkupView>("CommentPreview")!;
    private IconButton EditButton => Part<IconButton>("EditCommentButton")!;
    private Grid TextArea => Part<Grid>("CommentBody")!;
    private Image PictureView => Part<Image>("EmbeddedImage")!;
    private CommentFigureView? FigureView => Part<CommentFigureView>("Figures");
    private TextBlock PictureStatus => Part<TextBlock>("ImageStatus")!;

    /// <summary>A named part of this card; null while the card does not have it.</summary>
    internal T? Part<T>(string name) where T : Control =>
        this.GetLogicalDescendants().OfType<T>().FirstOrDefault(part => part.Name == name);

    private void DetachImageNode()
    {
        if (_imageNode is null) return;
        _imageNode.PropertyChanged -= OnImageNodeChanged;
        _imageNode = null;
        PictureView.Source = null;
        FigureView?.Show([]);
        _figure = "";
        _commentBitmap?.Dispose();
        _commentBitmap = null;
    }

    private void OnImageNodeChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphNodeViewModel.Parameters))
        {
            UpdateCommentImage();
            UpdateCommentBody();
            UpdateCommentFont();
        }
    }

    // A comment's own font and size, or Settings → Appearance (the EditorComment* resources).
    private void UpdateCommentFont()
    {
        if (_imageNode is not { } node) return;
        foreach (var control in new Control[] { SourceBox, FormattedText })
        {
            if (string.IsNullOrWhiteSpace(node.CommentFontFamily))
                control.Bind(TextElement.FontFamilyProperty, control.GetResourceObservable("EditorCommentFontFamily"));
            else
                control.SetValue(TextElement.FontFamilyProperty, new Avalonia.Media.FontFamily(node.CommentFontFamily));
            if (node.CommentFontSize > 0)
                control.SetValue(TextElement.FontSizeProperty, node.CommentFontSize);
            else
                control.Bind(TextElement.FontSizeProperty, control.GetResourceObservable("EditorCommentFontSize"));
        }
    }

    private void UpdateCommentBody()
    {
        var formatted = _imageNode?.HasFormattedComment == true;
        SourceBox.IsVisible = !formatted || _editingComment;
        FormattedText.IsVisible = formatted && !_editingComment;
        EditButton.Icon = _editingComment ? Models.Appearance.EditorIcon.Check : Models.Appearance.EditorIcon.Settings;
    }

    internal bool IsBlankCommentArea(PointerEventArgs e)
    {
        if (DataContext is not GraphNodeViewModel { IsComment: true } ||
            !new Rect(TextArea.Bounds.Size).Contains(e.GetPosition(TextArea)) ||
            e.Source is not Visual source ||
            source.GetSelfAndVisualAncestors().Any(visual => visual is ScrollBar or CheckBox))
        {
            return false;
        }

        if (SourceBox.IsVisible && SourceBox.FindDescendantOfType<Avalonia.Controls.Presenters.TextPresenter>() is { } text &&
            !string.IsNullOrWhiteSpace(SourceBox.Text))
        {
            return !text.TextLayout.HitTestPoint(e.GetPosition(text)).IsInside;
        }

        return !FormattedText.IsVisible ||
            !source.GetSelfAndVisualAncestors().TakeWhile(visual => visual != FormattedText)
                .OfType<TextBlock>().Any(label => label.TextLayout.HitTestPoint(e.GetPosition(label)).IsInside);
    }

    internal bool ShouldFocusGraphOnBlankComment(PointerPressedEventArgs e) =>
        DataContext is GraphNodeViewModel { IsComment: true } && !_editingComment && SourceBox.IsVisible && !string.IsNullOrWhiteSpace(SourceBox.Text) &&
        IsBlankCommentArea(e);

    internal bool TryScrollComment(PointerWheelEventArgs e)
    {
        if (DataContext is not GraphNodeViewModel { IsComment: true } ||
            !new Rect(TextArea.Bounds.Size).Contains(e.GetPosition(TextArea)))
        {
            return false;
        }

        var viewer = SourceBox.IsVisible ? SourceBox.FindDescendantOfType<ScrollViewer>()
            : FormattedText.Content as ScrollViewer;
        if (viewer is null || viewer.Extent.Height <= viewer.Viewport.Height)
        {
            return false;
        }

        viewer.Offset = new Vector(viewer.Offset.X,
            Math.Clamp(viewer.Offset.Y - e.Delta.Y * 48, 0, viewer.Extent.Height - viewer.Viewport.Height));
        return true;
    }

    private void OnEditCommentClick(object? sender, RoutedEventArgs e)
    {
        if (_editingComment && _imageNode is { } node) node.CommentText = SourceBox.Text ?? "";
        _editingComment = !_editingComment;
        UpdateCommentBody();
        if (_editingComment) SourceBox.Focus();
        e.Handled = true;
    }

    private void OnCommentTaskChanged(object? sender, CommentTaskChangedEventArgs e)
    {
        if (_imageNode is not { CommentStyle: CommentFormat.Markdown } node ||
            !node.Workspace.Nodes.Contains(node) || node.CommentText != e.Source || e.Offset < 0) return;
        node.CommentText = CommentMarkup.ToggleTask(e.Source, e.Offset, e.Value);
    }

    private void OnLanguageChanged(object? sender, EventArgs e)
    {
        if (_imageStatusKey is { } key)
            PictureStatus.Text = LocalizationService.Shared.Get(key);
    }

    private void SetImageStatus(string? key, string? externalMessage = null)
    {
        _imageStatusKey = key;
        PictureStatus.Text = key is null
            ? externalMessage ?? ""
            : LocalizationService.Shared.Get(key);
    }

    private void SetImageError(Exception exception)
    {
        var key = exception.Message switch
        {
            "Image exceeds 16 MiB." => "Panels.CommentImageSourceTooLarge",
            "Choose a PNG or JPEG image no larger than 8192 x 8192 pixels." => "Panels.CommentImageInvalid",
            "Image could not be prepared for embedding." => "Panels.CommentImagePrepareFailed",
            "Image could not be reduced to the embedding limit." => "Panels.CommentImageOptimizeFailed",
            _ => null
        };
        SetImageStatus(key, exception.Message);
    }

    private void UpdateCommentImage()
    {
        PictureView.Source = null;
        _commentBitmap?.Dispose();
        _commentBitmap = null;
        SetImageStatus(null);
        UpdateCommentFigure();
        var definition = _imageNode?.Definition.Parameters.FirstOrDefault(item => item.Id == "image");
        var value = definition is null ? null : _imageNode!.GetParameterValue(definition).GetString();
        if (string.IsNullOrEmpty(value)) return;
        try
        {
            using var stream = new MemoryStream(Convert.FromBase64String(value), false);
            var bitmap = new Bitmap(stream);
            if (bitmap.PixelSize.Width > 4096 || bitmap.PixelSize.Height > 4096)
            {
                bitmap.Dispose();
                SetImageStatus("Panels.CommentImageDisplayTooLarge");
                return;
            }
            _commentBitmap = bitmap;
            PictureView.Source = bitmap;
        }
        catch (Exception ex) when (ex is FormatException or ArgumentException or IOException or InvalidDataException or
                                   InvalidOperationException or NotSupportedException)
        {
            SetImageStatus("Panels.CommentImageDecodeFailed");
        }
    }

    private string _figure = "";

    // #362: the figures are data. A text that is none, from a file that was edited by hand, says why.
    private void UpdateCommentFigure()
    {
        var text = _imageNode?.Parameters?.FirstOrDefault(item => item.Id == CommentFigure.ParameterId)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString()! : "";
        if (text == _figure) return;
        _figure = text;
        try
        {
            var figures = CommentFigure.Parse(text);
            (figures.Count > 0 ? FigureView ?? MakeFigureView() : FigureView)?.Show(figures);
        }
        catch (InvalidDataException error)
        {
            FigureView?.Show([]);
            SetImageStatus(null, error.Message);
        }
    }

    // Most comments have no figure, and a control costs time in each card. A LazyPart hears of a new figure later than this view does.
    private CommentFigureView MakeFigureView()
    {
        var view = new CommentFigureView { Name = "Figures", VerticalAlignment = Avalonia.Layout.VerticalAlignment.Top, IsHitTestVisible = false };
        view.Bind(WidthProperty, new Binding(nameof(GraphNodeViewModel.CommentPictureWidth)));
        view.Bind(AutomationProperties.NameProperty, view.GetResourceObservable("Text.Comments.Figure"));
        Part<DockPanel>("CommentPictures")!.Children.Add(view);
        return view;
    }

    private async void OnMakeFigureClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not GraphNodeViewModel { IsComment: true } node) return;
        var figures = await FrameFigures.OfAsync(FrameFigures.Inside(node.Workspace.CreateCurrentSnapshot(), node.Id, node.CommentWidth, node.CommentHeight));
        if (!ReferenceEquals(DataContext, node) || !node.Workspace.Nodes.Contains(node)) return; // the graph was left while the points were made
        if (figures.Count == 0) SetImageStatus("Comments.NothingToDraw");
        else node.Workspace.SetParameter(node, CommentFigure.ParameterId, CommentFigure.ToValue(figures));
    }

    private async void OnAddImageClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not GraphNodeViewModel { IsComment: true } node ||
            TopLevel.GetTopLevel(this) is not { } top) return;
        try
        {
            var files = await top.StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
            {
                Title = LocalizationService.Shared.Get("Panels.ChooseCommentImage"),
                AllowMultiple = false,
                FileTypeFilter = [new FilePickerFileType(LocalizationService.Shared.Get("Panels.PngOrJpeg")) { Patterns = ["*.png", "*.jpg", "*.jpeg"] }]
            });
            if (files.Count == 0) return;
            using var file = files[0];
            await AddCommentImageAsync(node, file);
        }
        catch (OperationCanceledException) { } // the picker or the import was cancelled
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException or
                                   ArgumentException or InvalidOperationException or NotSupportedException)
        {
            if (ReferenceEquals(DataContext, node)) SetImageError(ex);
        }
    }

    private async Task AddCommentImageAsync(GraphNodeViewModel node, IStorageFile file)
    {
        try
        {
            await using var input = await file.OpenReadAsync();
            using var buffer = new MemoryStream();
            var chunk = new byte[16384];
            int count;
            while ((count = await input.ReadAsync(chunk)) > 0)
            {
                if (buffer.Length + count > CommentImage.MaximumSourceBytes)
                    throw new InvalidDataException("Image exceeds 16 MiB.");
                buffer.Write(chunk, 0, count);
            }
            var data = buffer.ToArray();
            if (!CommentImage.IsValidSource(data, out var width, out var height))
                throw new InvalidDataException("Choose a PNG or JPEG image no larger than 8192 x 8192 pixels.");
            var optimized = data.Length > CommentImage.MaximumBytes || width > 4096 || height > 4096;
            if (optimized) data = OptimizeCommentImage(data, width, height);
            else
            {
                buffer.Position = 0;
                using var bitmap = new Bitmap(buffer);
            }
            var value = JsonSerializer.SerializeToElement(Convert.ToBase64String(data));
            if (!NodeParameter.IsValidValue("commentImage", value))
                throw new InvalidDataException("Image could not be prepared for embedding.");
            if (ReferenceEquals(DataContext, node) && node.Workspace.Nodes.Contains(node))
            {
                node.Workspace.SetParameter(node, "image", value);
                if (optimized) SetImageStatus("Panels.CommentImageOptimized");
            }
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException or
                                   ArgumentException or InvalidOperationException or NotSupportedException)
        {
            if (ReferenceEquals(DataContext, node)) SetImageError(ex);
        }
    }

    private static byte[] OptimizeCommentImage(byte[] source, int width, int height)
    {
        var png = source.AsSpan().StartsWith(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 });
        foreach (var size in new[] { 1024, 768, 512, 256 })
        {
            using var input = new MemoryStream(source, false);
            using var bitmap = width >= height
                ? Bitmap.DecodeToWidth(input, Math.Min(size, width), BitmapInterpolationMode.HighQuality)
                : Bitmap.DecodeToHeight(input, Math.Min(size, height), BitmapInterpolationMode.HighQuality);
            using var output = new MemoryStream();
            bitmap.Save(output, png ? PngBitmapEncoderOptions.Default : JpegBitmapEncoderOptions.Default);
            if (output.Length <= CommentImage.MaximumBytes) return output.ToArray();
        }
        throw new InvalidDataException("Image could not be reduced to the embedding limit.");
    }

    private void OnRemoveImageClick(object? sender, RoutedEventArgs e)
    {
        // One step of Undo takes one thing away: the image, and without one the figure.
        if (DataContext is GraphNodeViewModel { IsComment: true } node)
            node.Workspace.SetParameter(node, HasImage(node) ? "image" : CommentFigure.ParameterId, JsonSerializer.SerializeToElement(""));
    }

    private static bool HasImage(GraphNodeViewModel node) =>
        node.Parameters?.FirstOrDefault(item => item.Id == "image")?.Value is { ValueKind: JsonValueKind.String } image && image.GetString()!.Length > 0;
}
