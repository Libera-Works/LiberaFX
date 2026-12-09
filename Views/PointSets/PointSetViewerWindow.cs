using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Procedural;

namespace LiberaFx.Views.PointSets;

// Inspects one Point Set: the spreadsheet of a domain (points or triangles) beside a 3D view.
// Selecting rows marks them in 3D; clicking the mesh selects the triangle or its nearest point.
public sealed class PointSetViewerWindow : Window
{
    private readonly ProceduralMeshPreviewView _viewport = new() { Name = "PointSetViewport", ShowPoints = true };
    private readonly PointSetSheetView _sheet = new() { Name = "PointSetSheet" };
    private readonly ComboBox _domain = new() { Name = "PointSetDomain", Width = 160 };
    private readonly NumericUpDown _time = new() { Name = "PointSetTime", Width = 120, Minimum = 0, Maximum = 600, Increment = .1m, FormatString = "0.00" };
    private readonly TextBlock _summary = new() { Name = "PointSetSummary", VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(12, 0) };
    private readonly GraphNodeSnapshot _model;
    private readonly string _name;
    private readonly Services.Preview.PreviewAssetStore? _assets;
    private CancellationTokenSource? _loading;

    public PointSetViewerWindow(string name, GraphNodeSnapshot model, Services.Preview.PreviewAssetStore? assets = null,
        PointSetWeighting? weighting = null)
    {
        _name = name; _model = model; _assets = assets; _weighting = weighting;
        var text = LocalizationService.Shared;
        Title = text.Get("PointSet.Viewer.Title") + " — " + name;
        Width = 1280; Height = 760; MinWidth = 720; MinHeight = 400;
        _domain.ItemsSource = new[] { text.Get("PointSet.Viewer.Points"), text.Get("PointSet.Viewer.Triangles") };
        _domain.SelectedIndex = 0;
        _domain.SelectionChanged += (_, _) => ShowDomain();
        _time.Value = 0;
        _time.ValueChanged += (_, _) => _ = LoadAsync();
        _sheet.SelectionChanged += Highlight;
        _viewport.Picked += OnPicked;
        var bar = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Margin = new Thickness(10, 8) };
        bar.Children.Add(new TextBlock { Text = text.Get("PointSet.Viewer.Domain"), VerticalAlignment = VerticalAlignment.Center });
        bar.Children.Add(_domain);
        bar.Children.Add(new TextBlock { Text = text.Get("PointSet.Viewer.Time"), VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(12, 0, 0, 0) });
        bar.Children.Add(_time);
        bar.Children.Add(_summary);
        var body = new Grid { ColumnDefinitions = new ColumnDefinitions("2*,6,3*") };
        body.Children.Add(new Border { Background = new SolidColorBrush(Color.FromRgb(16, 18, 24)), Child = _viewport });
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
    private readonly PointSetWeighting? _weighting;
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
                (ProceduralResourceSchema.Name(found.Source.Kind) == "ProceduralModel" || PointSetTable.IsEngineMeshKind(found.Source.Kind.Value))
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
        try
        {
            var frame = IsEngineMesh(_model)
                ? await EngineMeshFrameAsync(cancellation.Token)
                : await Task.Run(() => ProceduralMeshPreview.Render(_model, time, cancellation.Token), cancellation.Token);
            if (cancellation.IsCancellationRequested) return;
            Table = PointSetPreviewTable.FromFrame(_name, frame);
            Table.Weigh(_weighting);
            _viewport.Show(frame);
            ShowDomain();
        }
        catch (OperationCanceledException) { }
        catch (Exception exception) when (exception is InvalidDataException or DllNotFoundException or EntryPointNotFoundException or ArgumentException)
        {
            Table = null;
            _summary.Text = exception.Message;
            _sheet.Show(null, Domain);
        }
    }

    private void ShowDomain()
    {
        var text = LocalizationService.Shared;
        _sheet.Show(Table, Domain);
        _viewport.ShowPoints = Domain == PointSetDomain.Point;
        Highlight();
        if (Table is { } table)
            _summary.Text = string.Format(System.Globalization.CultureInfo.CurrentCulture, text.Get("PointSet.Viewer.Summary"),
                table.PointCount, table.PrimitiveCount, table.TotalArea);
    }

    private void Highlight()
    {
        var empty = new HashSet<int>();
        var selection = _sheet.Selection.ToHashSet();
        if (Domain == PointSetDomain.Point) _viewport.Highlight(selection, empty);
        else _viewport.Highlight(empty, selection);
    }

    private void OnPicked(int triangle, int point)
    {
        var row = Domain == PointSetDomain.Point ? point : triangle;
        _sheet.Select(row >= 0 ? [row] : []);
        Highlight();
    }

    // Select rows as if the user had clicked them (tests, and the 3D pick).
    internal void SelectRows(IEnumerable<int> rows)
    {
        _sheet.Select(rows);
        Highlight();
    }
}
