using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Avalonia.Data;
using Avalonia.Media;
using LiberaFx.Models.Appearance;
using Path = Avalonia.Controls.Shapes.Path;

namespace LiberaFx.Views.Controls;

public sealed class EditorIconView : Path
{
    public static readonly StyledProperty<EditorIcon> IconProperty =
        AvaloniaProperty.Register<EditorIconView, EditorIcon>(nameof(Icon));

    public EditorIcon Icon { get => GetValue(IconProperty); set => SetValue(IconProperty, value); }

    public EditorIconView()
    {
        Width = Height = 18;
        Stretch = Stretch.None;
        StrokeThickness = 1.65;
        StrokeLineCap = PenLineCap.Round;
        StrokeJoin = PenLineJoin.Round;
        IsHitTestVisible = false;
        // Below a value that a view sets: an icon on a picture keeps its colour when the colour scheme changes.
        this.Bind(StrokeProperty, this.GetResourceObservable("EffectForegroundBrush"), BindingPriority.Style);
        Data = IconButton.CreateGeometry(Icon);
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == IconProperty) Data = IconButton.CreateGeometry(Icon);
    }
}
