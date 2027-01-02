using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Procedural;

namespace LiberaFx.Views.PointSets;

// Inspects one Point Set: the spreadsheet of a domain (points or triangles) beside a 3D view.
// Selecting rows marks them in 3D; clicking the mesh selects the triangle or its nearest point.
// A Procedural Spline (#105) shows knots and segments instead, and edits its knots: type in the sheet, drag knots
// and handles in 3D, add or delete knots. Each edit is written back to the node (one undo step) through setKnots.
public sealed class PointSetViewerWindow : Window
{
    private readonly ProceduralMeshPreviewView _viewport = new() { Name = "PointSetViewport", ShowPoints = true };
    private readonly PointSetSheetView _sheet = new() { Name = "PointSetSheet" };
    private readonly ComboBox _domain = new() { Name = "PointSetDomain", Width = 160 };
    private readonly NumericUpDown _time = new() { Name = "PointSetTime", Width = 120, Minimum = 0, Maximum = 600, Increment = .1m, FormatString = "0.00" };
    private readonly TextBlock _summary = new() { Name = "PointSetSummary", VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(12, 0) };
    private GraphNodeSnapshot _model;
    private readonly CurvePreviewView _curveView = new() { Name = "PointSetCurveView" };
    private readonly Button _addKnot = new() { Name = "PointSetAddKnot" };
    private readonly Button _deleteKnots = new() { Name = "PointSetDeleteKnots" };
    private readonly Action<string>? _setKnots;
    private CurvePreviewTable? _dragBase;
    private readonly string _name;
    private readonly Services.Preview.PreviewAssetStore? _assets;
    private CancellationTokenSource? _loading;
    private Func<string> _summaryText = static () => "";
    private bool _writingTexts;

    public PointSetViewerWindow(string name, GraphNodeSnapshot model, Services.Preview.PreviewAssetStore? assets = null,
        PointSetWeighting? weighting = null, Action<string>? setKnots = null, byte[]? attributeRule = null)
    {
        IsCurve = ShowsCurve(model);
        _name = name; _model = model; _assets = assets; _weighting = weighting; _setKnots = setKnots; _attributeRule = attributeRule;
        Width = 1280; Height = 760; MinWidth = 720; MinHeight = 400;
        var domainTitle = new TextBlock { VerticalAlignment = VerticalAlignment.Center };
        var timeTitle = new TextBlock { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(12, 0, 0, 0) };
        LanguageTexts.Follow(this, () =>
        {
            var text = LocalizationService.Shared;
            Title = text.Get("PointSet.Viewer.Title") + " — " + name;
            var domain = Math.Max(0, _domain.SelectedIndex);
            _writingTexts = true;
            _domain.ItemsSource = IsCurve
                ? new[] { text.Get("PointSet.Viewer.Knots"), text.Get("PointSet.Viewer.Segments") }
                : new[] { text.Get("PointSet.Viewer.Points"), text.Get("PointSet.Viewer.Triangles") };
            _domain.SelectedIndex = domain;
            _writingTexts = false;
            domainTitle.Text = text.Get("PointSet.Viewer.Domain");
            timeTitle.Text = text.Get("PointSet.Viewer.Time");
            _addKnot.Content = text.Get("PointSet.Viewer.AddKnot");
            _deleteKnots.Content = text.Get("PointSet.Viewer.DeleteKnots");
            ToolTip.SetTip(_addKnot, text.Get("PointSet.Viewer.AddKnotHelp"));
            ToolTip.SetTip(_deleteKnots, text.Get("PointSet.Viewer.DeleteKnotsHelp"));
            _summary.Text = _summaryText();
        });
        _domain.SelectionChanged += (_, _) => { if (!_writingTexts) ShowDomain(); };
        _time.Value = 0;
        _time.ValueChanged += (_, _) => _ = LoadAsync();
        _sheet.SelectionChanged += Highlight;
        _viewport.Picked += OnPicked;
        var bar = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Margin = new Thickness(10, 8) };
        bar.Children.Add(domainTitle);
        bar.Children.Add(_domain);
        if (IsCurve)
        {
            _addKnot.Click += (_, _) => AddKnot();
            _deleteKnots.Click += (_, _) => DeleteKnots();
            _addKnot.IsEnabled = _deleteKnots.IsEnabled = setKnots is not null;
            bar.Children.Add(_addKnot);
            bar.Children.Add(_deleteKnots);
            _sheet.CellEdited += (row, column, lane, value) => { if (CurveTable is { } curve) Apply(curve.WithValue(row, column, lane, value)); };
            _curveView.Moved += OnCurveMoved;
            _curveView.Picked += OnCurvePicked;
        }
        else
        {
            bar.Children.Add(timeTitle);
            bar.Children.Add(_time);
        }
        bar.Children.Add(_summary);
        var body = new Grid { ColumnDefinitions = new ColumnDefinitions("2*,6,3*") };
        body.Children.Add(new Border { Classes = { "editor-canvas" }, Background = new SolidColorBrush(Color.FromRgb(16, 18, 24)), Child = IsCurve ? _curveView : _viewport });
        var splitter = new GridSplitter { ResizeDirection = GridResizeDirection.Columns };
        Grid.SetColumn(splitter, 1);
        body.Children.Add(splitter);
        Grid.SetColumn(_sheet, 2);
        body.Children.Add(_sheet);
        var root = new DockPanel();
        DockPanel.SetDock(bar, Avalonia.Controls.Dock.Top);
        root.Children.Add(bar);
        root.Children.Add(body);
        Content = root;
        Opened += (_, _) => _ = LoadAsync();
        Closed += (_, _) => _loading?.Cancel();
    }

    public PointSetPreviewTable? Table { get; private set; }
    public CurvePreviewTable? CurveTable { get; private set; }
    // What the window was opened for: its lists and buttons are those of a curve or those of points.
    private bool IsCurve { get; }
    private static bool ShowsCurve(GraphNodeSnapshot model) => model.Kind.Value == PointSetTable.ProceduralSplineKind || TextPointSource.IsText(model) && TextPointSource.IsCurves(model) || model.Kind.Value is BranchPointSource.BranchKind or JoinedLines.JoinKind;

    private ProceduralCurve CurveOfModel() => BakedPointSources.Find(_model.Kind.Value) is { } card
        ? card.Curve(_model, _name) ?? throw new InvalidDataException(LocalizationService.Shared.Get("PointSet.Viewer.OpenAgain"))
        : ProceduralSplineKnots.Read(_model, _name);
    internal CurvePreviewView CurveView => _curveView;
    private readonly PointSetWeighting? _weighting;
    // #106: the compiled Point Attributes rule between the source and the output, or null.
    private readonly byte[]? _attributeRule;
    public PointSetDomain Domain => _domain.SelectedIndex == 1 ? PointSetDomain.Primitive : PointSetDomain.Point;
    internal PointSetSheetView Sheet => _sheet;
    internal ProceduralMeshPreviewView Viewport => _viewport;

    // The Procedural Model or Engine Mesh connected to a Point Set Output in the Attribute Graph, or null.
    // A Point Set Weight in between is looked through.
    public static GraphNodeSnapshot? SourceModel(GraphSnapshot graph, Guid outputId)
    {
        try
        {
            return PointSetTable.Source(graph, outputId) is { } found &&
                (ProceduralResourceSchema.Name(found.Source.Kind) == "ProceduralModel" || PointSetTable.IsEngineMeshKind(found.Source.Kind.Value) ||
                 found.Source.Kind.Value == PointSetTable.ProceduralSplineKind || BakedPointSources.Find(found.Source.Kind.Value) is not null)
                ? found.Source : null;
        }
        catch (InvalidDataException) { return null; }
    }

    // Skeletal meshes show their reference pose.
    private static bool IsEngineMesh(GraphNodeSnapshot node) => PointSetTable.IsEngineMeshKind(node.Kind.Value);

    private static string MeshIdentity(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == "mesh")?.Value is { ValueKind: System.Text.Json.JsonValueKind.String } value
            ? value.GetString() ?? "" : "";

    // An Engine Mesh's preview: cached, else asked of the connected engine.
    private async Task<ProceduralMeshPreviewFrame> EngineMeshFrameAsync(CancellationToken cancellation)
    {
        var identity = MeshIdentity(_model);
        if (!EngineMeshPreviews.TryGet(identity, out var preview))
        {
            if (_assets is null) throw new InvalidDataException(LocalizationService.Shared.Get("PointSet.Viewer.EngineMeshNeedsEngine"));
            try { preview = await _assets.MeshAsync(identity, null, cancellation); }
            catch (InvalidOperationException exception)
            {
                throw new InvalidDataException(LocalizationService.Shared.Get("PointSet.Viewer.EngineMeshNeedsEngine") + " (" + exception.Message + ")");
            }
        }
        return ProceduralMeshPreview.FromVertices(preview.Vertices, preview.Indices);
    }

    public async Task LoadAsync()
    {
        _loading?.Cancel();
        var cancellation = _loading = new CancellationTokenSource();
        var time = (double)(_time.Value ?? 0);
        if (IsCurve)
        {
            try { ShowCurve(CurvePreviewTable.Evaluate(_name, CurveOfModel()), keepView: false); }
            catch (Exception exception) when (exception is InvalidDataException or DllNotFoundException or EntryPointNotFoundException or ArgumentException)
            {
                CurveTable = null;
                _curveView.Show(null);
                Say(() => exception.Message);
                _sheet.Show(null, Domain);
            }
            return;
        }
        try
        {
            ProceduralMeshPreviewFrame frame;
            PointSetPreviewTable? baked = null;
            if (ShowsCurve(_model)) throw new InvalidDataException(LocalizationService.Shared.Get("PointSet.Viewer.OpenAgain"));
            if (BakedPointSources.Find(_model.Kind.Value) is { } card)
                (baked, frame) = await Task.Run(() => PointSetPreviewTable.FromBaked(_name, card.Points(_model, _name).Bytes), cancellation.Token);
            else
                frame = IsEngineMesh(_model)
                    ? await EngineMeshFrameAsync(cancellation.Token)
                    : await Task.Run(() => ProceduralMeshPreview.Render(_model, time, cancellation.Token), cancellation.Token);
            if (cancellation.IsCancellationRequested) return;
            Table = baked ?? PointSetPreviewTable.FromFrame(_name, frame);
            Table.Recolor(_attributeRule);
            if (Table.Recolored) Table.CopyColors(frame.Vertices);
            Table.Weigh(_weighting);
            _viewport.Show(frame);
            ShowDomain();
        }
        catch (OperationCanceledException) { } // superseded by a newer request, or the view closed: nothing to report
        catch (Exception exception) when (exception is InvalidDataException or DllNotFoundException or EntryPointNotFoundException or ArgumentException)
        {
            Table = null;
            Say(() => exception.Message);
            _sheet.Show(null, Domain);
        }
    }

    private void ShowDomain()
    {
        if (IsCurve)
        {
            _sheet.Show(CurveTable, Domain);
            Highlight();
            return;
        }
        _sheet.Show(Table, Domain);
        _viewport.ShowPoints = Domain == PointSetDomain.Point;
        Highlight();
        if (Table is { } table)
            Say(() => table.LineCount > 0 ? LocalizationService.Shared.Get("Layers.Card.PointsAndLines", table.PointCount, table.LineCount)
                : string.Format(System.Globalization.CultureInfo.CurrentCulture, LocalizationService.Shared.Get("PointSet.Viewer.Summary"),
                    table.PointCount, table.PrimitiveCount, table.TotalArea));
    }

    // Written again in a new language.
    private void Say(Func<string> summary)
    {
        _summaryText = summary;
        _summary.Text = summary();
    }

    private void Highlight()
    {
        var empty = new HashSet<int>();
        var selection = _sheet.Selection.ToHashSet();
        if (IsCurve)
        {
            if (Domain == PointSetDomain.Point) _curveView.Highlight(selection, empty);
            else _curveView.Highlight(empty, selection);
            _deleteKnots.IsEnabled = _setKnots is not null && Domain == PointSetDomain.Point && selection.Count > 0;
            return;
        }
        if (Domain == PointSetDomain.Point) _viewport.Highlight(selection, empty);
        else _viewport.Highlight(empty, selection);
    }

    private void OnPicked(int triangle, int point)
    {
        var row = Domain == PointSetDomain.Point ? point : triangle;
        _sheet.Select(row >= 0 ? [row] : []);
        Highlight();
    }

    private void ShowCurve(CurvePreviewTable curve, bool keepView)
    {
        CurveTable = curve;
        _curveView.Show(curve);
        _sheet.Show(curve, Domain, keepView);
        Highlight();
        Say(() => string.Format(System.Globalization.CultureInfo.CurrentCulture, LocalizationService.Shared.Get("PointSet.Viewer.CurveSummary"),
            curve.KnotCount, curve.SegmentCount, curve.TotalLength));
    }

    // An edit: shown at once, written to the node (one undo step) when the window can write.
    internal void Apply(float[] knots)
    {
        if (CurveTable is not { } curve) return;
        try
        {
            var edited = curve.With(knots);
            ShowCurve(edited, keepView: true);
            var json = ProceduralSplineKnots.Write(knots);
            _model = _model with
            {
                Parameters = [.. (_model.Parameters ?? []).Where(parameter => parameter.Id != "knots"),
                    new NodeParameterSnapshot("knots", "string", System.Text.Json.JsonSerializer.SerializeToElement(json))]
            };
            _setKnots?.Invoke(json);
        }
        catch (Exception exception) when (exception is InvalidDataException or ArgumentException or InvalidOperationException)
        {
            Say(() => exception.Message);
        }
    }

    private void OnCurveMoved(CurvePreviewView.Grab grab, float dx, float dy, float dz, bool final)
    {
        if (CurveTable is not { } curve || _setKnots is null) return;
        _dragBase ??= curve;
        var knots = _dragBase.Moved(grab.Knot, grab.Offset, dx, dy, dz);
        if (final)
        {
            CurveTable = _dragBase;
            _dragBase = null;
            Apply(knots);
            return;
        }
        try { ShowCurve(_dragBase.With(knots), keepView: true); }
        catch (InvalidDataException) { } // invalid knots mid-drag keep the last valid curve; the final Apply reports errors
    }

    private void OnCurvePicked(int knot, int segment)
    {
        if (knot >= 0 && Domain != PointSetDomain.Point) _domain.SelectedIndex = 0;
        else if (knot < 0 && segment >= 0 && Domain != PointSetDomain.Primitive) _domain.SelectedIndex = 1;
        _sheet.Select(knot >= 0 ? [knot] : segment >= 0 ? [segment] : []);
        Highlight();
    }

    internal void AddKnot()
    {
        if (CurveTable is not { } curve || _setKnots is null) return;
        var after = Domain == PointSetDomain.Point && _sheet.Selection.Count > 0 ? _sheet.Selection.Max() : curve.KnotCount - 1;
        Apply(curve.Inserted(after));
        if (Domain == PointSetDomain.Point) SelectRows([after + 1]);
    }

    internal void DeleteKnots()
    {
        if (CurveTable is not { } curve || _setKnots is null || Domain != PointSetDomain.Point) return;
        if (curve.Removed(_sheet.Selection) is not { } knots)
        {
            Say(static () => LocalizationService.Shared.Get("PointSet.Viewer.KeepTwoKnots"));
            return;
        }
        Apply(knots);
        SelectRows([]);
    }

    // The node changed outside the viewer (undo, the inspector): show it again unless it is what the viewer wrote.
    public void SourceChanged(GraphNodeSnapshot node)
    {
        if (node.Id != _model.Id) return;
        if (BakedPointSources.Find(node.Kind.Value) is not null)
        {
            _model = node;
            _ = LoadAsync();
            return;
        }
        if (!IsCurve) return;
        string Value(GraphNodeSnapshot item, string id) => PointSetTable.EffectiveValue(item, id).ToString();
        if (new[] { "knots", "curveType", "closed" }.All(id => Value(node, id) == Value(_model, id))) return;
        _model = node;
        if (_dragBase is null) _ = LoadAsync();
    }

    // Select rows as if the user had clicked them (tests, and the 3D pick).
    internal void SelectRows(IEnumerable<int> rows)
    {
        _sheet.Select(rows);
        Highlight();
    }
}
