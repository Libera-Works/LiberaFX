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
using LiberaFx.ViewModels.Procedural;
using LiberaFx.Models.Appearance;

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
    // The name of an image node is that of its node file: a maths node has the name of the other graphs.
    private string T(string key) => key.StartsWith("Pixel.", StringComparison.Ordinal) ? ImageNodeText.Title(key["Pixel.".Length..]) : LocalizationService.Shared.Get("Procedural." + key);

    private ProceduralRecipe Recipe => ProceduralResourceSchema.ReadEffective(_node.BaseDefinition, _node.Parameters, _node.ChildGraph);
    private bool Model => ProceduralResourceSchema.Name(_node.Definition.Kind) == "ProceduralModel";
    private IReadOnlyList<GeometryRow> _rows = []; // of a model: row 0 is the first shape, row n is stage n - 1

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
        _pictureCost = new(_costs);
        IsVisible = false;
        Focusable = true;
        ContextRequested += (_, e) => e.Handled = true;
        AddFlowCardStyles();
        Controls.ParameterRow.FitNames(_inspector, 3, 1);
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
        _workspace.GraphRestored += GraphRestored;
        Refresh(); Focus();
        SyncExternalInspector(true);
    }
    public void CloseWorkspace()
    {
        SyncExternalInspector(false);
        ClearTexturePreview();
        LocalizationService.Shared.LanguageChanged -= LanguageChanged;
        if (_workspace is not null)
        {
            _workspace.Nodes.CollectionChanged -= NodesChanged;
            _workspace.GraphRestored -= GraphRestored;
        }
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

    private static string TextureMemory(int resolution) => ProceduralResourceSchema.MemoryText(ProceduralResourceSchema.TextureBytes(resolution));

    private string StageSummary(ProceduralRecipe r, int index)
    {
        if (index == -1)
        {
            if (Model)
            {
                return ModelSummary(0);
            }
            var res = $"{r.Resolution}×{r.Resolution}";
            if (ProceduralResourceSchema.Name(_node.Definition.Kind) == "ProceduralTexture") res += $" · {TextureMemory(r.Resolution)}";
            else
                res += $" · {(r.Blend == "alpha" ? T("Alpha") : T("Additive"))}";
            var resDesc = StageDescription("ResolutionDesc");
            return string.IsNullOrEmpty(resDesc) ? res : $"{res}\n{resDesc}";
        }
        if (index == -2) return T("ResultDesc." + ProceduralResourceSchema.Name(_node.Definition.Kind));
        if (Model) return ModelSummary(index + 1);
        var op = r.Operations[index];
        var inputCount = ProceduralResourceSchema.PixelInputCount(op.Kind);
        var inputs = inputCount > 0
            ? string.Join(", ", Enumerable.Range(0, inputCount).Where(c => c == 0 || !PictureCards.SecondInputMayBeEmpty(op.Kind) || op.InputB > 0).Select(c =>
            {
                var reg = ProceduralResourceSchema.PixelInput(op, c);
                return reg == 0 ? T("Pixel.UV") : $"#{Number((int)reg - 1)}{OutputName(r, ProceduralResourceSchema.PixelWire(op, c))}";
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
            var row = _rows[index + 1];
            if (row.CustomName is not null) list.Add(T(KindKey(row)));
            if (row.Modifier is { } m && (m.Flags & 1) == 0) list.Add(T("DisabledTag"));
            if (row.Modifier is { } animated && (animated.Flags & 16) != 0) list.Add(T("AnimatedTag"));
        }
        else
        {
            var op = r.Operations[index];
            if (!string.IsNullOrWhiteSpace(op.Name)) list.Add(T("Pixel." + ProceduralResourceSchema.PixelNames[op.Kind]));
            if (PictureCards.Choices(op.Kind) is { } choices)
                list.Add(LocalizationService.Shared.Get(PictureKindOptions.NameKey(choices.Texts, ProceduralResourceSchema.PixelMode(op.Kind)!.Value.Names[op.Mode])));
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
        if (!Model && index >= 0 && stageId is { } card) titleRow.Children.Add(new CardRunsMark(_pictureCost, card) { Margin = new Thickness(6, 0, 0, 0) });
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
                var img = new Image { Name = "StagePicture", Source = _stageBitmaps.GetValueOrDefault(previewKey), Stretch = Avalonia.Media.Stretch.Uniform, HorizontalAlignment = HorizontalAlignment.Stretch, VerticalAlignment = VerticalAlignment.Stretch };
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
                Controls.CardDrag.End(_cards[i]);
                if (_cardRows[i] == _dragSourceIndex) Controls.CardDrag.Begin(_cards[i]);
                else if (_cardRows[i] == _dragTargetIndex) Controls.CardDrag.Begin(_cards[i], .85);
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
            foreach (var c in _cards) Controls.CardDrag.End(c);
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
                var count = StageCount(r);
                var moves = !Model || _rows[index + 1].Inputs.Count > 0;
                items.Add(BuildAddMenu(T("AddBelow"), index + 1));
                items.Add(new Separator());
                var place = _cards.Count; // the card is added to the list below
                var up = new MenuItem { Header = T("Up"), IsEnabled = moves && place > 0 };
                up.Click += (_, _) => MoveTo(index, _cardRows[place - 1]);
                var down = new MenuItem { Header = T("Down"), IsEnabled = moves && place < CardCount(r) - 1 };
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
                items.Add(BuildAddMenu(T("AddAtEnd"), StageCount(r)));
            }
            if (items.Count > 0)
                button.ContextMenu = new ContextMenu { ItemsSource = items };
        }
        if (index >= 0) { _cards.Add(button); _cardRows.Add(index); }
        _flow.Children.Add(button);
    }
    private MenuItem BuildAddMenu(string header, int insertIndex)
    {
        var choices = Model ? GeometryChoices : ProceduralResourceSchema.PixelNames;
        var children = new List<MenuItem>();
        for (var i = 0; i < choices.Length; ++i)
        {
            var kind = i;
            if (!Model && ProceduralResourceSchema.IsMaterialOnly((uint)kind) && ProceduralResourceSchema.Name(_node.Definition.Kind) != "ProceduralMaterial") continue;
            if (!Model && ProceduralResourceSchema.IsTextureOnly((uint)kind) && ProceduralResourceSchema.Name(_node.Definition.Kind) != "ProceduralTexture") continue;
            if (!Model && !ProceduralResourceSchema.IsAuthorable((uint)kind)) continue;
            var key = Model ? KindKey(ProceduralGeometryGraph.Definition(choices[i])!) : "Pixel." + choices[i];
            var item = new MenuItem { Header = T(key) };
            var tip = StageDescription(DescriptionKey(key));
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
    private void NodesChanged(object? sender, NotifyCollectionChangedEventArgs e) => QueueRefresh();
    private void GraphRestored(object? sender, EventArgs e) => QueueRefresh(); // the names of Point Sets, the wires of a picture
    private void QueueRefresh()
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

    private void Save(ProceduralRecipe recipe) => Apply(() => _node.Workspace.ApplyProceduralRecipe(_node, recipe));
    private void Save(GraphSnapshot graph) => Apply(() => _node.Workspace.ApplyProceduralGraph(_node, graph));
    private void Apply(Action edit)
    {
        try
        {
            _refreshing = true;
            edit();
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
        var button = new Button { Content = T(key), MinHeight = InputSize.Height, Padding = new Thickness(10, 3), Margin = new Thickness(0) };
        button.Classes.Add("editor-action");
        button.Click += (_, _) => action();
        parent.Children.Add(button);
    }
    private void Choice(Panel parent, string key, IEnumerable<string> names, int selected, Action<int> set)
    {
        var box = new ComboBox { ItemsSource = names.ToArray(), SelectedIndex = selected, HorizontalAlignment = HorizontalAlignment.Stretch };
        box.SelectionChanged += (_, _) => { if (!_refreshing && box.SelectedIndex >= 0) set(box.SelectedIndex); };
        parent.Children.Add(Controls.ParameterRow.For("Procedural." + key, box));
    }
    private void ChoiceText(Panel parent, string label, IEnumerable<string> names, int selected, Action<int> set)
    {
        var box = new ComboBox { ItemsSource = names.ToArray(), SelectedIndex = selected, HorizontalAlignment = HorizontalAlignment.Stretch };
        box.SelectionChanged += (_, _) => { if (!_refreshing && box.SelectedIndex >= 0) set(box.SelectedIndex); };
        parent.Children.Add(Controls.ParameterRow.Named(label, null, box));
    }
    private void Number(Panel parent, string label, float value, Action<float> set, Control? side = null, (int Least, int Most)? whole = null, string? hint = null) =>
        parent.Children.Add(Controls.ParameterRow.Named(label, hint ?? (whole is { } range ? $"{range.Least}–{range.Most}" : null),
            NumberBox(value, set, whole), side is null ? [] : [side]));

    private TextBox NumberBox(float value, Action<float> set, (int Least, int Most)? whole = null)
    {
        var box = new TextBox { Text = NumberText.Show(value, CultureInfo.InvariantCulture, whole is not null), HorizontalAlignment = HorizontalAlignment.Stretch };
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
        Controls.NumberDrag.Enable(box, whole is not null, whole?.Least ?? double.NegativeInfinity, whole?.Most ?? double.PositiveInfinity);
        // A drag sets its value once, at the end.
        box.TextChanged += (_, _) => { if (!Controls.NumberDrag.IsDragging(box)) Commit(live: true); };
        box.KeyDown += (_, e) => { if (e.Key == Avalonia.Input.Key.Enter) { Commit(live: false); e.Handled = true; } };
        box.LostFocus += (_, _) => Commit(live: false);
        return box;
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
            HorizontalAlignment = HorizontalAlignment.Stretch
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
        parent.Children.Add(Controls.ParameterRow.Named(label, null, box));
    }
    internal bool IsCompiling { get; private set; }
    // Beside the window: steps of repeated pictures (#542) that nobody has calculated yet take seconds.
    internal async void CheckCompiles()
    {
        if (IsCompiling) return;
        var (graph, node) = (_workspace.CreateSnapshot(), _nodeId);
        IsCompiling = true;
        _status.Text = T("Checking");
        string said;
        try { await Task.Run(() => LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(graph)); said = T("Valid"); }
        catch (Exception error) { said = T("Invalid") + " " + error.Message; }
        finally { IsCompiling = false; }
        if (_nodeId == node) _status.Text = said;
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
            try { r = Recipe; _rows = Model ? ProceduralGeometryGraph.Read(_node.ChildGraph!) : []; }
            catch (InvalidDataException error) { ShowUnreadable(error.Message); return; }
            _texturePreview.IsVisible = true;
            var stageCount = StageCount(r);
            if (_selectedStage is { } selectedId)
                _selected = Enumerable.Range(0, stageCount).FirstOrDefault(index => StageId(r, index) == selectedId, -1);
            if (_selected >= stageCount) _selected = -1;
            _selectedStage = _selected < 0 ? null : StageId(r, _selected);
            _inspector.IsEnabled = !_workspace.IsReadOnly;
            _breadcrumb.Text = T(ProceduralResourceSchema.Name(_node.Definition.Kind)!) + " / " + T("Flow");
            _cards.Clear(); _cardRows.Clear();
            _stagePreviewSlots.Clear();
            _flow.Children.Clear(); _inspector.Children.Clear();
            _toolbar.Children.Clear();
            if (!UseDocumentNavigation)
            {
                Button(_toolbar, "Back", CloseWorkspace);
                _toolbar.Children.Add(_breadcrumb);
            }
            Button(_toolbar, "Compile", CheckCompiles);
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
            Card(T(Model ? KindKey(_rows[0]) : "Resolution"), -1, BaseStageId, StageSummary(r, -1));
            if (_selected == -1)
            {
                _inspector.Children.Add(new TextBlock { Text = T(Model ? KindKey(_rows[0]) : "Resolution"), FontSize = 17 });
                var baseDesc = StageDescription(Model ? DescriptionKey(KindKey(_rows[0])) : "ResolutionDesc");
                if (!string.IsNullOrEmpty(baseDesc))
                {
                    var descBlock = new TextBlock { Text = baseDesc, FontSize = 11.5, TextWrapping = Avalonia.Media.TextWrapping.Wrap };
                    descBlock.Bind(TextBlock.ForegroundProperty, descBlock.GetResourceObservable("EffectMutedForegroundBrush"));
                    _inspector.Children.Add(descBlock);
                }
            if (Model)
            {
                RowInspector(_inspector, 0);
            }
            else
            {
                // Only a texture keeps pixels; a material runs in the pixels of what it is on.
                var texture = ProceduralResourceSchema.Name(_node.Definition.Kind) == "ProceduralTexture";
                var sizes = Enumerable.Range((int)Math.Log2(ProceduralResourceSchema.MinimumResolution), 32)
                    .Select(power => 1L << power).TakeWhile(size => size <= ProceduralResourceSchema.MaximumResolution).Select(size => (int)size).ToArray();
                Choice(_inspector, "Resolution", sizes.Select(size => size + (texture ? $" · {TextureMemory(size)}" : "")),
                    Array.IndexOf(sizes, r.Resolution), i => Save(Recipe with { Resolution = sizes[i] }));
                if (texture)
                {
                    var memory = new TextBlock { Name = "TextureMemory", Text = string.Format(T("TextureMemory"), TextureMemory(r.Resolution)), FontSize = 11.5, TextWrapping = Avalonia.Media.TextWrapping.Wrap };
                    memory.Bind(TextBlock.ForegroundProperty, memory.GetResourceObservable("EffectMutedForegroundBrush"));
                    _inspector.Children.Add(memory);
                }
                else
                {
                    Choice(_inspector, "Blend", new[] { T("Alpha"), T("Additive"), T("Opaque"), T("Masked") },
                        Math.Max(0, Array.IndexOf(ProceduralResourceSchema.Blends, r.Blend)),
                        i => Save(Recipe with { Blend = ProceduralResourceSchema.Blends[i] }));
                    if (r.Blend == "masked") Number(_inspector, T("Cutoff"), r.Cutoff, v => Save(Recipe with { Cutoff = v }));
                    Number(_inspector, T("Emission"), r.Emission, v => Save(Recipe with { Emission = v }));
                    Toggle(_inspector, "DoubleSided", r.DoubleSided, b => Save(Recipe with { DoubleSided = b }));
                    Toggle(_inspector, "ReceivesFog", r.ReceivesFog, b => Save(Recipe with { ReceivesFog = b }));
                }
            }
            }
            var stack = StackOf(r);
            _numbers = new int[stageCount];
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
                var kind = Model ? _rows[index + 1].Pins?.Kind ?? -1 : (int)r.Operations[index].Kind;
                var kindKey = Model ? KindKey(_rows[index + 1]) : "Pixel." + ProceduralResourceSchema.PixelNames[kind];
                var customName = Model ? _rows[index + 1].CustomName : r.Operations[index].Name;
                var title = StageLabel(index, kindKey, customName);
                var stageId = StageId(r, index);
                if (!cell.IsChip) Card(title, index, stageId, StageSummary(r, index), [.. StageBadges(r, index), .. cell.Unused ? [T("Unused")] : Array.Empty<string>()], arrow: !cell.Unused && (!Model || _rows[index + 1].Inputs.Count > 0));
                if (_selected != index) continue;
                var stage = _inspector;
                stage.Children.Add(new TextBlock { Text = title, FontSize = 17 });
                var stageDesc = StageDescription(DescriptionKey(kindKey));
                if (!string.IsNullOrEmpty(stageDesc))
                {
                    var descBlock = new TextBlock { Text = stageDesc, FontSize = 11.5, TextWrapping = Avalonia.Media.TextWrapping.Wrap };
                    descBlock.Bind(TextBlock.ForegroundProperty, descBlock.GetResourceObservable("EffectMutedForegroundBrush"));
                    stage.Children.Add(descBlock);
                }
                TextField(stage, T("Name"), customName, T(kindKey), next =>
                {
                    var normalized = string.IsNullOrWhiteSpace(next) ? null : next;
                    if (Model) EditRow(slot + 1, row => row with { Name = normalized ?? GraphNodeDefinition.Find(row.Kind)!.Name });
                    else Pixel(slot, x => x with { Name = normalized });
                });
                if (Model)
                {
                    RowInspector(stage, index + 1);
                }
                else
                {
                    var op = r.Operations[index];
                    var sources = Sources(r, slot).Prepend((Label: T("Pixel.UV"), Source: 0u)).ToArray();
                    for (var c = 0; c < ProceduralResourceSchema.PixelInputCount(op.Kind); ++c)
                    {
                        var component = c;
                        if (op.Kind >= ProceduralResourceSchema.DivideKind)
                        {
                            var port = ImageNode(op.Kind).InputPorts![c];
                            ChoiceText(stage, LocalizationService.Shared.GetOrDefault(port.DisplayNameKey, port.Name),
                                PictureCards.InputValue(op.Kind, c) < 0 ? sources.Select(source => source.Label) : sources.Skip(1).Select(source => source.Label).Prepend(T("SeedInputNone")),
                                Array.FindIndex(sources, source => source.Source == ProceduralResourceSchema.PixelWire(op, component)),
                                v => Pixel(slot, x => ProceduralResourceSchema.WithPixelInput(x, component, sources[v].Source)));
                            continue;
                        }
                        var mayBeEmpty = c == 1 && PictureCards.SecondInputMayBeEmpty(op.Kind);
                        var label = c == 1 && PictureCards.HasSeedInput(op.Kind) ? "SeedInput" : op.Kind >= ProceduralResourceSchema.DisplaceKind ? PixelInputKey(op.Kind, c) : op.Kind is >= 40 and <= 42 ? "Component" + "XYZW"[c] : c == 0 ? "InputA" : op.Kind == 39 ? "Phase" : "InputB";
                        var labels = sources.Select(source => source.Label);
                        Choice(stage, label, mayBeEmpty ? labels.Skip(1).Prepend(T(label + "None")) : labels, Array.FindIndex(sources, source => source.Source == ProceduralResourceSchema.PixelWire(op, component)),
                            v => Pixel(slot, x => ProceduralResourceSchema.WithPixelInput(x, component, sources[v].Source)));
                    }
                    if (PictureCards.Has(op.Kind))
                    {
                        PictureCardInspector(stage, slot, r);
                        continue;
                    }
                    if (PictureNodeEditor.Has(op.Kind)) PictureEditor(stage, slot, op);
                    else if (ProceduralResourceSchema.PixelMode(op.Kind) is { } mode) ModeChoice(stage, slot, op, mode);
                    if (ProceduralResourceSchema.HasNormalChoice(op.Kind))
                        ChoiceText(stage, L("PictureNodes.Normal"), new[] { L("PictureNodes.Normal.Bent"), L("PictureNodes.Normal.Surface") }, op.OfSurface ? 1 : 0, v => Pixel(slot, x => x with { OfSurface = v == 1 }));
                    if (op.Kind == ProceduralResourceSchema.MaskKind)
                    {
                        for (var lane = 0; lane < 4; ++lane)
                        {
                            var to = lane;
                            Choice(stage, "Component" + "XYZW"[lane], new[] { "X / R", "Y / G", "Z / B", "W / A" }, (int)op.Values[lane],
                                v => Pixel(slot, x => x with { Values = x.Values.Select((value, i) => i == to ? (float)v : value).ToArray() }));
                        }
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
                    if (op.Kind < ProceduralResourceSchema.DisplaceKind && op.Kind != ProceduralResourceSchema.ColorRampKind || op.Kind is ProceduralResourceSchema.NoiseKind or ProceduralResourceSchema.CurlNoiseKind)
                        Number(stage, T("Seed"), op.Seed, v => Pixel(slot, x => x with { Seed = Whole(v, 1000000, true) }), whole: (0, 1000000));
                }
                if (Model ? _rows[index + 1].Modifier is null : kind == ProceduralResourceSchema.ColorRampKind) continue; // a ramp's values stand under it
                var data = Model ? _rows[index + 1].Modifier!.Values : r.Operations[index].Values;
                for (var j = 0; j < data.Length; ++j)
                {
                    var parameter = Model ? ModelParameter(kind, j) : PixelParameter(kind, j);
                    if (parameter is null || !Model && kind is 28 or 44 or 45 && j == 0 || !Model && !PictureCards.Uses(r.Operations[index], j) || Model && (j == 15 || j >= 12 && (_rows[index + 1].Modifier!.Flags & 2) == 0)) continue;
                    var component = j;
                    var label = Model ? LocalizationService.Shared.Get(ProceduralResourceSchema.ParameterLabelKey(true, parameter))
                        : LocalizationService.Shared.GetOrDefault(ProceduralResourceSchema.PixelLabelKey((uint)kind, parameter), ProceduralResourceSchema.PixelLabelName((uint)kind, parameter));
                    var hint = LocalizationService.Shared.GetHint(Model ? ProceduralResourceSchema.ParameterLabelKey(true, parameter) : ProceduralResourceSchema.PixelLabelKey((uint)kind, parameter));
                    Number(stage, label, data[j], v =>
                    {
                        if (Model) Modify(slot, x => { var a = (float[])x.Values.Clone(); a[component] = v; return x with { Values = a }; });
                        else Pixel(slot, x => { var a = (float[])x.Values.Clone(); a[component] = v; return x with { Values = a }; });
                    }, Model ? ExposeButton(label, ProceduralResourceSchema.IsOuterPin(_rows[index + 1].Modifier!, j), exposed => Modify(slot, x => x with
                        {
                            Exposed = exposed ? x.Exposed | 1u << component : x.Exposed & ~(1u << component)
                        }))
                        : !ProceduralResourceSchema.CanExpose((uint)kind, j) ? null
                        : ExposeButton(label, ProceduralResourceSchema.IsOuterPin(r.Operations[index], j), exposed => Pixel(slot, x => x with
                        {
                            Exposed = exposed ? x.Exposed | 1u << component : x.Exposed & ~(1u << component)
                        })), hint: hint);
                }
            }
            if (!resultShown) ShowResult();
            if (_selected == -2)
            {
                _inspector.Children.Add(new TextBlock { Text = T("Result"), FontSize = 17 });
                if (!Model)
                {
                    var sources = Sources(r, r.Operations.Length);
                    Choice(_inspector, "Output", sources.Select(source => source.Label), Array.FindIndex(sources, source => source.Source == r.OutputRegister),
                        v => Save(Recipe with { OutputRegister = sources[v].Source }));
                }
                if (!Model && ProceduralResourceSchema.Name(_node.Definition.Kind) == "ProceduralTexture") RepeatEditor(r);
                if (!Model && ProceduralResourceSchema.Name(_node.Definition.Kind) == "ProceduralMaterial")
                {
                    NormalSlotEditor(r);
                    OutputChannelsEditor(r);
                }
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
    private static string L(string key) => LocalizationService.Shared.Get(key);
    // The steps of a texture (#542).
    private void RepeatEditor(ProceduralRecipe r)
    {
        var box = new CheckBox { Content = L("PictureNodes.Repeat"), IsChecked = r.Repeat is not null };
        box.IsCheckedChanged += (_, _) =>
        {
            if (!_refreshing) Save(Recipe with { Repeat = box.IsChecked == true ? new() { Start = Recipe.OutputRegister, Next = Recipe.OutputRegister } : null });
        };
        _inspector.Children.Add(box);
        if (r.Repeat is { } repeat)
        {
            void Set(Func<ProceduralRepeat, ProceduralRepeat> edit) => Save(Recipe with { Repeat = edit(Recipe.Repeat!) });
            var sources = Sources(r, r.Operations.Length);
            ChoiceText(_inspector, L("PictureNodes.Repeat.Start"), sources.Select(source => source.Label), Array.FindIndex(sources, source => source.Source == repeat.Start), v => Set(x => x with { Start = sources[v].Source }));
            ChoiceText(_inspector, L("PictureNodes.Repeat.Next"), sources.Select(source => source.Label), Array.FindIndex(sources, source => source.Source == repeat.Next), v => Set(x => x with { Next = sources[v].Source }));
            Number(_inspector, L("PictureNodes.Repeat.Steps"), repeat.Steps, v => Set(x => x with { Steps = (int)v }), whole: (1, ProceduralResourceSchema.MaximumRepeatSteps));
            Number(_inspector, L("PictureNodes.Repeat.Cells"), repeat.Cells, v => Set(x => x with { Cells = (int)v }), whole: (ProceduralResourceSchema.MinimumRepeatCells, ProceduralResourceSchema.MaximumRepeatCells));
            ChoiceText(_inspector, L("PictureNodes.Repeat.Mirror"), new[] { L("PictureNodes.Repeat.NoMirror"), L("PictureNodes.Repeat.SixFold") }, repeat.SixFold ? 1 : 0, v => Set(x => x with { SixFold = v == 1 }));
            if (!repeat.SixFold)
                ChoiceText(_inspector, L("PictureNodes.Repeat.Outside"), new[] { L("PictureNodes.Repeat.Again"), L("PictureNodes.Repeat.KeepsStart") }, repeat.KeepsStart ? 1 : 0, v => Set(x => x with { KeepsStart = v == 1 }));
            Number(_inspector, L("PictureNodes.Repeat.Pictures"), repeat.Pictures, v => Set(x => x with { Pictures = (int)v }), whole: (1, ProceduralResourceSchema.MaximumRepeatPictures));
        }
        _inspector.Children.Add(new TextBlock { Text = L("PictureNodes.Repeat.Tip"), FontSize = 11.5, TextWrapping = Avalonia.Media.TextWrapping.Wrap });
    }
    // The Normal slot of a material (#490).
    private void NormalSlotEditor(ProceduralRecipe r)
    {
        var sources = Sources(r, r.Operations.Length).Prepend((Label: L("PictureNodes.Normal.Own"), Source: 0u)).ToArray();
        ChoiceText(_inspector, L("PictureNodes.Normal"), sources.Select(source => source.Label), Array.FindIndex(sources, source => source.Source == r.NormalRegister),
            v => Save(Recipe with { NormalRegister = sources[v].Source }));
        if (r.NormalRegister != 0)
            ChoiceText(_inspector, L("PictureNodes.NormalIs"), new[] { L("PictureNodes.NormalIs.Picture"), L("PictureNodes.NormalIs.World") }, r.NormalInWorld ? 1 : 0, v => Save(Recipe with { NormalInWorld = v == 1 }));
        _inspector.Children.Add(new TextBlock { Text = L("PictureNodes.Normal.Tip"), FontSize = 11.5, TextWrapping = Avalonia.Media.TextWrapping.Wrap });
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
        var sources = Sources(r, r.Operations.Length).Prepend((Label: T("OutputChannel.Constant"), Source: 0u)).ToArray();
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
            ChoiceText(_inspector, string.Format(T("OutputChannel.Source"), name), sources.Select(source => source.Label),
                Array.FindIndex(sources, source => source.Source == (channels[lane].Register ?? 0)), v => Set(x => x with { Register = v == 0 ? null : sources[v].Source }));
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
        var boxes = Enumerable.Range(0, 3).Select(axis =>
        {
            var box = NumberBox(values[axis], v => { var next = (float[])values.Clone(); next[axis] = v; set(next); });
            Avalonia.Automation.AutomationProperties.SetName(box, T(key) + " " + "XYZ"[axis]);
            return box;
        }).ToArray();
        parent.Children.Add(Controls.ParameterRow.For("Procedural." + key, Controls.NumberCell.Parts(boxes)));
    }
    private uint Whole(float v, uint maximum, bool zero = false) =>
        v == MathF.Floor(v) && v >= (zero ? 0 : 1) && v <= maximum ? (uint)v : throw new ArgumentException(T("IntegerRange"));
    private void Pixel(int index, Func<ProceduralPixelOperation, ProceduralPixelOperation> edit)
    {
        var r = Recipe; var a = (ProceduralPixelOperation[])r.Operations.Clone(); a[index] = edit(a[index]); Save(r with { Operations = a });
    }
    private void Add(int kind, int? insertAt = null)
    {
        var r = Recipe;
        if (Model)
        {
            AddRow(ProceduralGeometryGraph.Definition(GeometryChoices[kind])!.Kind, Math.Clamp(insertAt ?? (_selected >= -1 ? _selected + 1 : _rows.Count - 1), 0, _rows.Count - 1));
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
        var count = StageCount(r);
        if (from < 0 || from >= count || to < 0 || to >= count || from == to) return;
        if (Model) { MoveRow(from + 1, to + 1); return; }
        _selected = to;
        var list = r.Operations.ToList();
        var item = list[from];
        list.RemoveAt(from);
        list.Insert(to, item);
        RemapPixels(r, list.ToArray());
    }
    private void Remove(int index)
    {
        var r = Recipe;
        if (Model)
        {
            RemoveRow(index + 1);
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
        uint Map(uint source, uint limit) => PixelSource.Map(source, row => MapRow(row, limit));
        uint MapRow(uint register, uint limit)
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
            Operations = next.Select((op, i) => ProceduralResourceSchema.MapPixelInputs(op, row => MapRow(row, (uint)i))).ToArray(),
            OutputRegister = output != 0 ? output : (uint)next.Length,
            NormalRegister = Map(old.NormalRegister, (uint)next.Length),
            Repeat = old.Repeat is { } repeat ? repeat with { Start = Map(repeat.Start, (uint)next.Length), Next = Map(repeat.Next, (uint)next.Length) } : null,
            // A mapped channel whose operation was removed becomes the constant 0.
            OutputChannels = old.OutputChannels?.Select(channel => channel.Register is { } register
                ? Map(register, (uint)next.Length) is var mapped and not 0 ? channel with { Register = mapped } : channel with { Register = null, Constant = 0 }
                : channel).ToArray()
        });
    }
}
