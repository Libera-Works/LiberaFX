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

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property != WhenProperty) return;
        if (When) Make();
        IsVisible = When;
    }

    protected override void OnInitialized()
    {
        base.OnInitialized();
        if (When) Make();
    }

    // The bindings of this control can come before its content.
    private void Make()
    {
        if (Child is null && Part is not null) Child = TemplateContent.Load(Part)?.Result;
    }
}
