using System.ComponentModel;
using System.Collections.Specialized;
using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Procedural;

/// <summary>One ordered Flow editor for all procedural producers. Every edit uses document history.</summary>
public sealed partial class ProceduralWorkspaceView : UserControl
{
    private GraphWorkspaceViewModel _workspace = null!;
    private Guid _nodeId;
    private GraphNodeViewModel _node => _workspace.Nodes.Single(n => n.Id == _nodeId);
    private GraphNodeViewModel? _observedNode;
    private bool _queued;
    private readonly StackPanel _flow = new() { Name = "FlowPanel", Spacing = 6, Margin = new Thickness(40, 20), HorizontalAlignment = HorizontalAlignment.Center, MinWidth = 300 };
    private readonly TextBlock _status = new() { TextWrapping = Avalonia.Media.TextWrapping.Wrap };
    private bool _refreshing;
    private string T(string key) => LocalizationService.Shared.Get("Procedural." + key);
    private ProceduralRecipe Recipe => ProceduralResourceSchema.ReadEffective(_node.BaseDefinition, _node.Parameters, _node.ChildGraph);
    private bool Model => ProceduralResourceSchema.Name(_node.Definition.Kind) == "ProceduralModel";

    private readonly StackPanel _inspector = new() { Name = "NodeInspector", Spacing = 6, Margin = new Thickness(12) };
    private readonly ScrollViewer _flowScroll;
    private readonly Grid _inspectorHost;
    private readonly Border _localInspectorContainer;
    private readonly ColumnDefinition _inspectorColumn;
    private LiberaFx.ViewModels.Graph.ActiveGraphProvider? _inspectorProvider;
    private readonly TextBlock _breadcrumb = new() { FontSize = 17, VerticalAlignment = VerticalAlignment.Center };
    private readonly StackPanel _toolbar = new() { Orientation = Orientation.Horizontal, Spacing = 6, Margin = new Thickness(8) };
    private int _selected = -1;
    private Guid? _selectedStage;
    public string Title => _breadcrumb.Text ?? "";
    public GraphWorkspaceViewModel? Workspace => IsVisible ? _workspace : null;
    public bool UseDocumentNavigation { get; set; }

    public ProceduralWorkspaceView()
    {
        IsVisible = false;
        Focusable = true;
        ContextRequested += (_, e) => e.Handled = true;
        AddFlowCardStyles();
        var grid = new Grid { RowDefinitions = new RowDefinitions("Auto,*,Auto") };
        _toolbar.Children.Add(_breadcrumb);
        var header = new Border { Child = _toolbar, BorderThickness = new Thickness(0, 0, 0, 1) };
        header.Classes.Add("editor-bar"); grid.Children.Add(header);
        _inspectorColumn = new ColumnDefinition(280, GridUnitType.Pixel);
        var body = new Grid { ColumnDefinitions = { new ColumnDefinition(1, GridUnitType.Star), _inspectorColumn } };
        Grid.SetRow(body, 1);
        _flow.Background = Avalonia.Media.Brushes.Transparent;
        _flowScroll = new ScrollViewer { Content = _flow, Name = "FlowScroll" };
        Grid.SetColumn(_flowScroll, 0); body.Children.Add(_flowScroll);
        _inspectorHost = new Grid { RowDefinitions = new RowDefinitions("Auto,*") };
        _inspectorHost.Classes.Add("editor-inspector");
        _inspectorHost.Children.Add(CreateTexturePreview());
        var inspectorScroll = new ScrollViewer { Content = _inspector };
        Grid.SetRow(inspectorScroll, 1); _inspectorHost.Children.Add(inspectorScroll);
        _localInspectorContainer = new Border { Child = _inspectorHost, BorderThickness = new Thickness(1, 0, 0, 0) };
        _localInspectorContainer.Bind(Border.BorderBrushProperty, _localInspectorContainer.GetResourceObservable("EffectBorderBrush"));
        Grid.SetColumn(_localInspectorContainer, 1); body.Children.Add(_localInspectorContainer);
        grid.Children.Add(body);
        _status.Margin = new Thickness(10, 5);
        Grid.SetRow(_status, 2); grid.Children.Add(_status);
        Content = grid;
        this.Bind(BackgroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectWindowBackgroundBrush"));
        AttachedToVisualTree += (_, _) => SyncExternalInspector(IsVisible);
        PropertyChanged += (_, e) => { if (e.Property == IsVisibleProperty) SyncExternalInspector(IsVisible); };
        DetachedFromVisualTree += (_, _) => CloseWorkspace();
        KeyDown += (_, e) =>
        {
            if (_workspace is null) return;
            if (e.Key == Avalonia.Input.Key.Escape) { CloseWorkspace(); e.Handled = true; }
            if (e.KeyModifiers.HasFlag(Avalonia.Input.KeyModifiers.Control) && e.Key == Avalonia.Input.Key.Z)
            { _workspace.History.Undo(); e.Handled = true; }
            if (e.KeyModifiers.HasFlag(Avalonia.Input.KeyModifiers.Control) && e.Key == Avalonia.Input.Key.Y)
            { _workspace.History.Redo(); e.Handled = true; }
            if (e.Key == Avalonia.Input.Key.Delete && _selected >= 0 && e.Source is not TextBox)
            { Remove(_selected); e.Handled = true; }
        };
    }
    public void Open(GraphWorkspaceViewModel workspace, Guid nodeId)
    {
        CloseWorkspace();
        if (!workspace.Nodes.Any(n => n.Id == nodeId && ProceduralResourceSchema.IsMetadata(n.Definition.Kind))) return;
        _workspace = workspace; _nodeId = nodeId; _selected = -1; _selectedStage = null;
        IsVisible = true;
        LocalizationService.Shared.LanguageChanged += LanguageChanged;
        _workspace.Nodes.CollectionChanged += NodesChanged;
        Refresh(); Focus();
        SyncExternalInspector(true);
    }
    public void CloseWorkspace()
    {
        SyncExternalInspector(false);
        ClearTexturePreview();
        LocalizationService.Shared.LanguageChanged -= LanguageChanged;
        if (_workspace is not null) _workspace.Nodes.CollectionChanged -= NodesChanged;
        if (_observedNode is not null) _observedNode.PropertyChanged -= NodeChanged;
        _observedNode = null; IsVisible = false;
    }

    private void SyncExternalInspector(bool attach)
    {
        if (attach && TopLevel.GetTopLevel(this)?.DataContext is LiberaFx.ViewModels.Main.MainViewModel main)
            _inspectorProvider = main.ActiveGraphProvider;
        if (_inspectorProvider is null)
        {
            _localInspectorContainer.Child ??= _inspectorHost;
            _localInspectorContainer.IsVisible = true;
            _inspectorColumn.Width = new GridLength(280, GridUnitType.Pixel);
            return;
        }
        if (attach && IsVisible && _nodeId != Guid.Empty)
        {
            _localInspectorContainer.Child = null;
            _localInspectorContainer.IsVisible = false;
            _inspectorColumn.Width = new GridLength(0, GridUnitType.Pixel);
            _inspectorProvider.ActiveGpuContainerId = _nodeId;
            _inspectorProvider.ActiveGpuInspector = _inspectorHost;
        }
        else
        {
            if (ReferenceEquals(_inspectorProvider.ActiveGpuInspector, _inspectorHost))
            {
                _inspectorProvider.ActiveGpuInspector = null;
                _inspectorProvider.ActiveGpuContainerId = null;
            }
            _localInspectorContainer.Child ??= _inspectorHost;
            _localInspectorContainer.IsVisible = true;
            _inspectorColumn.Width = new GridLength(280, GridUnitType.Pixel);
        }
    }
    private readonly List<Button> _cards = [];
    private readonly List<int> _cardRows = []; // the row each card shows
    private readonly HashSet<Guid> _expandedStages = [];
    private readonly Dictionary<Guid, StagePreviewSlot> _stagePreviewSlots = new();
    private static readonly Guid BaseStageId = Guid.Empty;
    private int _dragSourceIndex = -1;
    private int _dragTargetIndex = -1;
    private Point _dragStart;
    private bool _dragActive;

    private sealed record StagePreviewSlot(int StageIndex, Image? TextureImage, ProceduralMeshPreviewView? MeshPreview, TextBlock Status);

    private string StageDescription(string key)
    {
        var text = T(key);
        return text == "Procedural." + key ? "" : text;
    }

    private static bool IsDescendantOf(object? source, Control ancestor)
    {
        for (var current = source as Visual; current is not null; current = Avalonia.VisualTree.VisualExtensions.GetVisualParent(current))
            if (ReferenceEquals(current, ancestor)) return true;
        return false;
    }

    private string StageSummary(ProceduralRecipe r, int index)
    {
        if (index == -1)
        {
            if (Model)
            {
                var shape = T("Shape." + ProceduralResourceSchema.ShapeNames[r.Shape]);
                var desc = StageDescription("ShapeDesc");
                return string.IsNullOrEmpty(desc) ? $"{shape} · {r.SegmentsU}×{r.SegmentsV}" : $"{shape} · {r.SegmentsU}×{r.SegmentsV}\n{desc}";
            }
            var res = $"{r.Resolution}×{r.Resolution}";
            if (ProceduralResourceSchema.Name(_node.Definition.Kind) == "ProceduralMaterial")
                res += $" · {(r.Blend == "alpha" ? T("Alpha") : T("Additive"))}";
            var resDesc = StageDescription("ResolutionDesc");
            return string.IsNullOrEmpty(resDesc) ? res : $"{res}\n{resDesc}";
        }
        if (index == -2) return T("ResultDesc." + ProceduralResourceSchema.Name(_node.Definition.Kind));
        if (Model)
            return StageDescription("ModifierDesc." + ProceduralResourceSchema.ModifierNames[r.Modifiers[index].Kind]);
        var op = r.Operations[index];
        var inputCount = ProceduralResourceSchema.PixelInputCount(op.Kind);
        var inputs = inputCount > 0
            ? string.Join(", ", Enumerable.Range(0, inputCount).Select(c =>
            {
                var reg = ProceduralResourceSchema.PixelInput(op, c);
                return reg == 0 ? T("Pixel.UV") : $"#{Number((int)reg - 1)}";
            }))
            : "";
        var opDesc = StageDescription("PixelDesc." + ProceduralResourceSchema.PixelNames[op.Kind]);
        if (string.IsNullOrEmpty(inputs)) return opDesc;
        return string.IsNullOrEmpty(opDesc) ? inputs : $"{inputs} · {opDesc}";
    }

    // A stage is named by the number of its card; the calculations of one chip share the chip's number.
    private int[] _numbers = [];
    private int Number(int row) => row < _numbers.Length ? _numbers[row] : row + 1;
    private string StageLabel(int index, string kindKey, string? customName) =>
        $"{Number(index)}. {(string.IsNullOrWhiteSpace(customName) ? T(kindKey) : customName.Trim())}";

    private IReadOnlyList<string> StageBadges(ProceduralRecipe r, int index)
    {
        if (index < 0) return [];
        var list = new List<string>(3);
        if (Model)
        {
            var m = r.Modifiers[index];
            if (!string.IsNullOrWhiteSpace(m.Name)) list.Add(T("Modifier." + ProceduralResourceSchema.ModifierNames[m.Kind]));
            if ((m.Flags & 1) == 0) list.Add(T("DisabledTag"));
            if ((m.Flags & 16) != 0) list.Add(T("AnimatedTag"));
        }
        else
        {
            var op = r.Operations[index];
            if (!string.IsNullOrWhiteSpace(op.Name)) list.Add(T("Pixel." + ProceduralResourceSchema.PixelNames[op.Kind]));
        }
        return list;
    }

    private void AddFlowCardStyles()
    {
        Avalonia.Styling.Selector Build(Func<Avalonia.Styling.Selector, Avalonia.Styling.Selector> step) =>
            step(Avalonia.Styling.Selectors.Class(
                Avalonia.Styling.Selectors.Class(
                    Avalonia.Styling.Selectors.OfType<Button>(null), "flow-card"), "selected"));

        foreach (var selector in new[]
        {
            Build(s => Avalonia.Styling.Selectors.OfType<Avalonia.Controls.Presenters.ContentPresenter>(Avalonia.Styling.Selectors.Template(s))),
            Build(s => Avalonia.Styling.Selectors.OfType<Avalonia.Controls.Presenters.ContentPresenter>(Avalonia.Styling.Selectors.Template(Avalonia.Styling.Selectors.Class(s, ":pointerover")))),
            Build(s => Avalonia.Styling.Selectors.OfType<Avalonia.Controls.Presenters.ContentPresenter>(Avalonia.Styling.Selectors.Template(Avalonia.Styling.Selectors.Class(s, ":pressed")))),
            Build(s => Avalonia.Styling.Selectors.OfType<Avalonia.Controls.Presenters.ContentPresenter>(Avalonia.Styling.Selectors.Template(Avalonia.Styling.Selectors.Class(s, ":focus"))))
        })
        {
            var style = new Avalonia.Styling.Style(_ => selector);
            style.Setters.Add(new Avalonia.Styling.Setter(Border.BorderBrushProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectSelectionBorderBrush")));
            style.Setters.Add(new Avalonia.Styling.Setter(Border.BorderThicknessProperty, new Thickness(2)));
            style.Setters.Add(new Avalonia.Styling.Setter(Border.BackgroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectSurfaceBrush")));
            Styles.Add(style);
        }
    }

    private void Card(string text, int index, Guid? stageId = null, string? subtitle = null, IReadOnlyList<string>? badges = null, bool arrow = true)
    {
        if (arrow && _flow.Children.Count > 0) _flow.Children.Add(new TextBlock { Text = "↓", HorizontalAlignment = HorizontalAlignment.Center });
        var button = new Button { HorizontalAlignment = HorizontalAlignment.Stretch, MinHeight = 48,
            Padding = new Thickness(12, 10), BorderThickness = new Thickness(_selected == index ? 2 : 1),
            HorizontalContentAlignment = HorizontalAlignment.Stretch,
            Cursor = new Avalonia.Input.Cursor(Avalonia.Input.StandardCursorType.Hand) };
        button.Classes.Add("flow-card");
        if (_selected == index) button.Classes.Add("selected");
        Avalonia.Automation.AutomationProperties.SetName(button, text);
        button.Bind(BackgroundProperty, button.GetResourceObservable("EffectSurfaceBrush"));
        button.Bind(BorderBrushProperty, button.GetResourceObservable(_selected == index ? "EffectSelectionBorderBrush" : "EffectBorderBrush"));

        var canPreview = index >= 0 || (index == -1 && Model);
        var previewKey = stageId ?? BaseStageId;
        var isExpanded = canPreview && _expandedStages.Contains(previewKey);
        Button? arrowButton = null;

        var content = new StackPanel { Spacing = 4 };
        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 8 };
        var titleRow = new WrapPanel { Orientation = Orientation.Horizontal };
        titleRow.Children.Add(new TextBlock
        {
            Text = text,
            FontWeight = Avalonia.Media.FontWeight.SemiBold,
            TextWrapping = Avalonia.Media.TextWrapping.Wrap,
            VerticalAlignment = VerticalAlignment.Center
        });
        if (badges is { Count: > 0 })
        {
            foreach (var badgeText in badges)
            {
                var badge = new Border
                {
                    CornerRadius = new CornerRadius(4),
                    Padding = new Thickness(5, 1),
                    Margin = new Thickness(6, 0, 0, 0),
                    BorderThickness = new Thickness(1),
                    VerticalAlignment = VerticalAlignment.Center,
                    Child = new TextBlock { Text = badgeText, FontSize = 10.5 }
                };
                badge.Bind(Border.BackgroundProperty, badge.GetResourceObservable("EffectWindowBackgroundBrush"));
                badge.Bind(Border.BorderBrushProperty, badge.GetResourceObservable("EffectBorderBrush"));
                titleRow.Children.Add(badge);
            }
        }
        header.Children.Add(titleRow);

        if (canPreview)
        {
            var arrowIcon = new Avalonia.Controls.Shapes.Path
            {
                Width = 9,
                Height = 9,
                Stretch = Avalonia.Media.Stretch.Uniform,
                Data = Avalonia.Media.Geometry.Parse(isExpanded ? "M 1 3 L 9 3 L 5 8 Z" : "M 3 1 L 8 5 L 3 9 Z")
            };
            arrowIcon.Bind(Avalonia.Controls.Shapes.Shape.FillProperty, arrowIcon.GetResourceObservable("EffectMutedForegroundBrush"));
            arrowButton = new Button
            {
                Content = arrowIcon,
                Width = 22,
                Height = 22,
                MinWidth = 22,
                MinHeight = 22,
                Padding = new Thickness(0),
                Background = Avalonia.Media.Brushes.Transparent,
                BorderThickness = new Thickness(0),
                VerticalAlignment = VerticalAlignment.Center
            };
            ToolTip.SetTip(arrowButton, T("PreviewToggle"));
            arrowButton.Click += (_, _) =>
            {
                if (!_expandedStages.Add(previewKey)) _expandedStages.Remove(previewKey);
                Refresh(restoreFocus: true);
            };
            Grid.SetColumn(arrowButton, 1);
            header.Children.Add(arrowButton);
        }
        content.Children.Add(header);

        if (!string.IsNullOrEmpty(subtitle))
        {
            var sub = new TextBlock
            {
                Text = subtitle,
                FontSize = 11.5,
                TextWrapping = Avalonia.Media.TextWrapping.Wrap
            };
            sub.Bind(TextBlock.ForegroundProperty, sub.GetResourceObservable("EffectMutedForegroundBrush"));
            content.Children.Add(sub);
        }

        if (isExpanded)
        {
            var status = new TextBlock { FontSize = 11, TextWrapping = Avalonia.Media.TextWrapping.Wrap, IsVisible = false };
            status.Bind(TextBlock.ForegroundProperty, status.GetResourceObservable("EffectMutedForegroundBrush"));
            var previewBox = new Border
            {
                CornerRadius = new CornerRadius(4),
                ClipToBounds = true,
                BorderThickness = new Thickness(1),
                Margin = new Thickness(0, 4, 0, 0)
            };
            previewBox.Bind(Border.BorderBrushProperty, previewBox.GetResourceObservable("EffectBorderBrush"));

            if (Model)
            {
                var meshView = new ProceduralMeshPreviewView { Height = 136, HorizontalAlignment = HorizontalAlignment.Stretch };
                previewBox.Child = meshView;
                _stagePreviewSlots[previewKey] = new StagePreviewSlot(index, null, meshView, status);
            }
            else
            {
                var checker = new Controls.ColorSwatch { Color = Avalonia.Media.Colors.Transparent };
                var solid = new Border { Background = new Avalonia.Media.SolidColorBrush(Avalonia.Media.Color.Parse("#181A20")) };
                var showChecker = _previewCheckerToggle.IsChecked != false;
                checker.IsVisible = showChecker;
                solid.IsVisible = !showChecker;
                var img = new Image { Stretch = Avalonia.Media.Stretch.Uniform, HorizontalAlignment = HorizontalAlignment.Stretch, VerticalAlignment = VerticalAlignment.Stretch };
                previewBox.HorizontalAlignment = HorizontalAlignment.Left;
                previewBox.Width = 128;
                previewBox.Height = 128;
                previewBox.Child = new Grid { Children = { solid, checker, img } };
                _stagePreviewSlots[previewKey] = new StagePreviewSlot(index, img, null, status);
            }
            content.Children.Add(previewBox);
            content.Children.Add(status);
        }

        button.Content = content;
        button.Click += (_, _) =>
        {
            _selected = index;
            _selectedStage = null;
            Refresh(restoreFocus: true);
        };
        button.AddHandler(PointerPressedEvent, (_, e) =>
        {
            if (arrowButton is not null && IsDescendantOf(e.Source, arrowButton)) return;
            if (!e.GetCurrentPoint(button).Properties.IsLeftButtonPressed) return;
            if (index >= 0)
            {
                _dragSourceIndex = index;
                _dragTargetIndex = index;
                _dragStart = e.GetPosition(_flow);
                _dragActive = false;
            }
            e.Handled = true;
        }, Avalonia.Interactivity.RoutingStrategies.Tunnel);
        button.AddHandler(PointerMovedEvent, (_, e) =>
        {
            if (arrowButton is not null && IsDescendantOf(e.Source, arrowButton)) return;
            if (index < 0 || _dragSourceIndex != index) return;
            var pos = e.GetPosition(_flow);
            if (!_dragActive && Math.Abs(pos.Y - _dragStart.Y) > 6)
            {
                _dragActive = true;
                e.Pointer.Capture(button);
                button.Cursor = new Avalonia.Input.Cursor(Avalonia.Input.StandardCursorType.SizeNorthSouth);
            }
            if (!_dragActive) return;
            var target = _dragSourceIndex;
            for (var i = 0; i < _cards.Count; i++)
            {
                var bounds = _cards[i].Bounds;
                if (pos.Y >= bounds.Top && pos.Y <= bounds.Bottom) { target = _cardRows[i]; break; }
                if (pos.Y > bounds.Bottom) target = _cardRows[i];
            }
            _dragTargetIndex = target;
            for (var i = 0; i < _cards.Count; i++)
            {
                _cards[i].Opacity = _cardRows[i] == _dragSourceIndex ? 0.55 : _cardRows[i] == _dragTargetIndex ? 0.85 : 1.0;
            }
            e.Handled = true;
        }, Avalonia.Interactivity.RoutingStrategies.Tunnel);
        button.AddHandler(PointerReleasedEvent, (_, e) =>
        {
            if (arrowButton is not null && IsDescendantOf(e.Source, arrowButton)) return;
            if (e.InitialPressMouseButton != Avalonia.Input.MouseButton.Left) return;
            if (index < 0)
            {
                _selected = index;
                _selectedStage = null;
                Refresh(restoreFocus: true);
                e.Handled = true;
                return;
            }
            if (_dragSourceIndex != index) return;
            var from = _dragSourceIndex;
            var to = _dragTargetIndex;
            var wasDrag = _dragActive;
            _dragSourceIndex = -1;
            _dragTargetIndex = -1;
            _dragActive = false;
            button.Cursor = new Avalonia.Input.Cursor(Avalonia.Input.StandardCursorType.Hand);
            foreach (var c in _cards) c.Opacity = 1.0;
            if (wasDrag) e.Pointer.Capture(null);
            e.Handled = true;
            if (wasDrag && from != to)
            {
                MoveTo(from, to);
            }
            else
            {
                _selected = index;
                _selectedStage = null;
                Refresh(restoreFocus: true);
            }
        }, Avalonia.Interactivity.RoutingStrategies.Tunnel);
        if (!_workspace.IsReadOnly)
        {
            var items = new List<Control>();
            if (index == -1)
            {
                items.Add(BuildAddMenu(T("AddBelow"), 0));
            }
            else if (index >= 0)
            {
                var r = Recipe;
                var count = Model ? r.Modifiers.Length : r.Operations.Length;
                items.Add(BuildAddMenu(T("AddBelow"), index + 1));
                items.Add(new Separator());
                var place = _cards.Count; // the card is added to the list below
                var up = new MenuItem { Header = T("Up"), IsEnabled = place > 0 };
                up.Click += (_, _) => MoveTo(index, _cardRows[place - 1]);
                var down = new MenuItem { Header = T("Down"), IsEnabled = place < CardCount(r) - 1 };
                down.Click += (_, _) => MoveTo(index, _cardRows[place + 1]);
                var remove = new MenuItem { Header = T("Remove"), IsEnabled = Model || count > 1 };
                remove.Click += (_, _) => Remove(index);
                items.Add(up);
                items.Add(down);
                items.Add(new Separator());
                items.Add(remove);
            }
            else if (index == -2)
            {
                var r = Recipe;
                var count = Model ? r.Modifiers.Length : r.Operations.Length;
                items.Add(BuildAddMenu(T("AddAtEnd"), count));
            }
            if (items.Count > 0)
                button.ContextMenu = new ContextMenu { ItemsSource = items };
        }
        if (index >= 0) { _cards.Add(button); _cardRows.Add(index); }
        _flow.Children.Add(button);
    }
    private MenuItem BuildAddMenu(string header, int insertIndex)
    {
        var choices = Model ? ProceduralResourceSchema.ModifierNames : ProceduralResourceSchema.PixelNames;
        var children = new List<MenuItem>();
        for (var i = 0; i < choices.Length; ++i)
        {
            var kind = i;
            if (!Model && ProceduralResourceSchema.IsMaterialOnly((uint)kind) && ProceduralResourceSchema.Name(_node.Definition.Kind) != "ProceduralMaterial") continue;
            if (!Model && !ProceduralResourceSchema.IsAuthorable((uint)kind)) continue;
            var item = new MenuItem { Header = T((Model ? "Modifier." : "Pixel.") + choices[i]) };
            var tip = StageDescription((Model ? "ModifierDesc." : "PixelDesc.") + choices[i]);
            if (!string.IsNullOrEmpty(tip)) ToolTip.SetTip(item, tip);
            item.Click += (_, _) => Add(kind, insertIndex);
            children.Add(item);
        }
        return new MenuItem { Header = header, ItemsSource = children };
    }

    private bool _needsLanguageRefresh;

    private void LanguageChanged(object? sender, EventArgs e)
    {
        _previewCheckerToggle.Content = T("PreviewCheckerboard");
        if (!IsVisible)
        {
            _needsLanguageRefresh = true;
            return;
        }
        Refresh();
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == IsVisibleProperty && IsVisible && _needsLanguageRefresh)
        {
            _needsLanguageRefresh = false;
            Refresh();
        }
    }
    private void NodesChanged(object? sender, NotifyCollectionChangedEventArgs e)
    {
        if (_queued) return;
        _queued = true;
        Dispatcher.UIThread.Post(() =>
        {
            _queued = false;
            if (!IsVisible) return;
            if (!_workspace.Nodes.Any(n => n.Id == _nodeId)) { CloseWorkspace(); return; }
            Refresh();
        });
    }
    private void NodeChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (!_refreshing && e.PropertyName is nameof(GraphNodeViewModel.Parameters) or nameof(GraphNodeViewModel.Definition) or
            nameof(GraphNodeViewModel.ChildGraph)) Refresh();
    }
    private bool _suppressInspectorRebuild;

    private void Save(ProceduralRecipe recipe)
    {
        try
        {
            _refreshing = true;
            _node.Workspace.ApplyProceduralRecipe(_node, recipe);
            _status.Text = "";
        }
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or ArgumentException)
        {
            _status.Text = T("Invalid") + " " + error.Message;
        }
        finally { _refreshing = false; }
        Refresh();
    }
    private void Button(Panel parent, string key, Action action)
    {
        var button = new Button { Content = T(key), MinHeight = 26, Padding = new Thickness(10, 3), Margin = new Thickness(0) };
        button.Classes.Add("editor-action");
        button.Click += (_, _) => action();
        parent.Children.Add(button);
    }
    private void Choice(Panel parent, string key, IEnumerable<string> names, int selected, Action<int> set)
    {
        var box = new ComboBox { ItemsSource = names.ToArray(), SelectedIndex = selected, HorizontalAlignment = HorizontalAlignment.Stretch, MinHeight = 26 };
        box.SelectionChanged += (_, _) => { if (!_refreshing && box.SelectedIndex >= 0) set(box.SelectedIndex); };
        parent.Children.Add(new TextBlock { Text = T(key) });
        parent.Children.Add(box);
    }
    private void ChoiceText(Panel parent, string label, IEnumerable<string> names, int selected, Action<int> set)
    {
        var box = new ComboBox { ItemsSource = names.ToArray(), SelectedIndex = selected, HorizontalAlignment = HorizontalAlignment.Stretch, MinHeight = 26 };
        box.SelectionChanged += (_, _) => { if (!_refreshing && box.SelectedIndex >= 0) set(box.SelectedIndex); };
        parent.Children.Add(new TextBlock { Text = label });
        parent.Children.Add(box);
    }
    private void Number(Panel parent, string label, float value, Action<float> set, Control? side = null)
    {
        var box = new TextBox { Text = value.ToString("G9", CultureInfo.InvariantCulture), HorizontalAlignment = HorizontalAlignment.Stretch, MinHeight = 26, Height = 26 };
        var committed = value;
        void Commit(bool live)
        {
            if (_refreshing || !IsVisible) return;
            if (float.TryParse(box.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out var number) &&
                float.IsFinite(number) && number != committed)
            {
                var prev = _suppressInspectorRebuild;
                _suppressInspectorRebuild = live;
                try
                {
                    set(number);
                    committed = number;
                }
                catch (Exception error) when (error is ArgumentException or InvalidOperationException or InvalidDataException)
                {
                    _status.Text = T("Invalid") + " " + error.Message;
                }
                finally
                {
                    _suppressInspectorRebuild = prev;
                }
            }
        }
        box.TextChanged += (_, _) => Commit(live: true);
        box.KeyDown += (_, e) => { if (e.Key == Avalonia.Input.Key.Enter) { Commit(live: false); e.Handled = true; } };
        box.LostFocus += (_, _) => Commit(live: false);
        var row = new Grid { ColumnDefinitions = new ColumnDefinitions("120,*"), ColumnSpacing = 8 };
        row.Children.Add(new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center, TextTrimming = Avalonia.Media.TextTrimming.CharacterEllipsis });
        Grid.SetColumn(box, 1);
        row.Children.Add(box);
        if (side is not null)
        {
            row.ColumnDefinitions.Add(new ColumnDefinition(GridLength.Auto));
            Grid.SetColumn(side, 2);
            row.Children.Add(side);
        }
        parent.Children.Add(row);
    }
    // #114: a value is a pin of the producer node only if it is exposed.
    private Button ExposeButton(string label, bool exposed, Action<bool> set)
    {
        var button = Controls.ParameterEditorHost.CreateActionButton("ExposePin", Models.Appearance.EditorIcon.Pin);
        if (exposed) button.Bind(ForegroundProperty, button.GetResourceObservable("EffectSelectionBorderBrush"));
        Avalonia.Automation.AutomationProperties.SetName(button, $"{T("ExposePin")}: {label}");
        ToolTip.SetTip(button, T(exposed ? "HidePinHelp" : "ExposePinHelp"));
        button.Click += (_, _) => set(!exposed);
        return button;
    }
    private void TextField(Panel parent, string label, string? value, string placeholder, Action<string> set)
    {
        var committed = value ?? "";
        var box = new TextBox
        {
            Text = committed,
            PlaceholderText = placeholder,
            HorizontalAlignment = HorizontalAlignment.Stretch,
            MinHeight = 26,
            Height = 26
        };
        void Commit()
        {
            if (_refreshing || !IsVisible) return;
            var next = (box.Text ?? "").Trim();
            if (next == committed) return;
            committed = next;
            set(next);
        }
        box.KeyDown += (_, e) => { if (e.Key == Avalonia.Input.Key.Enter) { Commit(); e.Handled = true; } };
        box.LostFocus += (_, _) => Commit();
        var row = new Grid { ColumnDefinitions = new ColumnDefinitions("120,*"), ColumnSpacing = 8 };
        row.Children.Add(new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center, TextTrimming = Avalonia.Media.TextTrimming.CharacterEllipsis });
        Grid.SetColumn(box, 1);
        row.Children.Add(box);
        parent.Children.Add(row);
    }
    // #114: a graph the cards cannot show (a node that is not installed, a circle, no result). The editor changes
    // nothing in it; undo, replacing the node or installing its definition brings the cards back.
    private void ShowUnreadable(string problem)
    {
        _selected = -1; _selectedStage = null;
        _cards.Clear(); _cardRows.Clear(); _stagePreviewSlots.Clear();
        _flow.Children.Clear(); _inspector.Children.Clear(); _toolbar.Children.Clear();
        _flowScroll.ContextMenu = null;
        ClearTexturePreview();
        _texturePreview.IsVisible = false;
        if (!UseDocumentNavigation) Button(_toolbar, "Back", CloseWorkspace);
        _flow.Children.Add(new TextBlock { Name = "UnreadableGraph", Text = T("CannotShow") + " " + problem, TextWrapping = Avalonia.Media.TextWrapping.Wrap });
        _status.Text = "";
    }

    private void Refresh(bool restoreFocus = false)
    {
        if (_refreshing || !IsVisible || _workspace is null) return;
        var currentNode = _workspace.Nodes.FirstOrDefault(n => n.Id == _nodeId);
        if (currentNode is null)
        {
            CloseWorkspace();
            return;
        }
        if (_suppressInspectorRebuild)
        {
            RefreshTexturePreview();
            return;
        }
        var hadFocus = restoreFocus || IsKeyboardFocusWithin && TopLevel.GetTopLevel(this)?.FocusManager?.GetFocusedElement() is not TextBox;
        _refreshing = true;
        try
        {
            if (!ReferenceEquals(_observedNode, currentNode))
            {
                if (_observedNode is not null) _observedNode.PropertyChanged -= NodeChanged;
                _observedNode = currentNode;
                _observedNode.PropertyChanged += NodeChanged;
            }
            ProceduralRecipe r;
            try { r = Recipe; }
            catch (InvalidDataException error) { ShowUnreadable(error.Message); return; }
            _texturePreview.IsVisible = true;
            var stageCount = Model ? r.Modifiers.Length : r.Operations.Length;
            if (_selectedStage is { } selectedId)
                _selected = Model ? Array.FindIndex(r.Modifiers, m => m.Id == selectedId) : Array.FindIndex(r.Operations, op => op.Id == selectedId);
            if (_selected >= stageCount) _selected = -1;
            _selectedStage = _selected < 0 ? null : Model ? r.Modifiers[_selected].Id : r.Operations[_selected].Id;
            _inspector.IsEnabled = !_workspace.IsReadOnly;
            _breadcrumb.Text = T(ProceduralResourceSchema.Name(_node.Definition.Kind)!) + " / " + T("Flow");
            _cards.Clear(); _cardRows.Clear();
            ClearStageBitmaps();
            _stagePreviewSlots.Clear();
            _flow.Children.Clear(); _inspector.Children.Clear();
            _toolbar.Children.Clear();
            if (!UseDocumentNavigation)
            {
                Button(_toolbar, "Back", CloseWorkspace);
                _toolbar.Children.Add(_breadcrumb);
            }
            Button(_toolbar, "Compile", () => { try { _ = LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(_workspace.CreateSnapshot()); _status.Text = T("Valid"); } catch (Exception error) { _status.Text = T("Invalid") + " " + error.Message; } });
            if (_workspace.IsReadOnly)
            {
                _flowScroll.ContextMenu = null;
            }
            else
            {
                var flowMenuItems = new List<Control>();
                if (_selected >= -1)
                {
                    flowMenuItems.Add(BuildAddMenu(T("AddBelow"), Math.Clamp(_selected + 1, 0, stageCount)));
                    flowMenuItems.Add(BuildAddMenu(T("AddAtEnd"), stageCount));
                }
                else
                {
                    flowMenuItems.Add(BuildAddMenu(T("Add"), stageCount));
                }
                _flowScroll.ContextMenu = new ContextMenu { ItemsSource = flowMenuItems };
            }
            Card(T(Model ? "Shape" : "Resolution"), -1, BaseStageId, StageSummary(r, -1));
            if (_selected == -1)
            {
                _inspector.Children.Add(new TextBlock { Text = T(Model ? "Shape" : "Resolution"), FontSize = 17 });
                var baseDesc = StageDescription(Model ? "ShapeDesc" : "ResolutionDesc");
                if (!string.IsNullOrEmpty(baseDesc))
                {
                    var descBlock = new TextBlock { Text = baseDesc, FontSize = 11.5, TextWrapping = Avalonia.Media.TextWrapping.Wrap };
                    descBlock.Bind(TextBlock.ForegroundProperty, descBlock.GetResourceObservable("EffectMutedForegroundBrush"));
                    _inspector.Children.Add(descBlock);
                }
            if (Model)
            {
                var shapeIndices = Enumerable.Range(1, ProceduralResourceSchema.ShapeNames.Length - 1).ToArray();
                if (r.Shape == 0) shapeIndices = [0, .. shapeIndices];
                Choice(_inspector, "Shape", shapeIndices.Select(idx => T("Shape." + ProceduralResourceSchema.ShapeNames[idx])),
                    Math.Max(0, Array.IndexOf(shapeIndices, r.Shape)), i => Save(Recipe with { Shape = shapeIndices[i] }));
                Number(_inspector, T("SegmentsU"), r.SegmentsU, v => Save(Recipe with { SegmentsU = Whole(v, 256) }));
                Number(_inspector, T("SegmentsV"), r.SegmentsV, v => Save(Recipe with { SegmentsV = Whole(v, 128) }));
                Vector(_inspector, "Size", r.Size, v => Save(Recipe with { Size = v }));
                Number(_inspector, T("InnerRadius"), r.InnerRadius, v => Save(Recipe with { InnerRadius = v }));
                Number(_inspector, T("Sweep"), r.SweepDegrees, v => Save(Recipe with { SweepDegrees = v }));
                Number(_inspector, T("Turns"), r.Turns, v => Save(Recipe with { Turns = v }));
                Number(_inspector, T("TubeRadius"), r.TubeRadius, v => Save(Recipe with { TubeRadius = v }));
                Toggle(_inspector, "Capped", r.Capped, b => Save(Recipe with { Capped = b }));
                Choice(_inspector, "Pivot", new[] { "Center", "Base", "Tip", "Origin", "Custom", "Start", "End", "Vertex" }.Select(n => T("Pivot." + n)),
                    (int)r.PivotMode, i => Save(Recipe with { PivotMode = (uint)i }));
                Vector(_inspector, "Pivot", r.Pivot, v => Save(Recipe with { Pivot = v }));
                if (r.PivotMode == 7) Number(_inspector, T("PivotVertex"), r.PivotVertex, v => Save(Recipe with { PivotVertex = Whole(v, 65535, true) }));
            }
            else
            {
                Choice(_inspector, "Resolution", new[] { "16", "32", "64", "128", "256", "512", "1024" },
                    (int)Math.Log2(r.Resolution) - 4, i => Save(Recipe with { Resolution = 1 << (i + 4) }));
                if (ProceduralResourceSchema.Name(_node.Definition.Kind) == "ProceduralMaterial")
                {
                    Choice(_inspector, "Blend", new[] { T("Alpha"), T("Additive") }, r.Blend == "alpha" ? 0 : 1,
                        i => Save(Recipe with { Blend = i == 0 ? "alpha" : "additive" }));
                    Number(_inspector, T("Emission"), r.Emission, v => Save(Recipe with { Emission = v }));
                    Toggle(_inspector, "DoubleSided", r.DoubleSided, b => Save(Recipe with { DoubleSided = b }));
                }
            }
            }
            var count = Model ? r.Modifiers.Length : r.Operations.Length;
            var stack = StackOf(r);
            _numbers = new int[count];
            for (var place = 0; place < stack.Count; ++place)
                foreach (var row in stack[place].Rows) _numbers[row] = place + 1;
            var resultShown = false;
            void ShowResult()
            {
                resultShown = true;
                Card(T("Result"), -2, subtitle: StageSummary(r, -2));
            }
            foreach (var cell in stack)
            {
                if (cell.Unused && !resultShown) ShowResult(); // what does not reach the result stands below it
                if (cell.IsChip)
                {
                    Chip(r, cell);
                    if (!cell.Rows.Contains(_selected)) continue;
                }
                var index = cell.IsChip ? _selected : cell.Rows[0];
                var slot = index;
                var names = Model ? ProceduralResourceSchema.ModifierNames : ProceduralResourceSchema.PixelNames;
                var kind = Model ? r.Modifiers[index].Kind : (int)r.Operations[index].Kind;
                var kindKey = (Model ? "Modifier." : "Pixel.") + names[kind];
                var customName = Model ? r.Modifiers[index].Name : r.Operations[index].Name;
                var title = StageLabel(index, kindKey, customName);
                var stageId = Model ? r.Modifiers[index].Id : r.Operations[index].Id;
                if (!cell.IsChip) Card(title, index, stageId, StageSummary(r, index), [.. StageBadges(r, index), .. cell.Unused ? [T("Unused")] : Array.Empty<string>()], arrow: !cell.Unused);
                if (_selected != index) continue;
                var stage = _inspector;
                stage.Children.Add(new TextBlock { Text = title, FontSize = 17 });
                var stageDesc = StageDescription((Model ? "ModifierDesc." : "PixelDesc.") + names[kind]);
                if (!string.IsNullOrEmpty(stageDesc))
                {
                    var descBlock = new TextBlock { Text = stageDesc, FontSize = 11.5, TextWrapping = Avalonia.Media.TextWrapping.Wrap };
                    descBlock.Bind(TextBlock.ForegroundProperty, descBlock.GetResourceObservable("EffectMutedForegroundBrush"));
                    stage.Children.Add(descBlock);
                }
                TextField(stage, T("Name"), customName, T(kindKey), next =>
                {
                    var normalized = string.IsNullOrWhiteSpace(next) ? null : next;
                    if (Model) Modify(slot, x => x with { Name = normalized });
                    else Pixel(slot, x => x with { Name = normalized });
                });
                if (Model)
                {
                    var m = r.Modifiers[index];
                    Toggle(stage, "Enabled", (m.Flags & 1) != 0, b => Modify(slot, x => x with { Flags = b ? x.Flags | 1u : x.Flags & ~1u }));
                    Toggle(stage, "Animated", (m.Flags & 16) != 0, b => Modify(slot, x => x with { Flags = b ? x.Flags | 16u : x.Flags & ~16u }));
                    if (m.Kind is <= 5 or 9 or 10) Choice(stage, "Axis", new[] { "X", "Y", "Z" }, m.Axis, a => Modify(slot, x => x with { Axis = a }));
                    if (m.Kind is 10 or 11) Number(stage, T("Count"), m.Count, v => Modify(slot, x => x with { Count = Whole(v, 64) }));
                    if (m.Kind == 5) Number(stage, T("Parameter.Octaves"), m.Count, v => Modify(slot, x => x with { Count = Whole(v, 8) }));
                    if (m.Kind == 5) Number(stage, T("Seed"), m.Seed, v => Modify(slot, x => x with { Seed = Whole(v, 1000000, true) }));
                    Toggle(stage, "CustomPivot", (m.Flags & 2) != 0, b => Modify(slot, x => x with { Flags = b ? x.Flags | 2u : x.Flags & ~2u }));
                    if (m.Kind == 9) Toggle(stage, "KeepOriginal", (m.Flags & 8) != 0, b => Modify(slot, x => x with { Flags = b ? x.Flags | 8u : x.Flags & ~8u }));
                    if (m.Kind == 10) Toggle(stage, "RadialArray", (m.Flags & 4) != 0, b => Modify(slot, x => x with { Flags = b ? x.Flags | 4u : x.Flags & ~4u }));
                }
                else
                {
                    var op = r.Operations[index];
                    var sources = new[] { T("Pixel.UV") }.Concat(r.Operations.Take(slot).Select((source, i) =>
                        StageLabel(i, "Pixel." + ProceduralResourceSchema.PixelNames[source.Kind], source.Name))).ToArray();
                    for (var c = 0; c < ProceduralResourceSchema.PixelInputCount(op.Kind); ++c)
                    {
                        var component = c;
                        var label = op.Kind is >= 40 and <= 42 ? "Component" + "XYZW"[c] : c == 0 ? "InputA" : op.Kind == 39 ? "Phase" : "InputB";
                        Choice(stage, label, sources, (int)ProceduralResourceSchema.PixelInput(op, c),
                            v => Pixel(slot, x => ProceduralResourceSchema.WithPixelInput(x, component, (uint)v)));
                    }
                    if (op.Kind == 28) Choice(stage, "Parameter.Channel", new[] { "X / R", "Y / G", "Z / B", "W / A" },
                        (int)op.Values[0], v => Pixel(slot, x => x with { Values = x.Values.Select((value, i) => i == 0 ? (float)v : value).ToArray() }));
                    if (op.Kind == 44) Choice(stage, "Parameter.SpriteCell", new[] { T("SpriteCell.Current"), T("SpriteCell.Next") },
                        (int)op.Values[0], v => Pixel(slot, x => x with { Values = x.Values.Select((value, i) => i == 0 ? (float)v : value).ToArray() }));
                    if (op.Kind == 45) Choice(stage, "Parameter.SpriteValue",
                        new[] { T("SpriteValue.Phase"), T("SpriteValue.FramePosition"), T("SpriteValue.FrameCount"), T("SpriteValue.Blend") },
                        (int)op.Values[0], v => Pixel(slot, x => x with { Values = x.Values.Select((value, i) => i == 0 ? (float)v : value).ToArray() }));
                    if (op.Kind == 38)
                    {
                        var name = new TextBox { Text = op.ParameterName ?? "Parameter", PlaceholderText = T("ParameterName") };
                        name.LostFocus += (_, _) => Pixel(slot, x => x with { ParameterName = name.Text ?? "" });
                        stage.Children.Add(name);
                        Choice(stage, "Width", new[] { "Scalar", "Vector2", "Vector3", "Vector4" }, op.ParameterWidth - 1,
                            v => Pixel(slot, x => x with { ParameterWidth = v + 1 }));
                    }
                    Number(stage, T("Seed"), op.Seed, v => Pixel(slot, x => x with { Seed = Whole(v, 1000000, true) }));
                }
                var data = Model ? r.Modifiers[index].Values : r.Operations[index].Values;
                for (var j = 0; j < data.Length; ++j)
                {
                    var parameter = Model ? ModelParameter(kind, j) : PixelParameter(kind, j);
                    if (parameter is null || !Model && kind is 28 or 44 or 45 && j == 0 || Model && (j == 15 || j >= 12 && (r.Modifiers[index].Flags & 2) == 0)) continue;
                    var component = j;
                    var label = parameter is null ? T("Value") + " " + j : LocalizationService.Shared.Get(ProceduralResourceSchema.ParameterLabelKey(Model, parameter));
                    Number(stage, label, data[j], v =>
                    {
                        if (Model) Modify(slot, x => { var a = (float[])x.Values.Clone(); a[component] = v; return x with { Values = a }; });
                        else Pixel(slot, x => { var a = (float[])x.Values.Clone(); a[component] = v; return x with { Values = a }; });
                    }, Model ? ExposeButton(label, ProceduralResourceSchema.IsOuterPin(r.Modifiers[index], j), exposed => Modify(slot, x => x with
                        {
                            Exposed = exposed ? x.Exposed | 1u << component : x.Exposed & ~(1u << component)
                        }))
                        : !ProceduralResourceSchema.CanExpose((uint)kind, j) ? null
                        : ExposeButton(label, ProceduralResourceSchema.IsOuterPin(r.Operations[index], j), exposed => Pixel(slot, x => x with
                        {
                            Exposed = exposed ? x.Exposed | 1u << component : x.Exposed & ~(1u << component)
                        })));
                }
            }
            if (!resultShown) ShowResult();
            if (_selected == -2)
            {
                _inspector.Children.Add(new TextBlock { Text = T("Result"), FontSize = 17 });
                if (!Model) Choice(_inspector, "Output", r.Operations.Select((op, i) => StageLabel(i, "Pixel." + ProceduralResourceSchema.PixelNames[op.Kind], op.Name)),
                    (int)r.OutputRegister - 1, v => Save(Recipe with { OutputRegister = (uint)v + 1 }));
                if (!Model && ProceduralResourceSchema.Name(_node.Definition.Kind) == "ProceduralMaterial") OutputChannelsEditor(r);
                _inspector.Children.Add(new TextBlock { Text = StageSummary(r, -2), TextWrapping = Avalonia.Media.TextWrapping.Wrap });
            }
        }
        finally { _refreshing = false; }
        if (hadFocus)
        {
            FocusSelected();
        }
        RefreshTexturePreview();
    }
    // The Procedural Material RGBA output mapping (post-process.md §1.4): off = the Output operation's colour.
    private void OutputChannelsEditor(ProceduralRecipe r)
    {
        _inspector.Children.Add(new TextBlock { Text = T("OutputChannels"), FontSize = 15, Margin = new Avalonia.Thickness(0, 8, 0, 0) });
        Toggle(_inspector, "OutputChannels.Custom", r.OutputChannels is not null, b => Save(Recipe with
        {
            OutputChannels = b ? Enumerable.Range(0, 4).Select(c => new ProceduralOutputChannel { Register = Recipe.OutputRegister, Channel = c }).ToArray() : null
        }));
        if (r.OutputChannels is not { } channels) return;
        _inspector.Children.Add(new TextBlock { Text = T("OutputChannels.Help"), TextWrapping = Avalonia.Media.TextWrapping.Wrap });
        var sources = new[] { T("OutputChannel.Constant") }.Concat(r.Operations.Select((op, i) =>
            StageLabel(i, "Pixel." + ProceduralResourceSchema.PixelNames[op.Kind], op.Name))).ToArray();
        for (var c = 0; c < 4; ++c)
        {
            var lane = c;
            var name = "RGBA"[c].ToString();
            void Set(Func<ProceduralOutputChannel, ProceduralOutputChannel> edit)
            {
                var next = (ProceduralOutputChannel[])Recipe.OutputChannels!.Clone();
                next[lane] = edit(next[lane]);
                Save(Recipe with { OutputChannels = next });
            }
            ChoiceText(_inspector, string.Format(T("OutputChannel.Source"), name), sources, (int)(channels[c].Register ?? 0),
                v => Set(x => x with { Register = v == 0 ? null : (uint)v }));
            if (channels[c].Register is null)
                Number(_inspector, T("OutputChannel.Constant") + " " + name, channels[c].Constant, v => Set(x => x with { Constant = v }));
            else
                ChoiceText(_inspector, string.Format(T("OutputChannel.Component"), name), new[] { "X / R", "Y / G", "Z / B", "W / A" },
                    channels[c].Channel, v => Set(x => x with { Channel = v }));
        }
    }
    private void Toggle(Panel parent, string key, bool value, Action<bool> set)
    {
        var box = new CheckBox { Content = T(key), IsChecked = value };
        box.IsCheckedChanged += (_, _) => { if (!_refreshing) set(box.IsChecked == true); };
        parent.Children.Add(box);
    }
    private static string? ModelParameter(int kind, int index) => ProceduralResourceSchema.ModelParameterName(kind, index);
    private static string? PixelParameter(int kind, int index) => ProceduralResourceSchema.PixelParameterName(kind, index);
    private void Vector(Panel parent, string key, float[] values, Action<float[]> set)
    {
        for (var i = 0; i < 3; ++i)
        {
            var axis = i;
            Number(parent, T(key) + " " + "XYZ"[i], values[i], v => { var next = (float[])values.Clone(); next[axis] = v; set(next); });
        }
    }
    private uint Whole(float v, uint maximum, bool zero = false) =>
        v == MathF.Floor(v) && v >= (zero ? 0 : 1) && v <= maximum ? (uint)v : throw new ArgumentException(T("IntegerRange"));
    private void Modify(int index, Func<ProceduralModifier, ProceduralModifier> edit)
    {
        var r = Recipe; var a = (ProceduralModifier[])r.Modifiers.Clone(); a[index] = edit(a[index]); Save(r with { Modifiers = a });
    }
    private void Pixel(int index, Func<ProceduralPixelOperation, ProceduralPixelOperation> edit)
    {
        var r = Recipe; var a = (ProceduralPixelOperation[])r.Operations.Clone(); a[index] = edit(a[index]); Save(r with { Operations = a });
    }
    private void Add(int kind, int? insertAt = null)
    {
        var r = Recipe;
        if (Model)
        {
            var insertIndex = Math.Clamp(insertAt ?? (_selected >= -1 ? _selected + 1 : r.Modifiers.Length), 0, r.Modifiers.Length);
            var created = ProceduralGeometryGraph.CreateModifier(kind);
            var list = r.Modifiers.ToList();
            list.Insert(insertIndex, created);
            _selected = insertIndex;
            _selectedStage = created.Id;
            Save(r with { Modifiers = list.ToArray() });
        }
        else
        {
            var insertIndex = Math.Clamp(insertAt ?? (_selected >= -1 ? _selected + 1 : r.Operations.Length), 0, r.Operations.Length);
            var created = ProceduralResourceSchema.CreatePixel((uint)kind, (uint)insertIndex, r.Operations);
            var list = r.Operations.ToList();
            list.Insert(insertIndex, created);
            _selected = insertIndex;
            _selectedStage = created.Id;
            if (insertIndex == r.Operations.Length)
            {
                Save(r with { Operations = list.ToArray(), OutputRegister = (uint)list.Count });
            }
            else
            {
                RemapPixels(r, list.ToArray());
            }
        }
    }
    private void MoveTo(int from, int to)
    {
        var r = Recipe;
        var count = Model ? r.Modifiers.Length : r.Operations.Length;
        if (from < 0 || from >= count || to < 0 || to >= count || from == to) return;
        _selected = to;
        if (Model)
        {
            var list = r.Modifiers.ToList();
            var item = list[from];
            list.RemoveAt(from);
            list.Insert(to, item);
            Save(r with { Modifiers = list.ToArray() });
        }
        else
        {
            var list = r.Operations.ToList();
            var item = list[from];
            list.RemoveAt(from);
            list.Insert(to, item);
            RemapPixels(r, list.ToArray());
        }
    }
    private void Remove(int index)
    {
        var r = Recipe;
        if (Model)
        {
            _selected = Math.Min(index, r.Modifiers.Length - 2);
            _selectedStage = null;
            Save(r with { Modifiers = r.Modifiers.Where((_, i) => i != index).ToArray() });
        }
        else
        {
            _selected = r.Operations.Length > 1 ? Math.Min(index, r.Operations.Length - 2) : -1;
            _selectedStage = null;
            RemapPixels(r, r.Operations.Where((_, i) => i != index).ToArray());
        }
        FocusSelected();
    }
    private void FocusSelected()
    {
        var card = _cardRows.IndexOf(_selected);
        if (card >= 0) _cards[card].Focus();
        else Focus();
    }
    private void RemapPixels(ProceduralRecipe old, ProceduralPixelOperation[] next)
    {
        if (next.Length == 0)
        {
            _status.Text = T("AtLeastOneOperation");
            return;
        }
        uint Map(uint register, uint limit)
        {
            if (register == 0) return 0;
            var index = Array.FindIndex(next, op => op.Id == old.Operations[register - 1].Id);
            if (index < 0) return 0;
            var mapped = (uint)index + 1;
            return mapped <= limit ? mapped : 0u;
        }
        var output = Map(old.OutputRegister, (uint)next.Length);
        Save(old with
        {
            Operations = next.Select((op, i) => ProceduralResourceSchema.MapPixelInputs(op, source => Map(source, (uint)i))).ToArray(),
            OutputRegister = output != 0 ? output : (uint)next.Length,
            // A mapped channel whose operation was removed becomes the constant 0.
            OutputChannels = old.OutputChannels?.Select(channel => channel.Register is { } register
                ? Map(register, (uint)next.Length) is var mapped and not 0 ? channel with { Register = mapped } : channel with { Register = null, Constant = 0 }
                : channel).ToArray()
        });
    }
}
