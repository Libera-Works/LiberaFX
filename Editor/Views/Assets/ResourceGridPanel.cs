using System.Collections.Specialized;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.VisualTree;

namespace LiberaFx.Views.Assets;

/// <summary>
/// #221: places items of one size in rows, from left to right, and makes controls only for the rows on screen, so a list
/// of thousands costs as much as the part one sees. A row that leaves the screen gives its controls to the next one.
/// </summary>
public sealed class ResourceGridPanel : VirtualizingPanel
{
    /// <summary>The smallest width of an item; the items of a row share its full width. NaN: one item in each row.</summary>
    public static readonly StyledProperty<double> ItemWidthProperty =
        AvaloniaProperty.Register<ResourceGridPanel, double>(nameof(ItemWidth), double.NaN);
    public static readonly StyledProperty<double> ItemHeightProperty =
        AvaloniaProperty.Register<ResourceGridPanel, double>(nameof(ItemHeight), 28);

    private readonly Dictionary<int, Control> _realized = [];
    private readonly Stack<Control> _free = [];
    private Rect _viewport;
    private bool _hasViewport;
    private double _width;

    static ResourceGridPanel() => AffectsMeasure<ResourceGridPanel>(ItemWidthProperty, ItemHeightProperty);

    public ResourceGridPanel() => EffectiveViewportChanged += OnEffectiveViewportChanged;

    public double ItemWidth { get => GetValue(ItemWidthProperty); set => SetValue(ItemWidthProperty, value); }
    public double ItemHeight { get => GetValue(ItemHeightProperty); set => SetValue(ItemHeightProperty, value); }

    /// <summary>The last items are on screen: a list that is read in parts can get its next part.</summary>
    public event EventHandler? EndShown;

    public int Columns { get; private set; } = 1;
    public int FirstVisibleIndex => Items.Count == 0 ? -1 : Math.Min(Items.Count - 1, VisibleRows().First * Columns);

    public double TopOf(int index) => index / Columns * ItemHeight;

    private (int First, int Last) VisibleRows()
    {
        // Before the first layout nothing is known about the screen: one row tells the rest.
        if (!_hasViewport) return (0, 0);
        if (_viewport.Height <= 0 || _viewport.Width <= 0) return (0, -1);
        return (Math.Max(0, (int)Math.Floor(_viewport.Top / ItemHeight)),
            Math.Max(0, (int)Math.Ceiling(_viewport.Bottom / ItemHeight) - 1));
    }

    private void OnEffectiveViewportChanged(object? sender, EffectiveViewportChangedEventArgs e)
    {
        var known = _hasViewport;
        var before = VisibleRows();
        _viewport = e.EffectiveViewport;
        _hasViewport = true;
        if (!known || before != VisibleRows()) InvalidateMeasure();
    }

    protected override Size MeasureOverride(Size availableSize)
    {
        _width = double.IsInfinity(availableSize.Width) ? Math.Max(_viewport.Width, 1) : availableSize.Width;
        Columns = double.IsNaN(ItemWidth) ? 1 : Math.Max(1, (int)(_width / ItemWidth));
        var count = Items.Count;
        var rows = (count + Columns - 1) / Columns;
        var (firstRow, lastRow) = VisibleRows();
        // A shorter list than before: the viewport moves after this layout, the last rows are what it will show.
        if (firstRow >= rows) (firstRow, lastRow) = (Math.Max(0, rows - 1 - (lastRow - firstRow)), rows - 1);
        var first = firstRow * Columns;
        var last = Math.Min(count, (lastRow + 1) * Columns) - 1;

        foreach (var (index, container) in _realized.ToArray())
            // The item with the keyboard focus stays, or the arrow keys would lose their place.
            if ((index < first || index > last) && !container.IsKeyboardFocusWithin) Recycle(index, container);
        for (var index = first; index <= last; index++)
            if (!_realized.ContainsKey(index)) Realize(index);

        var cell = new Size(_width / Columns, ItemHeight);
        foreach (var container in _realized.Values) container.Measure(cell);
        if (count > 0 && last == count - 1 && _hasViewport) EndShown?.Invoke(this, EventArgs.Empty);
        return new Size(_width, rows * ItemHeight);
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        foreach (var (index, container) in _realized) container.Arrange(RectOf(index));
        return finalSize;
    }

    private Rect RectOf(int index)
    {
        var width = _width / Columns;
        return new Rect(index % Columns * width, index / Columns * ItemHeight, width, ItemHeight);
    }

    private void Realize(int index)
    {
        var generator = ItemContainerGenerator!;
        var item = Items[index];
        // The lists here hold data, never controls, so every item needs a container and all containers are alike.
        generator.NeedsContainer(item, index, out var key);
        var reused = _free.TryPop(out var container);
        container ??= generator.CreateContainer(item, index, key);
        if (reused) container.SetCurrentValue(IsVisibleProperty, true);
        generator.PrepareItemContainer(container, item, index);
        if (!reused) AddInternalChild(container);
        _realized.Add(index, container);
        generator.ItemContainerPrepared(container, item, index);
    }

    private void Recycle(int index, Control container)
    {
        _realized.Remove(index);
        ItemContainerGenerator!.ClearItemContainer(container);
        container.SetCurrentValue(IsVisibleProperty, false);
        _free.Push(container);
    }

    protected override void OnItemsChanged(IReadOnlyList<object?> items, NotifyCollectionChangedEventArgs e)
    {
        switch (e.Action)
        {
            case NotifyCollectionChangedAction.Add:
                Shift(e.NewStartingIndex, e.NewItems!.Count);
                break;
            case NotifyCollectionChangedAction.Remove:
                Release(e.OldStartingIndex, e.OldItems!.Count);
                Shift(e.OldStartingIndex + e.OldItems.Count, -e.OldItems.Count);
                break;
            case NotifyCollectionChangedAction.Replace:
                Release(e.OldStartingIndex, e.OldItems!.Count);
                break;
            default:
                Release(0, int.MaxValue);
                break;
        }
        InvalidateMeasure();
    }

    private void Release(int start, int count)
    {
        foreach (var (index, container) in _realized.ToArray())
            if (index >= start && index - start < count) Recycle(index, container);
    }

    private void Shift(int start, int by)
    {
        var moved = _realized.Where(item => item.Key >= start).ToArray();
        foreach (var (index, _) in moved) _realized.Remove(index);
        foreach (var (index, container) in moved)
        {
            _realized.Add(index + by, container);
            ItemContainerGenerator!.ItemContainerIndexChanged(container, index, index + by);
        }
    }

    protected override Control? ScrollIntoView(int index)
    {
        if (index < 0 || index >= Items.Count || !IsEffectivelyVisible) return null;
        // The place of an item needs the number of columns and the height of the list as they are now.
        UpdateLayout();
        this.BringIntoView(RectOf(index));
        UpdateLayout();
        return ContainerFromIndex(index);
    }

    protected override Control? ContainerFromIndex(int index) => _realized.GetValueOrDefault(index);

    protected override int IndexFromContainer(Control container)
    {
        foreach (var (index, realized) in _realized) if (ReferenceEquals(realized, container)) return index;
        return -1;
    }

    protected override IEnumerable<Control>? GetRealizedContainers() => _realized.OrderBy(item => item.Key).Select(item => item.Value);

    protected override IInputElement? GetControl(NavigationDirection direction, IInputElement? from, bool wrap)
    {
        var count = Items.Count;
        if (count == 0) return null;
        var index = -1;
        for (var control = from as Visual; control is not null && index < 0; control = control.GetVisualParent())
            if (control is Control candidate) index = IndexFromContainer(candidate);
        var page = Math.Max(1, (int)(_viewport.Height / ItemHeight) - 1) * Columns;
        var target = direction switch
        {
            NavigationDirection.First => 0,
            NavigationDirection.Last => count - 1,
            _ when index < 0 => 0,
            NavigationDirection.Next => index + 1,
            NavigationDirection.Previous => index - 1,
            NavigationDirection.Left when Columns > 1 => index - 1,
            NavigationDirection.Right when Columns > 1 => index + 1,
            NavigationDirection.Up => index - Columns,
            NavigationDirection.Down => index / Columns == (count - 1) / Columns ? index : Math.Min(index + Columns, count - 1),
            NavigationDirection.PageUp => index - page < 0 ? index % Columns : index - page,
            NavigationDirection.PageDown => Math.Min(index + page, count - 1),
            _ => index
        };
        if (wrap) target = (target + count) % count;
        return target == index || target < 0 || target >= count ? null : ScrollIntoView(target);
    }
}
