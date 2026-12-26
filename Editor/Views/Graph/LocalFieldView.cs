using System.ComponentModel;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Path = Avalonia.Controls.Shapes.Path;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

// The Local Field screen (ui-root-cards §3): the scopes — Root and each Spawnable Group —
// sit in a row joined by parent → child lines; each scope lists its fields (Fluid 2D /
// Fluid 3D outputs) and can add more. A scope sees its own and its ancestors' fields.
public sealed class LocalFieldView : UserControl
{
    internal const double ColumnWidth = 240;
    private const double ColumnSpacing = 272;
    private const double Margin0 = 40;
    private const double LineStep = 14;

    // Top-left like the other overview screens: in a large window the columns do not float in the middle.
    private readonly Canvas _canvas = new() { Background = Brushes.Transparent, HorizontalAlignment = HorizontalAlignment.Left, VerticalAlignment = VerticalAlignment.Top };
    private readonly TextBlock _title = new() { FontSize = 18, FontWeight = FontWeight.SemiBold, Margin = new Thickness(16, 10, 16, 4) };
    private readonly TextBlock _hint = new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(16, 0, 16, 8) };
    private GraphWorkspaceViewModel? _graph;
    private bool _attached;
    private bool _refreshQueued;

    public LocalFieldView()
    {
        _title.Classes.Add("flow-title");
        _hint.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        var root = new DockPanel();
        DockPanel.SetDock(_title, Avalonia.Controls.Dock.Top);
        DockPanel.SetDock(_hint, Avalonia.Controls.Dock.Top);
        root.Children.Add(_title);
        root.Children.Add(_hint);
        root.Children.Add(new ScrollViewer
        {
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            VerticalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            Content = _canvas
        });
        Content = root;
        this.Bind(BackgroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectWindowBackgroundBrush"));
        ActualThemeVariantChanged += (_, _) => QueueRefresh();
        AttachedToVisualTree += (_, _) => { _attached = true; Observe(); Refresh(); };
        DetachedFromVisualTree += (_, _) => { _attached = false; Observe(); };
    }

    private static IBrush ThemeBrush(string key) =>
        Application.Current?.TryGetResource(key, Application.Current.ActualThemeVariant, out var value) == true && value is IBrush brush
            ? brush : Brushes.Gray;

    protected override void OnDataContextChanged(EventArgs e)
    {
        base.OnDataContextChanged(e);
        Observe();
        Refresh();
    }

    private void Observe()
    {
        if (_graph is not null)
        {
            _graph.PropertyChanged -= OnGraphChanged;
            _graph.History.StateChanged -= OnHistoryChanged;
            LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
        }
        _graph = _attached ? DataContext as GraphWorkspaceViewModel : null;
        if (_graph is null) return;
        _graph.PropertyChanged += OnGraphChanged;
        _graph.History.StateChanged += OnHistoryChanged;
        LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
    }

    private bool _needsLanguageRefresh;

    private void OnLanguageChanged(object? sender, EventArgs e)
    {
        if (!IsVisible)
        {
            _needsLanguageRefresh = true;
            return;
        }
        QueueRefresh();
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == IsVisibleProperty && IsVisible && _needsLanguageRefresh)
        {
            _needsLanguageRefresh = false;
            QueueRefresh();
        }
    }

    private void OnHistoryChanged(object? sender, EventArgs e) => QueueRefresh();

    private void OnGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName is nameof(GraphWorkspaceViewModel.IsLocalFieldOverview) or nameof(GraphWorkspaceViewModel.RendererJudge) or nameof(GraphWorkspaceViewModel.FadedNodes) or nameof(GraphWorkspaceViewModel.IsReadOnly) or
            nameof(GraphWorkspaceViewModel.DocumentName))
            QueueRefresh();
    }

    private void QueueRefresh()
    {
        if (_refreshQueued) return;
        _refreshQueued = true;
        Avalonia.Threading.Dispatcher.UIThread.Post(() => { _refreshQueued = false; Refresh(); }, Avalonia.Threading.DispatcherPriority.Background);
    }

    private void Refresh()
    {
        _canvas.Children.Clear();
        if (_graph is not { IsLocalFieldOverview: true } graph) return;
        var text = LocalizationService.Shared;
        _title.Text = text.Get("Root.Local");
        _hint.Text = text.Get("LocalField.Hint");
        var tree = graph.LocalFieldScopeTree();
        var scopes = tree.DepthFirst().ToArray();
        var maxDepth = scopes.Max(scope => scope.Depth);
        var top = Margin0 + maxDepth * LineStep;
        var x = new Dictionary<LocalFieldScope, double>();
        for (var i = 0; i < scopes.Length; i++) x[scopes[i]] = Margin0 + i * ColumnSpacing;
        var lineBrush = ThemeBrush("EffectMutedForegroundBrush");
        foreach (var scope in scopes.Where(scope => scope.Parent is not null))
        {
            var from = x[scope.Parent!] + ColumnWidth / 2;
            var to = x[scope] + ColumnWidth / 2;
            var y = top - LineStep * scope.Depth + LineStep / 2;
            var geometry = new StreamGeometry();
            using (var context = geometry.Open())
            {
                context.BeginFigure(new Point(from, top), false);
                context.LineTo(new Point(from, y));
                context.LineTo(new Point(to, y));
                context.LineTo(new Point(to, top));
                context.EndFigure(false);
            }
            _canvas.Children.Add(new Path { Data = geometry, Stroke = lineBrush, StrokeThickness = 1.5 });
        }
        var bottom = top;
        foreach (var scope in scopes)
        {
            var column = BuildColumn(graph, scope);
            Canvas.SetLeft(column, x[scope]);
            Canvas.SetTop(column, top);
            _canvas.Children.Add(column);
            column.Measure(Size.Infinity);
            bottom = Math.Max(bottom, top + column.DesiredSize.Height);
        }
        _canvas.Width = Margin0 * 2 + scopes.Length * ColumnSpacing;
        _canvas.Height = bottom + Margin0;
    }

    private Control BuildColumn(GraphWorkspaceViewModel graph, LocalFieldScope scope)
    {
        var text = LocalizationService.Shared;
        var column = new StackPanel { Width = ColumnWidth, Spacing = 8, Tag = scope };
        var header = new StackPanel { Spacing = 4 };
        header.Children.Add(new TextBlock { Text = scope.Name, FontWeight = FontWeight.SemiBold, FontSize = 15, TextTrimming = TextTrimming.CharacterEllipsis });
        header.Children.Add(Muted(text.Get(scope.IsRoot ? "LocalField.RootKind" : "LocalField.GroupKind")));
        if (!scope.IsRoot)
            header.Children.Add(Muted(text.Get("LocalField.AlsoSees", string.Join(", ", scope.SelfAndAncestors().Skip(1).Select(item => item.Name)))));
        column.Children.Add(Card(header, strong: true));
        var kinds = scope.Kinds.ToArray();
        // #120: the scope's Local Field graph (Primitive, Procedural, Composite, SDF, Derived), opened in the card flow.
        var graphBody = new StackPanel { Spacing = 3 };
        graphBody.Children.Add(new TextBlock { Text = text.Get("LocalField.KindsTitle"), FontWeight = FontWeight.SemiBold });
        foreach (var node in kinds)
            graphBody.Children.Add(new TextBlock { Text = "◇ " + GraphWorkspaceViewModel.FieldName(node) + " · " + KindName(node),
                TextTrimming = TextTrimming.CharacterEllipsis });
        if (kinds.Length == 0) graphBody.Children.Add(Muted(text.Get("LocalField.KindsHint")));
        var edit = new Button { Name = "EditLocalFieldGraph_" + scope.Id.ToString("N"), Content = text.Get("Layers.EditGraph"),
            Margin = new Thickness(0, 4, 0, 0), IsEnabled = !graph.IsReadOnly || scope.Container is not null };
        edit.Classes.Add("editor-action");
        var graphScope = scope;
        edit.Click += (_, _) => graph.RunAuthoringAction(() => graph.EnterLocalFieldGraph(graphScope.GraphPath));
        graphBody.Children.Add(edit);
        column.Children.Add(Card(graphBody, strong: false));
        // #202: the scope's Local Topology graph, its ◆ names read by this scope and the scopes below.
        var topologyBody = new StackPanel { Spacing = 3 };
        topologyBody.Children.Add(new TextBlock { Text = text.Get("Layers.LocalTopology"), FontWeight = FontWeight.SemiBold });
        var topologies = scope.TopologyNames.ToArray();
        foreach (var name in topologies)
            topologyBody.Children.Add(new TextBlock { Text = "◆ " + name, TextTrimming = TextTrimming.CharacterEllipsis });
        if (topologies.Length == 0) topologyBody.Children.Add(Muted(text.Get("LocalTopology.Hint")));
        var editTopology = new Button { Name = "EditLocalTopologyGraph_" + scope.Id.ToString("N"), Content = text.Get("Layers.EditGraph"),
            Margin = new Thickness(0, 4, 0, 0), IsEnabled = !graph.IsReadOnly || scope.TopologyContainer is not null };
        editTopology.Classes.Add("editor-action");
        editTopology.Click += (_, _) => graph.RunAuthoringAction(() => graph.EnterLocalTopologyGraph(graphScope.GraphPath));
        topologyBody.Children.Add(editTopology);
        column.Children.Add(Card(topologyBody, strong: false));
        foreach (var field in scope.Fields)
        {
            var volume = GpuParticleEditorService.IsFluid3D(field.Node.Kind);
            var flowMap = FlowMapFieldSchema.Is(field.Node.Kind);
            var body = new StackPanel { Spacing = 3 };
            var state = graph.RendererJudge is { } judge ? NotDrawnState.Create(judge, judge.Of(field.Node.Kind), NotDrawnInside.None) : null;
            var mark = new Controls.NotDrawnMark { State = state };
            DockPanel.SetDock(mark, Avalonia.Controls.Dock.Left);
            body.Children.Add(new DockPanel { Children = { mark, new TextBlock { Text = field.Node.Name, FontWeight = FontWeight.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis } } });
            body.Children.Add(Muted(text.Get(flowMap ? "LocalField.FlowMap" : volume ? "LocalField.Fluid3D" : "LocalField.Fluid2D")));
            if (flowMap)
                body.Children.Add(Muted(FlowMapFieldSchema.AssetPath(field.Node) is { Length: > 0 } path ? path : text.Get("LocalField.FlowMap.NoTexture")));
            foreach (var output in LocalFieldScopes.Outputs(field.Node.Kind))
                body.Children.Add(new TextBlock { Text = "· " + text.Get("Field.Output." + output), TextWrapping = TextWrapping.Wrap });
            var card = Card(body, strong: false);
            card.Classes.Add("clickable");
            Controls.NotDrawnSurface.SetIsGrey(card, state is { IsNotDrawn: true });
            card.Name = "LocalField_" + field.Node.Id.ToString("N");
            card.Cursor = new Cursor(StandardCursorType.Hand);
            ToolTip.SetTip(card, text.Get(flowMap ? "LocalField.FlowMap.Open" : "LocalField.OpenField"));
            var entry = field;
            card.PointerPressed += (_, e) =>
            {
                if (!e.GetCurrentPoint(card).Properties.IsLeftButtonPressed) return;
                if (FlowMapFieldSchema.Is(entry.Node.Kind)) graph.OpenLocalFieldNode(entry.ParentPath, entry.Node.Id);
                else this.FindAncestorOfType<GraphEditorView>()?.OpenGpuFlow(entry.ParentPath, entry.Node.Id);
                e.Handled = true;
            };
            if (!flowMap)
            {
                var menu = new MenuFlyout();
                foreach (var item in SprayMenu.Items(graph, field.Node.Id)) menu.Items.Add(item); // #399
                foreach (var item in Windows.WritePicturesWindow.MenuItems(this, graph, field.Node.Id)) menu.Items.Add(item);
                card.ContextFlyout = menu;
            }
            column.Children.Add(card);
        }
        if (scope.GraphPath.Count > 0 && graph.FadedNodes.Contains(scope.GraphPath[^1]))
            foreach (var card in column.Children.OfType<Border>()) Controls.NotDrawnSurface.SetIsFaded(card, true);
        return column;
    }

    private static string KindName(Models.Graph.GraphNodeSnapshot node) =>
        Models.Graph.GraphNodeDefinition.Find(node.Kind) is { } definition
            ? string.IsNullOrEmpty(definition.DisplayNameKey) ? definition.Name : LocalizationService.Shared.Get(definition.DisplayNameKey)
            : node.Kind.Value;

    private static TextBlock Muted(string value)
    {
        var block = new TextBlock { Text = value, TextWrapping = TextWrapping.Wrap };
        block.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        return block;
    }

    private static Border Card(Control content, bool strong)
    {
        var card = new Border
        {
            Child = content,
            Padding = new Thickness(12, 10),
            CornerRadius = new CornerRadius(6),
            BorderThickness = new Thickness(strong ? 1.5 : 1)
        };
        card.Classes.Add("flow-card");
        if (strong)
            card.Bind(Border.BorderBrushProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectForegroundBrush"));
        return card;
    }
}
