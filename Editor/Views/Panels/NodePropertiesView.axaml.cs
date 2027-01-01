using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Timeline;
using LiberaFx.Views.Windows;

namespace LiberaFx.Views.Panels;

public partial class NodePropertiesView : UserControl
{
    private double _preferredLabelWidth = 124;
    private NodePropertiesPaneViewModel? _observedPane;
    private GraphWorkspaceViewModel? _materialGraph;
    private Guid? _materialRenderer;
    private bool _inspectorAttached;

    public NodePropertiesView()
    {
        InitializeComponent();
        LiberaFx.Views.Controls.ComboBoxTexts.KeepChoice(RootFixedStepRateBox, () => (DataContext as NodePropertiesPaneViewModel)?.RootFixedStepRateIndex);
        AttachedToVisualTree += (_, _) =>
        {
            _inspectorAttached = true;
            LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
            RefreshLocalizedText();
            ObserveInspector();
        };
        DetachedFromVisualTree += (_, _) =>
        {
            _inspectorAttached = false;
            LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
            if (_observedPane is not null)
            {
                _observedPane.PropertyChanged -= OnInspectorChanged;
                _observedPane.Graph.Document.PropertyChanged -= OnDocumentChanged;
            }
            _observedPane = null;
            if (_materialParameterGraph is not null) _materialParameterGraph.History.StateChanged -= OnMaterialParameterHistory;
            _materialParameterGraph = null;
            GlobalGameIoHost.Content = null;
        };
        DataContextChanged += (_, _) => { RefreshLocalizedText(); ObserveInspector(); };
    }

    private void OnRootGoesOnClick(object? sender, RoutedEventArgs e)
    {
        if (sender is Control { DataContext: RootGoesOnItem item } && DataContext is NodePropertiesPaneViewModel pane) pane.ShowGoesOn(item);
    }

    private void OnEditEffectTagsClick(object? sender, RoutedEventArgs e)
    {
        if (sender is not Control control || DataContext is not NodePropertiesPaneViewModel pane) return;
        var graph = pane.Graph.Document;
        LiberaFx.Views.Graph.GraphEditorView.ShowTagPicker(control, graph.EffectTags,
            tags => graph.RunAuthoringAction(() => graph.SetEffectTags(tags)));
    }

    // #125: the Render View names the project already uses. The other effects' files are read off the UI thread.
    private async void OnRenderViewNamesClick(object? sender, RoutedEventArgs e)
    {
        if (sender is not Button button || DataContext is not NodePropertiesPaneViewModel pane) return;
        var root = button == RootRenderViewNames;
        var node = pane.InspectorNode;
        var names = await pane.RenderViewNamesAsync();
        if (DataContext != pane || pane.InspectorNode != node) return; // another card was selected meanwhile
        ShowRenderViewNames(button, names, name =>
        {
            if (root) pane.RootRenderView = name;
            else pane.SpawnableRenderView = name;
        });
    }

    internal static MenuFlyout ShowRenderViewNames(Control anchor, IReadOnlyList<string> names, Action<string> choose)
    {
        var menu = new MenuFlyout();
        foreach (var name in names)
        {
            var item = new MenuItem { Header = new TextBlock { Text = name } }; // a TextBlock: '_' is not an access key
            item.Click += (_, _) => choose(name);
            menu.Items.Add(item);
        }
        menu.ShowAt(anchor);
        return menu;
    }

    private void ObserveInspector()
    {
        if (_observedPane is not null)
        {
            _observedPane.PropertyChanged -= OnInspectorChanged;
            _observedPane.Graph.Document.PropertyChanged -= OnDocumentChanged;
        }
        _observedPane = _inspectorAttached ? DataContext as NodePropertiesPaneViewModel : null;
        if (_observedPane is not null)
        {
            _observedPane.PropertyChanged += OnInspectorChanged;
            _observedPane.Graph.Document.PropertyChanged += OnDocumentChanged;
        }
        RefreshMaterialInspector();
    }

    private void OnDocumentChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
    }

    private void OnInspectorChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(NodePropertiesPaneViewModel.VisibleParameters)) UpdateParameterColumns(ParameterHeader.Bounds.Width);
        if (e.PropertyName is nameof(NodePropertiesPaneViewModel.InspectorNode) or nameof(NodePropertiesPaneViewModel.Graph))
        {
            if (_observedPane is not null)
            {
                _observedPane.Graph.Document.PropertyChanged -= OnDocumentChanged;
                _observedPane.Graph.Document.PropertyChanged += OnDocumentChanged;
            }
            RefreshMaterialInspector();
        }
    }

    private bool _codeLeaves;

    private void RefreshMaterialInspector()
    {
        var pane = DataContext as NodePropertiesPaneViewModel;
        var node = pane?.InspectorNode;
        var topologyVisible = LiberaFx.Models.Graph.ParticleAuthoringCapabilities.TrailChainAvailable &&
            node is not null && pane is not null && pane.Graph.Nodes.Contains(node) &&
            LiberaFx.Models.Graph.ParticleTopology.IsContainer(node.Definition.Kind);
        ParticleTopologyHost.Content = topologyVisible
            ? new LiberaFx.Views.Graph.ParticleTopologyEditorView(pane!.Graph, node!.Id) : null;
        ParticleTopologyHost.IsVisible = topologyVisible;
        // #361: an input or output card has a type to choose.
        var typed = node is not null && pane!.Graph.BoundaryChoices(node).Count > 1;
        if (!typed) BoundaryTypeHost.Content = null;
        else if (BoundaryTypeHost.Content is not LiberaFx.Views.Graph.BoundaryTypeView type || !type.Shows(pane!.Graph, node!.Id))
            BoundaryTypeHost.Content = new LiberaFx.Views.Graph.BoundaryTypeView(pane!.Graph, node!.Id);
        BoundaryTypeHost.IsVisible = typed;
        // #612: the inputs and outputs of a Code node, on its card and while its text is open.
        // An edit loads the cards again, and for that moment none is selected: the list stays until it is over, and the keyboard in it.
        if (node is null && CodeHost.Content is not null && !_codeLeaves)
        {
            Avalonia.Threading.Dispatcher.UIThread.Post(() =>
            {
                _codeLeaves = true;
                try { RefreshMaterialInspector(); }
                finally { _codeLeaves = false; }
            });
            return;
        }
        var code = node is null ? null : pane!.Graph.CodePath(node);
        if (code is null) CodeHost.Content = null;
        else if (CodeHost.Content is not LiberaFx.Views.Graph.CodeInspectorView pins || !pins.Shows(pane!.Graph, code))
            CodeHost.Content = new LiberaFx.Views.Graph.CodeInspectorView(pane!.Graph, code);
        CodeHost.IsVisible = code is not null;
        // #359: the list of a CPU particle, on its card and on the stage cards that have a pin for each attribute.
        var attributes = node is not null && pane!.Graph.Nodes.Contains(node) && pane.Graph.HasParticleAttributes(node);
        if (!attributes) ParticleAttributesHost.Content = null;
        else if (ParticleAttributesHost.Content is not LiberaFx.Views.Graph.ParticleAttributesView shown || !shown.Shows(pane!.Graph, node!.Id))
            ParticleAttributesHost.Content = new LiberaFx.Views.Graph.ParticleAttributesView(pane!.Graph, node!.Id);
        ParticleAttributesHost.IsVisible = attributes;
        var noise = node is not null && pane!.Graph.Nodes.Contains(node) && node.BaseDefinition.Kind.Value is NoiseCard.Kind or NoiseCard.CurlKind or TileCard.Kind;
        NoiseToolsHost.Content = noise ? LiberaFx.Views.Procedural.NoiseCardTools.ForNode(pane!.Graph, node!) : null;
        NoiseToolsHost.IsVisible = noise;
        RefreshMaterialParameters();
        RefreshGlobalGameIo();
        // #341: a Ribbon card of particles has links too; a Direct Draw's has no particles.
        var renderer = node is not null && (LiberaFx.Models.Graph.CpuParticleSchema.IsRenderer(node.Definition.Kind) ||
            LiberaFx.Models.Graph.RibbonRendererSchema.Is(node.Definition.Kind) &&
            LiberaFx.Services.Assets.ParticleMaterialBindingAuthoring.Resolve(pane!.Graph.CreateSnapshot(), node.Id) is not null) ? node.Id : (Guid?)null;
        if (ReferenceEquals(_materialGraph, pane?.Graph) && _materialRenderer == renderer) return;
        _materialGraph = pane?.Graph; _materialRenderer = renderer;
        ParticleMaterialLinksHost.Content = renderer is { } id && pane is not null
            ? new LiberaFx.Views.Graph.ParticleMaterialBindingsView(pane.Graph, id) : null;
        ParticleMaterialLinksHost.IsVisible = renderer is not null;
    }

    // #300: the parameters a material can read (an Engine Material), or passes (a Render Output, with a check box each).
    private string? _materialParameterText;
    private GraphWorkspaceViewModel? _materialParameterGraph;

    // Undo, or another editor of the same text, changed the names: the check boxes follow.
    private void OnMaterialParameterHistory(object? sender, EventArgs e) => Avalonia.Threading.Dispatcher.UIThread.Post(() =>
    {
        if (_inspectorAttached && _materialParameterText is not null && (DataContext as NodePropertiesPaneViewModel)?.InspectorNode is { } node &&
            MaterialParameterPins.Text(node.Parameters) != _materialParameterText) RefreshMaterialParameters();
    });

    private void RefreshMaterialParameters()
    {
        _materialParameterText = null;
        if (_materialParameterGraph is not null) _materialParameterGraph.History.StateChanged -= OnMaterialParameterHistory;
        _materialParameterGraph = _inspectorAttached ? (DataContext as NodePropertiesPaneViewModel)?.Graph : null;
        if (_materialParameterGraph is not null) _materialParameterGraph.History.StateChanged += OnMaterialParameterHistory;
        var pane = DataContext as NodePropertiesPaneViewModel;
        var node = pane?.InspectorNode;
        Control? content = null;
        if (pane is not null && node is not null && node.Definition.TypeName == "EngineMaterial")
            content = MaterialParametersView.ForInspector(LocalizationService.Shared.Get("MaterialParameters.MaterialNote"));
        else if (pane is not null && node is not null && node.Definition.Kind.Value == RenderGraphSchema.OutputKind)
        {
            // A Point Attributes card's output has columns instead, and no material.
            if (RenderGraphSchema.RendererDefinition(node.Parameters) is not { } owner ||
                node.Definition.Parameters.Any(parameter => parameter.Id == PointAttributeColumns.Parameter)) content = null;
            else if (!MaterialParameterPins.Supports(owner.Kind))
                content = new TextBlock { Text = LocalizationService.Shared.Get("MaterialParameters.CannotCarry"), TextWrapping = Avalonia.Media.TextWrapping.Wrap };
            else
            {
                var text = _materialParameterText = MaterialParameterPins.Text(node.Parameters);
                var names = MaterialParameterPins.Names(text).ToList();
                content = MaterialParametersView.ForInspector(LocalizationService.Shared.Get("MaterialParameters.OutputNote"), names, (name, on) =>
                {
                    if (on == names.Contains(name)) return;
                    if (on) names.Add(name); else names.Remove(name);
                    pane.Graph.SetParameter(node, MaterialParameterPins.Parameter, System.Text.Json.JsonSerializer.SerializeToElement(string.Join(", ", names)));
                }, MaterialParameterPins.IsSprite(owner.Kind));
            }
        }
        MaterialParametersHost.Content = content;
        MaterialParametersHost.IsVisible = content is not null;
    }

    private void OnLanguageChanged(object? sender, EventArgs e)
    {
        RefreshLocalizedText();
        RefreshMaterialParameters();
        RefreshGlobalGameIo();
    }

    // #290: which global a Game I/O card with scope Global uses.
    private void RefreshGlobalGameIo()
    {
        var pane = DataContext as NodePropertiesPaneViewModel;
        var node = _inspectorAttached ? pane?.InspectorNode : null;
        var shown = node is not null && pane!.Graph.Nodes.Contains(node) && LiberaFx.Models.Graph.GlobalGameIoCard.KindOf(node.BaseDefinition.Kind) is not null;
        GlobalGameIoHost.Content = shown ? new GlobalGameIoCardView(pane!.Graph, node!) : null;
        GlobalGameIoHost.IsVisible = shown;
    }

    private void OnTogglePinClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is NodePropertiesPaneViewModel pane) pane.TogglePin();
    }

    private void OnParameterDividerDrag(object? sender, VectorEventArgs e)
    {
        _preferredLabelWidth = Math.Clamp(ParameterHeader.ColumnDefinitions[0].Width.Value + e.Vector.X, ParameterRow.LeastLabel,
            Math.Max(ParameterRow.LeastLabel, ParameterHeader.Bounds.Width - ParameterRow.LeastInput(1)));
        UpdateParameterColumns(ParameterHeader.Bounds.Width);
    }

    private void OnParameterHeaderSizeChanged(object? sender, SizeChangedEventArgs e) =>
        UpdateParameterColumns(e.NewSize.Width);

    private void UpdateParameterColumns(double width)
    {
        var shown = (DataContext as NodePropertiesPaneViewModel)?.VisibleParameters ?? [];
        var parts = shown.Select(parameter => parameter.Type switch { "vector4" => 4, "vector3" => 3, "vector2" => 2, _ => 1 }).DefaultIfEmpty(1).Max();
        var buttons = 3 + (shown.Any(parameter => parameter.ShowPublish) ? 1 : 0) + (shown.Any(parameter => parameter.CanHaveFormula) ? 1 : 0);
        var labelWidth = new GridLength(ParameterRow.LabelWidth(_preferredLabelWidth, width, parts, buttons));
        // With no values shown there is no width of the list to go by.
        NodeNameRow.ColumnDefinitions[0].Width = width > 0 ? labelWidth : new GridLength(_preferredLabelWidth);
        ParameterHeader.ColumnDefinitions[0].Width = labelWidth;
        ParameterList.SetValue(ParameterEditorHost.LabelColumnWidthProperty, labelWidth);
    }

    private void RefreshLocalizedText()
    {
        if (DataContext is NodePropertiesPaneViewModel pane) pane.RefreshLocalizedText();
    }

    private void OnDisconnectClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is NodePropertiesPaneViewModel pane &&
            sender is Button { Tag: GraphConnectionViewModel connection })
        {
            pane.Graph.DisconnectConnection(connection);
        }
    }

    // #351 Vertex Animation.
    private async void OnChooseVertexAnimationClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not NodePropertiesPaneViewModel pane || TopLevel.GetTopLevel(this) is not { StorageProvider: { } storage }) return;
        try
        {
            var files = await storage.OpenFilePickerAsync(new Avalonia.Platform.Storage.FilePickerOpenOptions
            {
                Title = LocalizationService.Shared.Get("VertexAnimation.ChooseButton"),
                AllowMultiple = true, // a model, or a model with its finished textures
                FileTypeFilter = [new Avalonia.Platform.Storage.FilePickerFileType("glTF (.glb), OpenEXR (.exr)")
                    { Patterns = ["*" + LiberaFx.Services.Bake.VertexAnimationSource.Extension, "*" + LiberaFx.Services.Bake.VertexAnimationSource.TextureExtension] }]
            });
            var paths = files.Where(file => file.Path.IsFile).Select(file => file.Path.LocalPath).ToArray();
            foreach (var file in files) file.Dispose();
            var textures = paths.Where(path => Path.GetExtension(path).Equals(LiberaFx.Services.Bake.VertexAnimationSource.TextureExtension, StringComparison.OrdinalIgnoreCase)).ToArray();
            var models = paths.Except(textures).ToArray();
            if (models.Length > 1) pane.Graph.ReportStatus(LocalizationService.Shared.Get("VertexAnimation.OneModel"));
            // A model alone takes its movement from its own file; textures alone belong to the model of the card.
            else if (paths.Length > 0) await pane.ReadVertexAnimationAsync(models.FirstOrDefault(), textures);
        }
        catch (Exception exception) { pane.Graph.ReportStatus(HandlerFailure.Report(this, exception, "Vertex Animation")); }
    }

    private async void OnReadVertexAnimationClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not NodePropertiesPaneViewModel pane) return;
        try { await pane.ReadVertexAnimationAsync(); }
        catch (Exception exception) { pane.Graph.ReportStatus(HandlerFailure.Report(this, exception, "Vertex Animation")); }
    }

    // #115 Point File.
    private async void OnChoosePointFileClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not NodePropertiesPaneViewModel { InspectorNode: { } node } pane) return;
        try
        {
            if (await LiberaFx.Views.PointSets.PointFileImportLauncher.ChooseAsync(this, several: false) is [var path])
                await LiberaFx.Views.PointSets.PointFileImportLauncher.ReplaceAsync(this, pane.Graph, node, path);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException or InvalidOperationException) { pane.Graph.ReportStatus(exception.Message); }
        catch (Exception exception) { pane.Graph.ReportStatus(HandlerFailure.Report(this, exception, "Point File")); }
    }

    private async void OnReadPointFileClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not NodePropertiesPaneViewModel pane) return;
        try { await pane.ReadPointFileAsync(); }
        catch (Exception exception) { pane.Graph.ReportStatus(HandlerFailure.Report(this, exception, "Point File")); }
    }

    private async void OnPointFileValueNamed(object? sender, RoutedEventArgs e)
    {
        if (sender is TextBox { DataContext: PointFileValueRow row } box) await row.RenameAsync(box.Text);
    }

    private async void OnPointFileValueKeyDown(object? sender, KeyEventArgs e)
    {
        if (e.Key != Key.Enter || sender is not TextBox { DataContext: PointFileValueRow row } box) return;
        e.Handled = true;
        await row.RenameAsync(box.Text);
    }

    // #215 Point Set libraries.
    private void OnSavePointSetLibraryClick(object? sender, RoutedEventArgs e) =>
        (DataContext as NodePropertiesPaneViewModel)?.SavePointSetLibrary();

    private void OnUsePointSetLibraryClick(object? sender, RoutedEventArgs e) =>
        (DataContext as NodePropertiesPaneViewModel)?.UsePointSetLibrary();

    private void OnMakePointSetLibraryLocalClick(object? sender, RoutedEventArgs e) =>
        (DataContext as NodePropertiesPaneViewModel)?.MakePointSetLibraryLocal();

    private async void OnEditGroupCurvesClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not NodePropertiesPaneViewModel pane ||
            TopLevel.GetTopLevel(this) is not Window owner) return;
        try
        {
            using var editor = pane.CreateGroupCurveEditor();
            var window = new Window
            {
                Title = LocalizationService.Shared.Get("Panels.EditGroupCurves"),
                Width = 1100, Height = 650, MinWidth = 650, MinHeight = 350,
                Content = new CurveEditorView { DataContext = editor }
            };
            await window.ShowDialog(owner);
        }
        catch (Exception ex) { HandlerFailure.Report(this, ex, "Inspector"); }
    }

    private async void OnConfigureGroupItemsClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not NodePropertiesPaneViewModel pane ||
            pane.Graph.SelectedNode is not { IsGraphGroup: true } group ||
            TopLevel.GetTopLevel(this) is not Window owner) return;
        try { await new GroupExposedEditorWindow(pane.Graph, group.Id).ShowDialog(owner); }
        catch (Exception ex) { HandlerFailure.Report(this, ex, "Inspector"); }
    }
}
