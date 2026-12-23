using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Assets;

namespace LiberaFx.Views.Assets;

/// <summary>#221: the columns above a list in details: a click orders the list, a drag of an edge changes a width.</summary>
public sealed class ResourceListHeader : Panel
{
    public static readonly StyledProperty<ResourceListViewModel?> ViewProperty =
        AvaloniaProperty.Register<ResourceListHeader, ResourceListViewModel?>(nameof(View));

    private const double EdgeWidth = 6;
    private readonly Button[] _titles = new Button[4];
    private readonly Thumb[] _edges = new Thumb[3];
    private ResourceListViewModel? _followed;

    public ResourceListHeader()
    {
        ClipToBounds = true;
        for (var index = 0; index < _titles.Length; index++)
        {
            var column = (ResourceListColumn)index;
            var title = _titles[index] = new Button
            {
                Name = "ResourceColumn" + column, Background = Brushes.Transparent, BorderThickness = default,
                MinHeight = 24, Padding = new Thickness(ResourceCell.Gap, 2), HorizontalContentAlignment = HorizontalAlignment.Left,
                VerticalContentAlignment = VerticalAlignment.Center
            };
            title.Click += (_, _) => View?.SortBy(column);
            Children.Add(title);
        }
        for (var index = 0; index < _edges.Length; index++)
        {
            var column = (ResourceListColumn)index;
            var edge = _edges[index] = new Thumb
            {
                Cursor = new Cursor(StandardCursorType.SizeWestEast),
                Template = new Avalonia.Controls.Templates.FuncControlTemplate<Thumb>((_, _) =>
                {
                    var line = new Border { Width = 1, Margin = new Thickness(0, 5), HorizontalAlignment = HorizontalAlignment.Center };
                    line.Bind(Border.BackgroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectBorderBrush"));
                    return new Border { Background = Brushes.Transparent, Child = line };
                })
            };
            edge.DragDelta += (_, e) => View?.SetColumnWidth(column, View.ColumnWidth(column) + e.Vector.X);
            Children.Add(edge);
        }
        MessageLocalization.Observe(this, static header => header.ShowTitles());
        ShowTitles();
    }

    public ResourceListViewModel? View { get => GetValue(ViewProperty); set => SetValue(ViewProperty, value); }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == ViewProperty) Follow(this.IsAttachedToVisualTree() ? View : null);
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        Follow(View);
    }

    // The view model lives as long as the editor: a closed window must not stay reachable through it.
    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        Follow(null);
        base.OnDetachedFromVisualTree(e);
    }

    private void Follow(ResourceListViewModel? view)
    {
        if (!ReferenceEquals(_followed, view))
        {
            if (_followed is not null) { _followed.LayoutChanged -= OnLayoutChanged; _followed.SortChanged -= OnSortChanged; }
            _followed = view;
            if (_followed is not null) { _followed.LayoutChanged += OnLayoutChanged; _followed.SortChanged += OnSortChanged; }
        }
        OnLayoutChanged(this, EventArgs.Empty);
        ShowTitles();
    }

    private void OnLayoutChanged(object? sender, EventArgs e)
    {
        IsVisible = View?.IsDetails == true;
        InvalidateMeasure();
        InvalidateArrange();
    }

    private void OnSortChanged(object? sender, EventArgs e) => ShowTitles();

    private void ShowTitles()
    {
        for (var index = 0; index < _titles.Length; index++)
        {
            var column = (ResourceListColumn)index;
            _titles[index].Content = LocalizationService.Shared.Get("Resources.Column" + column) +
                (View?.SortColumn == column ? View.SortDescending ? " ▼" : " ▲" : "");
        }
    }

    protected override Size MeasureOverride(Size availableSize)
    {
        foreach (var child in Children) child.Measure(availableSize);
        return new Size(0, _titles.Max(title => title.DesiredSize.Height));
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        if (View is not { } view) return finalSize;
        var start = 0.0;
        for (var index = 0; index < _titles.Length; index++)
        {
            var end = index == _titles.Length - 1 ? finalSize.Width : start + view.ColumnWidth((ResourceListColumn)index);
            _titles[index].Arrange(new Rect(start, 0, Math.Max(0, end - start), finalSize.Height));
            if (index < _edges.Length) _edges[index].Arrange(new Rect(end - EdgeWidth / 2, 0, EdgeWidth, finalSize.Height));
            start = end;
        }
        return finalSize;
    }
}
