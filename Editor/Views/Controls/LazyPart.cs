using Avalonia;
using Avalonia.Controls;
using Avalonia.Markup.Xaml.Templates;
using Avalonia.Metadata;

namespace LiberaFx.Views.Controls;

/// <summary>
/// A part of a view that is made when it is first shown (#364). A graph card has parts for every kind of node, and most
/// cards show few of them; a hidden control costs as much to make as a visible one.
/// </summary>
public sealed class LazyPart : Decorator
{
    public static readonly StyledProperty<bool> WhenProperty = AvaloniaProperty.Register<LazyPart, bool>(nameof(When));

    static LazyPart() => IsVisibleProperty.OverrideDefaultValue<LazyPart>(false);

    /// <summary>Whether the part is shown. It is made the first time that this is true, and stays.</summary>
    public bool When { get => GetValue(WhenProperty); set => SetValue(WhenProperty, value); }

    [Content, TemplateContent] public object? Part { get; set; }

    /// <summary>Set while this part was never shown and stands outside the tree.</summary>
    internal LazyParts? Waiting { get; set; }
    private LazyParts? _parts; // of the content

    private Control? _kept;
    private bool _held;

    /// <summary>Keeps the part out of the view for now, also when it was made before: to show many views one after another.</summary>
    public bool Held
    {
        get => _held;
        set
        {
            if (_held == value) return;
            _held = value;
            if (value) (_kept, Child) = (Child, null);
            else if (_kept is not null) (Child, _kept) = (_kept, null);
            else if (When) Make();
        }
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property != WhenProperty) return;
        if (When && DataContext is not null) Waiting?.Place(this);
        if (When) Make();
        IsVisible = When;
    }

    protected override void OnInitialized()
    {
        base.OnInitialized();
        if (When) Make();
    }

    protected override void OnDataContextChanged(EventArgs e)
    {
        base.OnDataContextChanged(e);
        if (When && DataContext is not null) Waiting?.Place(this);
        if (When) Make();
        _parts?.Give(DataContext);
    }

    // The bindings of this control can come before its content.
    private void Make()
    {
        // Without data the view is on its way out, and conditions like "not connected" become true: nothing is made for that.
        if (_held || Child is not null || Part is null || DataContext is null || TemplateContent.Load(Part)?.Result is not { } content) return;
        _parts = new LazyParts(content);
        Child = content;
        _parts.Give(DataContext);
    }
}
