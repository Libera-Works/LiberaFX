using Avalonia;
using Avalonia.Controls;

namespace LiberaFx.Views.Controls;

/// <summary>
/// Keeps the parts of a view that were never shown out of its tree (#364): a control in the tree costs layout, styles and a place in the scene, also
/// when it is hidden and empty, and a graph card has about thirty of these. A part comes to its place among its neighbours when it is first shown.
/// </summary>
internal sealed class LazyParts
{
    private static readonly AttachedProperty<int> PlaceProperty = AvaloniaProperty.RegisterAttached<LazyParts, Control, int>("Place");
    private readonly List<(LazyPart Part, Panel Panel)> _waiting = [];

    /// <param name="content">Just made, not yet in a window and without data.</param>
    public LazyParts(Control content) => Collect(content);

    private void Collect(Control control)
    {
        if (control is Decorator { Child: { } child } and not LazyPart) Collect(child);
        if (control is not Panel panel) return;
        var children = panel.Children.ToArray();
        for (var index = 0; index < children.Length; index++)
        {
            if (children[index] is LazyPart part) _waiting.Add((part, panel));
            else Collect(children[index]);
        }
        if (!children.Any(item => item is LazyPart)) return;
        for (var index = 0; index < children.Length; index++) children[index].SetValue(PlaceProperty, index);
        panel.Children.RemoveAll(children.Where(item => item is LazyPart));
        foreach (var part in children.OfType<LazyPart>()) part.Waiting = this;
    }

    /// <summary>The parts that wait stand outside the tree, so the data does not come to them on its own.</summary>
    public void Give(object? data)
    {
        foreach (var (part, _) in _waiting.ToArray())
            if (ReferenceEquals(part.Waiting, this)) part.DataContext = data;
    }

    public void Place(LazyPart part)
    {
        var index = _waiting.FindIndex(item => ReferenceEquals(item.Part, part));
        var panel = _waiting[index].Panel;
        _waiting.RemoveAt(index);
        part.Waiting = null;
        var place = part.GetValue(PlaceProperty);
        panel.Children.Insert(panel.Children.TakeWhile(item => item.GetValue(PlaceProperty) < place).Count(), part);
        part.ClearValue(StyledElement.DataContextProperty);
    }
}

/// <summary>A stack whose <see cref="LazyPart"/>s are in the tree only once they were shown.</summary>
public sealed class LazyStackPanel : StackPanel
{
    private LazyParts? _parts;

    protected override Type StyleKeyOverride => typeof(StackPanel);

    protected override void OnInitialized()
    {
        base.OnInitialized();
        _parts ??= new LazyParts(this);
        _parts.Give(DataContext);
    }

    protected override void OnDataContextChanged(EventArgs e)
    {
        base.OnDataContextChanged(e);
        _parts?.Give(DataContext);
    }
}
