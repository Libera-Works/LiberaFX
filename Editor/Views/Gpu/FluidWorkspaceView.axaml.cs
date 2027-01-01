using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Platform.Storage;
using Avalonia.VisualTree;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Gpu;

/// <summary>The screen of a Fluid 2D or Fluid 3D node. Its settings are the Inspector.</summary>
public partial class FluidWorkspaceView : UserControl
{
    public FluidWorkspaceViewModel? Workspace { get; private set; }
    public event EventHandler? CloseRequested;
    private ActiveGraphProvider? _inspectorProvider;
    private bool _needsLanguageRefresh;

    public FluidWorkspaceView()
    {
        InitializeComponent();
        Controls.ParameterRow.FitNames(NodeInspector, 4, 0);
        ExportFormat.ItemsSource = new[] { "json", "packets", "resources" };
        ExportFormat.SelectedItem = "packets";
        InspectorContainer.Child = null;
    }

    public void UseDocumentNavigation()
    {
        BackButton.IsVisible = Breadcrumb.IsVisible = false;
    }

    private void SyncExternalInspector(bool attach)
    {
        if (attach && TopLevel.GetTopLevel(this)?.DataContext is LiberaFx.ViewModels.Main.MainViewModel main)
            _inspectorProvider = main.ActiveGraphProvider;
        if (_inspectorProvider is null) return;
        if (attach && IsVisible && Workspace is { } vm)
        {
            _inspectorProvider.ActiveGpuContainerId = vm.ContainerId;
            _inspectorProvider.ActiveGpuInspector = InspectorHost;
        }
        else if (ReferenceEquals(_inspectorProvider.ActiveGpuInspector, InspectorHost))
        {
            _inspectorProvider.ActiveGpuInspector = null;
            _inspectorProvider.ActiveGpuContainerId = null;
        }
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        ThemeSettingsService.EditorColorsChanged += OnAppearanceChanged;
        LocalizationService.Shared.LanguageChanged += OnAppearanceChanged;
        SyncExternalInspector(true);
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        SyncExternalInspector(false);
        ThemeSettingsService.EditorColorsChanged -= OnAppearanceChanged;
        LocalizationService.Shared.LanguageChanged -= OnAppearanceChanged;
        base.OnDetachedFromVisualTree(e);
    }

    private void OnAppearanceChanged(object? sender, EventArgs e)
    {
        if (!IsVisible || Workspace is null) _needsLanguageRefresh = true;
        else Refresh();
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property != IsVisibleProperty) return;
        SyncExternalInspector(IsVisible);
        if (!IsVisible || !_needsLanguageRefresh) return;
        _needsLanguageRefresh = false;
        Refresh();
    }

    public void Open(GraphWorkspaceViewModel graph, Guid container)
    {
        DisposeWorkspace();
        Workspace = new(graph, container);
        Workspace.Refreshed += OnRefreshed;
        Workspace.StatusChanged += OnStatusChanged;
        graph.PropertyChanged += OnGraphPropertyChanged;
        IsVisible = true;
        Refresh();
        Focus();
    }

    public void CloseWorkspace()
    {
        DisposeWorkspace();
        IsVisible = false;
        CloseRequested?.Invoke(this, EventArgs.Empty);
    }

    private void DisposeWorkspace()
    {
        SyncExternalInspector(false);
        if (Workspace is not { } vm) return;
        vm.Refreshed -= OnRefreshed;
        vm.StatusChanged -= OnStatusChanged;
        vm.Graph.PropertyChanged -= OnGraphPropertyChanged;
        vm.Dispose();
        Workspace = null;
    }

    private void OnGraphPropertyChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphWorkspaceViewModel.FadedNodes)) Refresh();
    }

    private void OnStatusChanged(object? sender, EventArgs e) => Status.Text = Workspace?.Status;

    private void OnRefreshed(object? sender, EventArgs e)
    {
        if (Workspace is { } vm && vm.Graph.Nodes.All(node => node.Id != vm.ContainerId)) CloseWorkspace();
        else Refresh();
    }

    private void Run(Action action)
    {
        try { action(); }
        catch (Exception e) when (e is ArgumentException or InvalidOperationException or GpuValidationException or IOException or InvalidDataException or FormatException or OverflowException)
        { Status.Text = e is GpuValidationException gpu ? string.Join("\n", gpu.Diagnostics.Select(d => d.Message)) : e.Message; }
    }

    private void Refresh()
    {
        if (Workspace is not { } vm) return;
        Breadcrumb.Text = vm.Breadcrumb;
        CellCount.Text = (vm.State.Fluid3D is { } volume ? Fluid3DCompiler.CellCount(volume) : (ulong)vm.State.Fluid2D!.Width * vm.State.Fluid2D.Height)
            .ToString(CultureInfo.InvariantCulture);
        BuildPublishedFields();
        BuildFluidOverview(vm);
        // #391: a fluid that is off at the checked quality levels takes its cards with it.
        if (vm.Graph.FadedNodes.Contains(vm.ContainerId))
            foreach (var card in FlowPanel.Children.OfType<Border>()) NotDrawnSurface.SetIsFaded(card, true);
        NodeInspector.Children.Clear();
        if (vm.State.Fluid3D is not null) BuildFluid3DInspector();
        else BuildFluidInspector();
        DiagnosticText.Text = string.Join("\n", vm.Diagnostics.Select(d => $"{d.Code} · {d.NodeId}/{d.PinId}\n{d.Message}"));
        DiagnosticsSeparator.IsVisible = DiagnosticsHeading.IsVisible = DiagnosticText.IsVisible = vm.Diagnostics.Count > 0;
        Status.Text = vm.Status;
        SyncExternalInspector(true);
    }

    private Button Button(string label, Action action)
    {
        var button = new Button { Content = label, HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch };
        button.Click += (_, _) => Run(action);
        return button;
    }

    private void OnCompile(object? sender, RoutedEventArgs e) => Workspace?.ValidateSources();
    private void OnBack(object? sender, RoutedEventArgs e) => CloseWorkspace();

    private void OnKeyDown(object? sender, KeyEventArgs e)
    {
        var shortcuts = ShortcutService.Shared;
        if (e.Key == Key.Escape) CloseWorkspace();
        else if ((e.Source as Visual)?.GetSelfAndVisualAncestors().Any(item => item is TextBox or NumericUpDown or ComboBox) == true) return;
        else if (shortcuts.Matches("undo", e)) Workspace?.Graph.History.Undo();
        else if (shortcuts.Matches("redo", e)) Workspace?.Graph.History.Redo();
        else return;
        e.Handled = true;
    }

    private async void OnExport(object? sender, RoutedEventArgs e)
    {
        if (Workspace is not { } vm || TopLevel.GetTopLevel(this) is not { } top) return;
        try
        {
            var format = (string)ExportFormat.SelectedItem!;
            var source = GpuParticleEditorService.Export(vm.State, format);
            var extension = format == "packets" ? "packets.json" : format;
            var file = await top.StorageProvider.SaveFilePickerAsync(new()
            {
                Title = LocalizationService.Shared.Get("Gpu.ExportTitle"),
                SuggestedFileName = GpuParticleEditorService.SafeFileName(vm.State.Program.Id) + "." + extension,
                DefaultExtension = extension,
                FileTypeChoices = [new FilePickerFileType(format) { Patterns = ["*." + extension] }]
            });
            if (file is null) return;
            var destination = file.TryGetLocalPath() ?? throw new IOException("Atomic GPU export requires a local destination.");
            await WholeFile.WriteAsync(destination, System.Text.Encoding.UTF8.GetBytes(source));
            if (format != "json")
            {
                var metadata = System.Text.Json.JsonSerializer.Serialize(
                    GpuParticleEditorService.ExportMetadata(vm.State, format), GpuParticleEditorService.Json);
                await WholeFile.WriteAsync(Path.ChangeExtension(destination, ".metadata.json"), System.Text.Encoding.UTF8.GetBytes(metadata));
            }
            Status.Text = LocalizationService.Shared.Get("Gpu.ExportedSource");
        }
        catch (Exception error) when (error is IOException or InvalidDataException or UnauthorizedAccessException or GpuValidationException or ArgumentException)
        { Status.Text = error is GpuValidationException gpu ? string.Join("\n", gpu.Diagnostics.Select(d => d.Message)) : error.Message; }
        catch (Exception error) { Status.Text = HandlerFailure.Report(this, error, "GPU"); }
    }
}
