using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.VisualTree;
using LiberaFx.Services.Assets;
using LiberaFx.ViewModels.Assets;

namespace LiberaFx.Views.Assets;

// The small picture of the resource in its DataContext, from the list that it stands in (IResourceThumbnails).
// EffectiveViewport includes clipping by the list's ScrollViewer. Realized but
// offscreen virtualization buffers must not initiate engine asset requests.
public sealed class ResourceThumbnail : Image
{
    private const int SmallWidth = 96, FullWidth = 256;
    private Rect _viewport;
    private IDisposable? _subscription;
    private Bitmap? _bitmap;
    private bool _attached;
    private int _shown;
    private double _side = 48;

    public ResourceThumbnail()
    {
        Width = Height = _side;
        Stretch = Stretch.Uniform;
        DataContextChanged += (_, _) => { Release(); Observe(); };
        EffectiveViewportChanged += (_, e) => { _viewport = e.EffectiveViewport; Observe(); };
        AttachedToVisualTree += (_, _) => { _attached = true; Observe(); };
        DetachedFromVisualTree += (_, _) => { _attached = false; _viewport = default; Release(); };
    }

    public double Side
    {
        get => _side;
        set
        {
            if (_side == value) return;
            var width = DecodeWidth;
            _side = value;
            Width = Height = value;
            // A picture that was made small is made again when it is shown large.
            if (DecodeWidth > width && _subscription is not null) { Release(); Observe(); }
        }
    }

    private int DecodeWidth => _side * (TopLevel.GetTopLevel(this)?.RenderScaling ?? 1) <= SmallWidth ? SmallWidth : FullWidth;

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == IsVisibleProperty) Observe();
    }

    private void Observe()
    {
        if (!_attached || !IsEffectivelyVisible || !_viewport.Intersects(new Rect(Bounds.Size)))
        { Release(); return; }
        if (_subscription is not null || DataContext is not { } resource) return;
        var list = this.GetVisualAncestors().OfType<Control>().Select(control => control.DataContext)
            .OfType<IResourceThumbnails>().FirstOrDefault();
        _subscription = list?.ObserveVisibleThumbnail(resource, image => _ = ShowAsync(image));
    }

    private async Task ShowAsync(EngineAssetThumbnail image)
    {
        var shown = ++_shown;
        var width = Math.Min(DecodeWidth, image.Width);
        Bitmap bitmap;
        try
        {
            // Decoding on the UI thread would stop the scrolling for each picture that comes into view.
            bitmap = await Task.Run(() =>
            {
                using var stream = new MemoryStream(image.Image, writable: false);
                return Bitmap.DecodeToWidth(stream, width);
            });
        }
        catch (Exception error) when (error is ArgumentException or InvalidOperationException or IOException)
        { return; } // not a picture after all: the icon of its kind stays
        if (shown != _shown) { bitmap.Dispose(); return; }
        Source = bitmap;
        _bitmap?.Dispose();
        _bitmap = bitmap;
    }

    private void Release()
    {
        _shown++;
        _subscription?.Dispose(); _subscription = null;
        Source = null;
        _bitmap?.Dispose(); _bitmap = null;
    }
}
