using Avalonia;
using Avalonia.Controls;
using LiberaFx.Services.CardPictures;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>#363: one small picture of what a card refers to, with its name.</summary>
public sealed partial class ReferencePictureView : UserControl
{
    public ReferencePictureView() => InitializeComponent();
}

/// <summary>#363: the picture of a Point Set on a card that is built in code. It follows the points while it is in the view.</summary>
internal sealed class PointSetPicture : Decorator
{
    private readonly Func<ReferencedResource?> _find;
    private readonly bool _named;
    private ReferencePictures? _pictures;

    /// <summary>The button that folds the parent of the picture, when there is one.</summary>
    public Avalonia.Controls.Primitives.ToggleButton? Fold { get; set; }


    /// <param name="find">The Point Set that is chosen now; null hides the picture.</param>
    /// <param name="named">With the name below it.</param>
    public PointSetPicture(Func<ReferencedResource?> find, bool named = true) => (_find, _named) = (find, named);

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        _pictures = new();
        _pictures.Changed += Refresh;
        Refresh();
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        _pictures?.Dispose();
        _pictures = null;
        base.OnDetachedFromVisualTree(e);
    }

    /// <summary>After another choice.</summary>
    public void Refresh()
    {
        if (_pictures is null) return;
        var found = _find();
        IsVisible = found is not null;
        if (found is null) return;
        if (Child is not ReferencePictureView { DataContext: CardReference shown } || !shown.Follow(found))
            Child = new ReferencePictureView { DataContext = shown = new CardReference(found, isOwn: !_named) };
        _pictures.Ask([found]);
        if (_pictures.Get(found) is { } picture) shown.Show(picture.Picture, picture.Problem);
    }
}
