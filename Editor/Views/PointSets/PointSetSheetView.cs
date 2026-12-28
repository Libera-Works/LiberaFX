using LiberaFx.ViewModels.Graph;
using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Services.PointSets;

namespace LiberaFx.Views.PointSets;

// A spreadsheet of one Point Set domain: a row per element, a column per attribute (type in the header).
// Only the visible rows are drawn, so a million points scroll freely. Editable columns (a Procedural Spline's
// knots) take a value: double-click a cell, type, Enter (Escape cancels).
public sealed class PointSetSheetView : DockPanel
{
    private readonly PointSetSheetCanvas _canvas = new();
    private readonly ScrollBar _scroll = new() { Orientation = Orientation.Vertical, Minimum = 0, SmallChange = 1, LargeChange = 20 };
    private readonly TextBox _editor = new()
    {
        Name = "PointSetCellEditor", IsVisible = false, Padding = new Thickness(4, 0), MinHeight = 0,
        HorizontalAlignment = HorizontalAlignment.Left, VerticalAlignment = VerticalAlignment.Top, FontSize = 11,
    };
    private (int Row, PointSetColumn Column, int Lane)? _editing;

    public PointSetSheetView()
    {
        SetDock(_scroll, Avalonia.Controls.Dock.Right);
        Children.Add(_scroll);
        var cells = new Grid();
        cells.Children.Add(_canvas);
        cells.Children.Add(_editor);
        Children.Add(new ScrollViewer
        {
            HorizontalScrollBarVisibility = ScrollBarVisibility.Auto,
            VerticalScrollBarVisibility = ScrollBarVisibility.Disabled,
            Content = cells,
        });
        _canvas.EditRequested += BeginEdit;
        _editor.KeyDown += (_, e) =>
        {
            if (e.Key == Key.Enter) { EndEdit(true); e.Handled = true; }
            else if (e.Key == Key.Escape) { EndEdit(false); e.Handled = true; }
        };
        _editor.LostFocus += (_, _) => EndEdit(true);
        _scroll.ValueChanged += (_, e) => _canvas.FirstRow = (int)e.NewValue;
        _canvas.Scrolled += delta => _scroll.Value = Math.Clamp(_scroll.Value + delta, 0, _scroll.Maximum);
        _canvas.SelectionChanged += () => SelectionChanged?.Invoke();
        _canvas.SizeChanged += (_, _) => UpdateScroll();
    }

    public event Action? SelectionChanged;
    // An edited cell: the row, the column, the lane and the typed value.
    public event Action<int, PointSetColumn, int, float>? CellEdited;
    public IReadOnlySet<int> Selection => _canvas.Selected;

    public void Show(IPointSetSheetSource? table, PointSetDomain domain, bool keepView = false)
    {
        EndEdit(false);
        var first = _scroll.Value;
        var selection = _canvas.Selected.ToArray();
        _canvas.Show(table, domain);
        UpdateScroll();
        if (!keepView) { _scroll.Value = 0; return; }
        _scroll.Value = Math.Clamp(first, 0, _scroll.Maximum);
        _canvas.FirstRow = (int)_scroll.Value;
        _canvas.SetSelection(selection);
    }

    // Starts editing a cell (a double-click, or tests): the editor sits over the lane.
    internal void BeginEdit(int row, PointSetColumn column, int lane)
    {
        if (!_canvas.CanEdit(column) || row < 0 || row >= _canvas.RowCount) return;
        if (row < _canvas.FirstRow || row >= _canvas.FirstRow + _canvas.VisibleRows)
            _scroll.Value = Math.Clamp(row - _canvas.VisibleRows / 2, 0, _scroll.Maximum);
        _editing = (row, column, lane);
        var cell = _canvas.CellRect(row, column, lane);
        _editor.Margin = new Thickness(cell.X, cell.Y, 0, 0);
        _editor.Width = cell.Width;
        _editor.Height = cell.Height;
        _editor.Text = _canvas.CellText(row, column, lane);
        _editor.IsVisible = true;
        _editor.Focus();
        _editor.SelectAll();
    }

    internal TextBox Editor => _editor;

    internal void EndEdit(bool commit)
    {
        if (_editing is not { } editing) return;
        _editing = null;
        _editor.IsVisible = false;
        if (commit && float.TryParse(_editor.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var value) && float.IsFinite(value))
            CellEdited?.Invoke(editing.Row, editing.Column, editing.Lane, value);
    }

    // Select rows from outside (a pick in the 3D view) and scroll the first into view.
    public void Select(IEnumerable<int> rows)
    {
        _canvas.SetSelection(rows);
        if (_canvas.Selected.Count == 0) return;
        var first = _canvas.Selected.Min();
        if (first < _scroll.Value || first >= _scroll.Value + _canvas.VisibleRows - 1)
            _scroll.Value = Math.Clamp(first - _canvas.VisibleRows / 2, 0, _scroll.Maximum);
    }

    private void UpdateScroll()
    {
        _scroll.Maximum = Math.Max(0, _canvas.RowCount - _canvas.VisibleRows + 1);
        _scroll.ViewportSize = Math.Max(1, _canvas.VisibleRows);
    }
}

internal sealed class PointSetSheetCanvas : Control
{
    internal const double RowHeight = 20, HeaderHeight = 40, IndexWidth = 70, LaneWidth = 62;
    private static readonly Typeface Font = new("Consolas");
    private IPointSetSheetSource? _table;
    private PointSetDomain _domain;
    private int _firstRow, _anchor = -1;
    private readonly HashSet<int> _selected = [];

    public event Action? SelectionChanged;
    public event Action<int>? Scrolled;
    public event Action<int, PointSetColumn, int>? EditRequested;
    public IReadOnlySet<int> Selected => _selected;
    public int RowCount => _table?.Count(_domain) ?? 0;
    public int VisibleRows => Math.Max(1, (int)((Bounds.Height - HeaderHeight) / RowHeight));
    public int FirstRow { get => _firstRow; set { _firstRow = Math.Max(0, value); InvalidateVisual(); } }

    public PointSetSheetCanvas() { ClipToBounds = true; Focusable = true; }

    public bool CanEdit(PointSetColumn column) => _table?.IsEditable(_domain, column) == true;

    // Where a lane of a cell is drawn, in canvas coordinates.
    public Rect CellRect(int row, PointSetColumn column, int lane)
    {
        var x = IndexWidth;
        foreach (var item in _table?.ColumnsFor(_domain) ?? [])
        {
            if (item == column) break;
            x += item.Width * LaneWidth;
        }
        return new Rect(x + lane * LaneWidth, HeaderHeight + (row - _firstRow) * RowHeight, LaneWidth, RowHeight);
    }

    public string CellText(int row, PointSetColumn column, int lane) =>
        _table is null ? "" : NumberText.Show(_table.Values(_domain, row, column)[lane], CultureInfo.InvariantCulture, whole: column.Type.StartsWith("UInt", StringComparison.Ordinal));

    public void Show(IPointSetSheetSource? table, PointSetDomain domain)
    {
        _table = table; _domain = domain; _firstRow = 0; _anchor = -1; _selected.Clear();
        var lanes = (table?.ColumnsFor(domain) ?? PointSetPreviewTable.Columns(domain)).Sum(column => column.Width);
        Width = IndexWidth + lanes * LaneWidth + 8;
        InvalidateVisual();
    }

    public void SetSelection(IEnumerable<int> rows)
    {
        _selected.Clear();
        foreach (var row in rows) if (row >= 0 && row < RowCount) _selected.Add(row);
        InvalidateVisual();
    }

    public override void Render(DrawingContext context)
    {
        base.Render(context);
        context.FillRectangle(new SolidColorBrush(Color.FromRgb(24, 26, 32)), new Rect(Bounds.Size));
        if (_table is null) return;
        var text = new SolidColorBrush(Color.FromRgb(220, 224, 232));
        var dim = new SolidColorBrush(Color.FromRgb(140, 148, 165));
        var line = new Pen(new SolidColorBrush(Color.FromRgb(48, 52, 62)), 1);
        var columns = _table.ColumnsFor(_domain);
        context.FillRectangle(new SolidColorBrush(Color.FromRgb(34, 37, 46)), new Rect(0, 0, Bounds.Width, HeaderHeight));
        Draw(context, "#", 6, 4, text, 12);
        var x = IndexWidth;
        foreach (var column in columns)
        {
            var width = column.Width * LaneWidth;
            Draw(context, column.Name, x + 6, 4, text, 12);
            Draw(context, column.Type, x + 6, 21, dim, 10);
            context.DrawLine(line, new Point(x, 0), new Point(x, Bounds.Height));
            x += width;
        }
        context.DrawLine(line, new Point(0, HeaderHeight), new Point(Bounds.Width, HeaderHeight));
        var selection = new SolidColorBrush(Color.FromArgb(90, 255, 176, 32));
        var editable = new SolidColorBrush(Color.FromArgb(28, 120, 170, 255));
        x = IndexWidth;
        foreach (var column in columns)
        {
            if (_table.IsEditable(_domain, column))
                context.FillRectangle(editable, new Rect(x, HeaderHeight, column.Width * LaneWidth, Bounds.Height - HeaderHeight));
            x += column.Width * LaneWidth;
        }
        var last = Math.Min(RowCount, _firstRow + VisibleRows + 1);
        for (var row = _firstRow; row < last; row++)
        {
            var y = HeaderHeight + (row - _firstRow) * RowHeight;
            if (_selected.Contains(row)) context.FillRectangle(selection, new Rect(0, y, Bounds.Width, RowHeight));
            Draw(context, row.ToString(CultureInfo.InvariantCulture), 6, y + 3, dim, 11);
            x = IndexWidth;
            foreach (var column in columns)
            {
                var values = _table.Values(_domain, row, column);
                var integer = column.Type.StartsWith("UInt", StringComparison.Ordinal);
                for (var lane = 0; lane < values.Length; lane++)
                    Draw(context, integer ? ((long)values[lane]).ToString(CultureInfo.InvariantCulture)
                        : values[lane].ToString("0.000", CultureInfo.InvariantCulture), x + 6 + lane * LaneWidth, y + 3, text, 11);
                x += column.Width * LaneWidth;
            }
        }
    }

    private static void Draw(DrawingContext context, string value, double x, double y, IBrush brush, double size) =>
        context.DrawText(new FormattedText(value, CultureInfo.InvariantCulture, FlowDirection.LeftToRight, Font, size, brush), new Point(x, y));

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        Focus();
        var position = e.GetPosition(this);
        if (position.Y < HeaderHeight) return;
        var row = _firstRow + (int)((position.Y - HeaderHeight) / RowHeight);
        if (row >= RowCount) return;
        if (e.KeyModifiers.HasFlag(KeyModifiers.Shift) && _anchor >= 0)
        {
            _selected.Clear();
            for (var index = Math.Min(_anchor, row); index <= Math.Max(_anchor, row); index++) _selected.Add(index);
        }
        else if (e.KeyModifiers.HasFlag(KeyModifiers.Control))
        {
            if (!_selected.Remove(row)) _selected.Add(row);
            _anchor = row;
        }
        else
        {
            _selected.Clear(); _selected.Add(row); _anchor = row;
        }
        InvalidateVisual();
        SelectionChanged?.Invoke();
        e.Handled = true;
    }

    protected override void OnDoubleTapped(TappedEventArgs e)
    {
        base.OnDoubleTapped(e);
        if (_table is null) return;
        var position = e.GetPosition(this);
        if (position.Y < HeaderHeight) return;
        var row = _firstRow + (int)((position.Y - HeaderHeight) / RowHeight);
        var x = IndexWidth;
        foreach (var column in _table.ColumnsFor(_domain))
        {
            var width = column.Width * LaneWidth;
            if (position.X >= x && position.X < x + width)
            {
                if (_table.IsEditable(_domain, column)) EditRequested?.Invoke(row, column, (int)((position.X - x) / LaneWidth));
                e.Handled = true;
                return;
            }
            x += width;
        }
    }

    protected override void OnPointerWheelChanged(PointerWheelEventArgs e)
    {
        base.OnPointerWheelChanged(e);
        Scrolled?.Invoke(-(int)Math.Round(e.Delta.Y * 3));
        e.Handled = true;
    }
}
