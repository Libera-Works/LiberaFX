using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Controls.Templates;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Styling;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Assets;

namespace LiberaFx.Views.Assets;

/// <summary>#221: a list of resources in the form and size that <see cref="View"/> asks for.</summary>
public sealed class ResourceListBox : ListBox
{
    public static readonly StyledProperty<ResourceListViewModel?> ViewProperty =
        AvaloniaProperty.Register<ResourceListBox, ResourceListViewModel?>(nameof(View));

    private const double WheelStep = 4, ListItemWidth = 190;
    private readonly List<ResourceCell> _cells = [];
    private ResourceGridPanel? _panel;
    private ResourceListViewModel? _followed;
    private (int Index, double Below, double Offset)? _place;
    private bool _placing;

    protected override Type StyleKeyOverride => typeof(ListBox);

    public ResourceListBox()
    {
        this.Bind(FontSizeProperty, new DynamicResourceExtension("EditorBodyFontSize"));
        ScrollViewer.SetHorizontalScrollBarVisibility(this, ScrollBarVisibility.Disabled);
        Styles.Add(new Style(x => x.OfType<ListBoxItem>())
        {
            Setters =
            {
                new Setter(PaddingProperty, default(Thickness)),
                new Setter(MarginProperty, default(Thickness)),
                new Setter(MinHeightProperty, 0.0),
                new Setter(ContentControl.HorizontalContentAlignmentProperty, HorizontalAlignment.Stretch),
                new Setter(ContentControl.VerticalContentAlignmentProperty, VerticalAlignment.Stretch)
            }
        });
        ItemTemplate = new FuncDataTemplate<object>((_, _) =>
        {
            var cell = new ResourceCell(this);
            _cells.Add(cell);
            return cell;
        }, supportsRecycling: true);
        ItemsPanel = new FuncTemplate<Panel?>(() =>
        {
            _panel = new ResourceGridPanel();
            _panel.EndShown += (_, _) => Dispatcher.UIThread.Post(() => EndShown?.Invoke(this, EventArgs.Empty), DispatcherPriority.Background);
            Resize();
            return _panel;
        });
        // Ctrl and the wheel change the size, as in a file explorer; before the scroll viewer takes the wheel.
        AddHandler(PointerWheelChangedEvent, (_, e) =>
        {
            if (!e.KeyModifiers.HasFlag(KeyModifiers.Control) || View is not { } view) return;
            view.Size += Math.Sign(e.Delta.Y) * WheelStep;
            e.Handled = true;
        }, RoutingStrategies.Tunnel);
        MessageLocalization.Observe(this, static list => { foreach (var cell in list._cells) cell.ShowResource(); });
    }

    public ResourceListViewModel? View { get => GetValue(ViewProperty); set => SetValue(ViewProperty, value); }

    /// <summary>The end of the list is on screen.</summary>
    public event EventHandler? EndShown;

    internal double LineHeight => Math.Ceiling(FontSize * 1.4);

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == ViewProperty) Follow(this.IsAttachedToVisualTree() ? View : null);
        if (change.Property == ViewProperty || change.Property == FontSizeProperty) Resize();
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        Follow(View);
        Resize();
    }

    // The view model lives as long as the editor: a closed window must not stay reachable through it.
    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        Follow(null);
        base.OnDetachedFromVisualTree(e);
    }

    private void Follow(ResourceListViewModel? view)
    {
        if (ReferenceEquals(_followed, view)) return;
        if (_followed is not null) _followed.LayoutChanged -= OnLayoutChanged;
        _followed = view;
        if (_followed is not null) _followed.LayoutChanged += OnLayoutChanged;
    }

    private void OnLayoutChanged(object? sender, EventArgs e) => Resize();

    private void Resize()
    {
        if (View is not { } view || _panel is not { } panel) return;
        var side = view.PictureSide;
        var width = view.Form switch
        {
            ResourceListForm.List => ListItemWidth,
            ResourceListForm.Thumbnails => side + 2 * ResourceCell.Gap,
            _ => double.NaN
        };
        var height = view.Form == ResourceListForm.Thumbnails
            ? side + 2 * LineHeight + 3 * ResourceCell.Gap : Math.Max(side, LineHeight) + ResourceCell.Gap;
        if (!panel.ItemWidth.Equals(width) || panel.ItemHeight != height) KeepPlace(panel);
        panel.ItemWidth = width;
        panel.ItemHeight = height;
        foreach (var cell in _cells) cell.Refresh();
    }

    // A new size moves every item. The chosen one keeps its height on the screen, or else the one that was first. One drag of
    // the slider keeps to one item: taking a new one at each step would let the list creep away.
    private void KeepPlace(ResourceGridPanel panel)
    {
        if (_placing || Scroll is not { } scroll || panel.FirstVisibleIndex < 0) return;
        if (_place is not { } place || place.Offset != scroll.Offset.Y || place.Index >= ItemCount)
        {
            var index = SelectedIndex >= 0 && ContainerFromIndex(SelectedIndex) is not null ? SelectedIndex : panel.FirstVisibleIndex;
            _place = place = (index, Math.Max(0, panel.TopOf(index) - scroll.Offset.Y), scroll.Offset.Y);
        }
        _placing = true;
        Dispatcher.UIThread.Post(() =>
        {
            _placing = false;
            if (place.Index >= ItemCount) return;
            UpdateLayout();
            scroll.Offset = new Vector(0, Math.Clamp(panel.TopOf(place.Index) - place.Below, 0, Math.Max(0, scroll.Extent.Height - scroll.Viewport.Height)));
            _place = place with { Offset = scroll.Offset.Y };
        }, DispatcherPriority.Loaded);
    }

    protected override void PrepareContainerForItemOverride(Control container, object? item, int index)
    {
        base.PrepareContainerForItemOverride(container, item, index);
        AutomationProperties.SetName(container, ResourceListRow.From(item).Name);
    }
}
