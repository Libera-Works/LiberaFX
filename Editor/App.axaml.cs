using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Crash;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Recovery;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Windows;
using System.Diagnostics;

namespace LiberaFx;

public partial class App : Application
{
    private ServerSettingsService _serverSettings = null!;
    private McpHost _mcpHost = null!;
    private PreviewHost _previewHost = null!;
    private DebugSessionPipe? _debugSessionPipe;
    private PreviewDiscoveryPipe? _previewDiscovery;
    private CrashReportLifecycle? _crashReports;
    private Task _mcpStart = Task.CompletedTask;
    private Task _previewStart = Task.CompletedTask;
    private bool _shutdownInProgress;
    private bool _allowShutdown;
    private bool _previewAccessFailed;

    public override void Initialize()
    {
        AvaloniaXamlLoader.Load(this);
        Styles.Add(new LiberaFx.Views.EditorBars());
        LocalizationService.Initialize(this);
        LiberaFx.Views.Controls.ComboBoxTexts.Follow();
        LiberaFx.Views.DocumentTabTemplates.Register();
        // The compiler reports type mismatches as data; the editor shows them in the user's language.
        GraphTypeDiagnostics.Presenter = GraphConversionPresentation.DescribeMismatches;
        // #192: whether an emitter can use the inside of a shape is seen on its faces, which Core makes.
        LiberaFx.Converter.Cpu.EmitShapes.Measure = LiberaFx.Services.PointSets.ShapeMeasure.Of;
        _serverSettings = new ServerSettingsService();
        _crashReports = new CrashReportLifecycle();
    }

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
        {
            _mcpHost = new McpHost(DebugPort("LIBERAFX_MCP_DEBUG_PORT", _serverSettings.StartupMcpPort));
            _previewHost = new PreviewHost(DebugPort("LIBERAFX_PREVIEW_DEBUG_PORT", _serverSettings.StartupPreviewPort),
                _serverSettings.AllowPreviewFromOtherComputers);
            _debugSessionPipe = new DebugSessionPipe(_mcpHost, _previewHost);
            RecoveryCopies? recovery = null;
            desktop.Exit += (_, _) =>
            {
                _previewDiscovery?.Dispose();
                _debugSessionPipe?.Dispose();
                if (_crashReports?.IsFatal != true) recovery?.CompleteCleanExit();
                recovery?.Dispose();
                _crashReports?.CompleteCleanExit();
                _crashReports?.Dispose();
            };
            var viewModel = new MainViewModel(_mcpHost.AccessToken, _previewHost.AccessToken, _previewHost.Fingerprint,
                _mcpHost.ActualEndpoint, _previewHost.ActualEndpoint, _serverSettings)
            {
                PreviewPublicCertificatePem = _previewHost.PublicCertificatePem
            };
            viewModel.StartRecovery(new RecoveryStore(RecoveryStore.DefaultRoot));
            recovery = viewModel.Recovery;
            var window = new MainWindow
            {
                DataContext = viewModel,
            };
            var crashDrafts = _crashReports!.Drafts;
            var startupSetup = new StartupSetupState();
            window.ConfigureCrashReports(crashDrafts);
            var startupProject = desktop.Args is { Length: 1 } args &&
                Path.GetExtension(args[0]).Equals(ProjectFileService.FileExtension, StringComparison.OrdinalIgnoreCase)
                ? args[0] : null;
            var windowOpened = false;
            window.Opened += async (_, _) =>
            {
                try
                {
                    viewModel.SetStorageProvider(window.StorageProvider);
                    if (startupSetup.IsPending)
                    {
                        await new StartupSetupWindow(viewModel, startupSetup, crashDrafts).ShowDialog(window);
                    }
                    else
                    {
                        var splash = new SplashWindow();
                        splash.Show(window);
                        DispatcherTimer.RunOnce(() =>
                        {
                            if (splash.IsVisible) splash.Close();
                        }, TimeSpan.FromMilliseconds(500));
                    }
                    // #575: before anything else opens, which could be the same project.
                    if (await viewModel.FindRecoveredWorkAsync() is { Count: > 0 } work)
                        await new RecoveryWindow(viewModel, work).ShowDialog(window);
                    window.ShowRecoveredCrashReports();
                    windowOpened = true;
                    if (startupProject is not null)
                    {
                        var path = startupProject;
                        startupProject = null;
                        await viewModel.OpenStartupProjectAsync(path);
                    }
                }
                catch (Exception ex)
                {
                    Trace.TraceError("Startup failed: {0}", ex);
                    viewModel.Log.Add("Application", ex.ToString());
                }
            };
            // macOS opens a double-clicked .lfxproj through activation, not the command line.
            if (TryGetFeature(typeof(IActivatableLifetime)) is IActivatableLifetime activatable)
            {
                activatable.Activated += async (_, e) =>
                {
                    try
                    {
                        if (e is not FileActivatedEventArgs files)
                        {
                            return;
                        }
                        var path = files.Files.Select(file => file.TryGetLocalPath()).FirstOrDefault(local => local is not null &&
                            Path.GetExtension(local).Equals(ProjectFileService.FileExtension, StringComparison.OrdinalIgnoreCase));
                        if (path is null)
                        {
                            return;
                        }
                        if (!windowOpened)
                        {
                            startupProject = path;
                            return;
                        }
                        await viewModel.OpenStartupProjectAsync(path);
                    }
                    catch (Exception ex)
                    {
                        Trace.TraceError("Activation failed: {0}", ex);
                        viewModel.Log.Add("Application", ex.ToString());
                    }
                };
            }
            desktop.MainWindow = window;
            window.Closing += (_, e) =>
            {
                if (_allowShutdown) return;
                e.Cancel = true;
                _ = ShutdownAsync(desktop, viewModel);
            };
            desktop.ShutdownRequested += (_, e) =>
            {
                if (_allowShutdown) return;
                e.Cancel = true;
                _ = ShutdownAsync(desktop, viewModel);
            };
            _mcpStart = StartMcpAsync(viewModel);
            _previewStart = StartPreviewAsync(viewModel);
            _serverSettings.PropertyChanged += (_, e) =>
            {
                if (e.PropertyName == nameof(ServerSettingsService.AllowPreviewFromOtherComputers))
                    _previewStart = ApplyPreviewAccessAsync(_previewStart, viewModel);
            };
        }

        base.OnFrameworkInitializationCompleted();
    }

    private static int DebugPort(string name, int fallback) =>
        Environment.GetEnvironmentVariable("LIBERAFX_MCP_DEBUG") == "1" &&
        int.TryParse(Environment.GetEnvironmentVariable(name), out var port) && port is >= 1024 and <= 65535
            ? port : fallback;

    private async Task StartPreviewAsync(MainViewModel viewModel)
    {
        try
        {
            await Task.Run(() => _previewHost.StartAsync(viewModel));
            _previewDiscovery = new PreviewDiscoveryPipe(_previewHost.ActualEndpoint,
                _previewHost.AccessToken, _previewHost.Fingerprint, certificatePem: _previewHost.PublicCertificatePem);
            await Dispatcher.UIThread.InvokeAsync(() => viewModel.SetPreviewStatus("Editor.PreviewRunning"));
        }
        catch (Exception ex)
        {
            Trace.TraceError("Preview startup failed: {0}", ex);
            await Dispatcher.UIThread.InvokeAsync(() => viewModel.SetPreviewStatus("Editor.StartupFailed", ex.Message));
        }
    }

    // #339: the setting applies at once, one change after another; connected engines on this PC stay connected.
    private async Task ApplyPreviewAccessAsync(Task before, MainViewModel viewModel)
    {
        await before;
        try
        {
            await Task.Run(() => _previewHost.AllowOtherComputersAsync(_serverSettings.AllowPreviewFromOtherComputers));
            if (_previewAccessFailed) viewModel.SetPreviewStatus("Editor.PreviewRunning");
            _previewAccessFailed = false;
        }
        catch (Exception ex)
        {
            Trace.TraceError("Preview access change failed: {0}", ex);
            viewModel.SetPreviewStatus("Editor.PreviewAccessFailed", ex.Message);
            _previewAccessFailed = true;
        }
        viewModel.PreviewEndpoint = _previewHost.ActualEndpoint;
    }

    private async Task StartMcpAsync(MainViewModel viewModel)
    {
        try
        {
            await Task.Run(() => _mcpHost.StartAsync(viewModel.ActiveGraphProvider, viewModel.PreviewTelemetry,
                viewModel.PreviewAssets, viewModel.AssetMetadata, viewModel.Playback, documents: viewModel));
            await Dispatcher.UIThread.InvokeAsync(() =>
            {
                viewModel.SetMcpStatus(Environment.GetEnvironmentVariable("LIBERAFX_MCP_DEBUG") == "1"
                    ? "Editor.McpRunningDebug" : "Editor.McpRunning");
            });
        }
        catch (Exception ex)
        {
            Trace.TraceError("MCP startup failed: {0}", ex);
            await Dispatcher.UIThread.InvokeAsync(() =>
            {
                viewModel.SetMcpStatus("Editor.StartupFailed", ex.Message);
            });
        }
    }

    private async Task ShutdownAsync(IClassicDesktopStyleApplicationLifetime desktop, MainViewModel viewModel)
    {
        if (_shutdownInProgress) return;
        _shutdownInProgress = true;
        try
        {
            if (desktop.MainWindow is MainWindow mainWindow &&
                !await mainWindow.ConfirmCloseAsync())
            {
                _shutdownInProgress = false;
                return;
            }

            await _mcpStart;
            await _previewStart;
            await Dispatcher.UIThread.InvokeAsync(() =>
            {
                viewModel.SetMcpStatus("Editor.Stopping");
            });
            await Task.Run(() => _mcpHost.StopAsync());
            _previewDiscovery?.Dispose();
            _previewDiscovery = null;
            await _previewHost.StopAsync();
            _debugSessionPipe?.Dispose();
            _debugSessionPipe = null;
            _previewHost.Dispose();
            await viewModel.FinishSavesAsync(); // one that was asked for while the servers stopped
            await Dispatcher.UIThread.InvokeAsync(() =>
            {
                viewModel.DisposeStorageFiles();
                _allowShutdown = true;
                desktop.Shutdown();
            });
        }
        catch (Exception ex)
        {
            Trace.TraceError("MCP shutdown failed: {0}", ex);
            await Dispatcher.UIThread.InvokeAsync(() =>
            {
                viewModel.SetMcpStatus("Editor.ShutdownFailed", ex.Message);
                _shutdownInProgress = false;
            });
        }
    }
}