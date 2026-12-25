using System.Collections.ObjectModel;
using Avalonia.Threading;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Resources;

namespace LiberaFx.ViewModels.Panels;

public sealed class LiveGameWindowViewModel : ObservableObject, IDisposable
{
    private readonly Func<LiveGameGraphSource> captureActiveGraph;
    private readonly Func<GraphSnapshot, string, CancellationToken, Task<ResourceIdentityRenderContext?>>? resolveResources;
    private readonly Func<string, EngineProjectIdentity?>? connectedProject;
    private readonly TimeSpan timeout;
    private LiveGameSpoolClient? client;
    private CancellationTokenSource? operation;
    private string endpointDirectory = string.Empty, statusKey = "Offline";
    private object?[] statusValues = [];
    private LiveGameInstance? selectedInstance;
    private LiveGameAssetOverride? selectedOverride;
    private bool busy, consent, disposed;
    private bool includeDebugDraw;
    private long connectionVersion;
    public Task DebugDisconnectCompletion { get; private set; } = Task.CompletedTask;
    public ObservableCollection<LiveGameInstance> Instances { get; } = [];
    // #141: the game's asset overrides (transferred assets it plays from the next instance on).
    public ObservableCollection<LiveGameAssetOverride> Overrides { get; } = [];
    public string EndpointDirectory
    {
        get => endpointDirectory;
        set
        {
            if (busy || !SetProperty(ref endpointDirectory, value)) return;
            Disconnect();
        }
    }
    public string Status => Text(statusKey, statusValues);
    public string Destination => client is null ? string.Empty :
        Text("Destination", client.Endpoint.Engine, client.Endpoint.Process, client.Endpoint.Session);
    public bool Busy { get => busy; private set { if (SetProperty(ref busy, value)) NotifyCommands(); } }
    public bool Connected => client is not null;
    public bool CanIncludeDebugDraw => Connected && !Busy && Consent && client?.SupportsDebugDisconnect == true;
    public bool IncludeDebugDraw
    {
        get => includeDebugDraw;
        set => SetProperty(ref includeDebugDraw, value && CanIncludeDebugDraw);
    }
    public bool RequiresRefresh => client?.RequiresRefresh == true;
    public bool SupportsAssetOverride => client?.SupportsAssetOverride == true;
    public bool Consent
    {
        get => consent;
        set { if (SetProperty(ref consent, value)) { if (!value) Disconnect(); NotifyCommands(); } }
    }
    public LiveGameInstance? SelectedInstance
    { get => selectedInstance; set { if (SetProperty(ref selectedInstance, value)) NotifyCommands(); } }
    public LiveGameAssetOverride? SelectedOverride
    { get => selectedOverride; set { if (SetProperty(ref selectedOverride, value)) NotifyCommands(); } }
    public IAsyncRelayCommand ConnectCommand { get; }
    public IAsyncRelayCommand RefreshCommand { get; }
    public IAsyncRelayCommand ApplyCommand { get; }
    public IRelayCommand DisconnectCommand { get; }
    // #141: transfer the active asset (the second operation on the same link), revoke one or all overrides.
    public IAsyncRelayCommand TransferCommand { get; }
    public IAsyncRelayCommand RevokeCommand { get; }
    public IAsyncRelayCommand RevokeAllCommand { get; }
    public IRelayCommand CancelCommand { get; }

    public LiveGameWindowViewModel(Func<LiveGameGraphSource> captureActiveGraph, TimeSpan? timeout = null,
        Func<GraphSnapshot, string, CancellationToken, Task<ResourceIdentityRenderContext?>>? resolveResources = null,
        Func<string, EngineProjectIdentity?>? connectedProject = null)
    {
        this.captureActiveGraph = captureActiveGraph;
        this.timeout = timeout ?? TimeSpan.FromSeconds(10);
        this.resolveResources = resolveResources;
        this.connectedProject = connectedProject;
        ConnectCommand = new AsyncRelayCommand(ConnectAsync, () => !disposed && !Busy && Consent && !string.IsNullOrWhiteSpace(EndpointDirectory));
        RefreshCommand = new AsyncRelayCommand(RefreshAsync, () => !disposed && !Busy && Connected);
        ApplyCommand = new AsyncRelayCommand(ApplyAsync, () => !disposed && !Busy && Connected && Consent &&
            !RequiresRefresh && SelectedInstance is not null);
        DisconnectCommand = new RelayCommand(Disconnect, () => !disposed && !Busy && Connected);
        CancelCommand = new RelayCommand(() => operation?.Cancel(), () => Busy);
        TransferCommand = new AsyncRelayCommand(TransferAsync, () => !disposed && !Busy && Connected && Consent &&
            !RequiresRefresh && SupportsAssetOverride);
        RevokeCommand = new AsyncRelayCommand(RevokeAsync, () => !disposed && !Busy && Connected && Consent &&
            !RequiresRefresh && SelectedOverride is not null);
        RevokeAllCommand = new AsyncRelayCommand(RevokeAllAsync, () => !disposed && !Busy && Connected && Consent &&
            !RequiresRefresh && Overrides.Count > 0);
    }
    private async Task ConnectAsync()
    {
        Dispatcher.UIThread.VerifyAccess();
        if (disposed || Busy) return;
        IncludeDebugDraw = false;
        var version = ++connectionVersion;
        await RunAsync(async token =>
        {
            if (client is { } previous)
            {
                DebugDisconnectCompletion = previous.DisconnectDebugAsync();
                ObserveCleanup(DebugDisconnectCompletion);
            }
            client = null;
            Instances.Clear();
            SelectedInstance = null;
            ClearOverrides();
            OnPropertyChanged(nameof(Destination));
            LiveGameSpoolClient connected;
            try
            {
                connected = await LiveGameSpoolClient.ConnectOwnedAsync(EndpointDirectory, token, timeout,
                    candidate =>
                    {
                        token.ThrowIfCancellationRequested();
                        if (disposed || version != connectionVersion) throw new OperationCanceledException(token);
                        client = candidate;
                    });
            }
            catch
            {
                if (version == connectionVersion && client is { } failed)
                {
                    DebugDisconnectCompletion = failed.DebugDisconnectCompletion;
                    ObserveCleanup(DebugDisconnectCompletion);
                    client = null;
                    OnPropertyChanged(nameof(Destination));
                }
                throw;
            }
            if (disposed || version != connectionVersion || token.IsCancellationRequested)
            {
                connected.Dispose();
                token.ThrowIfCancellationRequested();
                return;
            }
            client = connected;
            OnPropertyChanged(nameof(Destination));
            OnPropertyChanged(nameof(Connected));
            var response = await connected.ListAsync(token);
            token.ThrowIfCancellationRequested();
            Accept(response, "Listed");
        });
    }
    private async Task RefreshAsync() => await RunAsync(async token => Accept(await client!.ListAsync(token), "Listed"));
    private async Task ApplyAsync() => await RunAsync(async token =>
    {
        // Capture document and selection ON UI THREAD before compiler conversion.
        // Changing active documents later cannot redirect an in-flight update.
        var target = SelectedInstance?.Target ?? throw new InvalidOperationException(Text("SelectTarget"));
        var source = captureActiveGraph();
        var destination = client ?? throw new InvalidOperationException(Text("Offline"));
        var options = IncludeDebugDraw && destination.SupportsDebugDisconnect ? VfxCompileOptions.LiveTransfer : null;
        var resourceContext = resolveResources is null ? null : await resolveResources(source.Graph, destination.Endpoint.Engine, token);
        SetStatus("Compiling", source.Name);
        var package = await Task.Run(() => LiveGameGraphCompiler.Compile(source, options, resourceContext, destination.Endpoint.Engine), token).WaitAsync(token);
        token.ThrowIfCancellationRequested();
        SetStatus("Applying", source.Name, target);
        Accept(await destination.ReplaceAsync(target, package, token), "Applied");
    });
    // #141: the whole open asset, exported for the game's engine, becomes the game's override of that asset. Only
    // instances created afterwards play it; nothing running is replaced, so there is no restart restriction.
    private async Task TransferAsync() => await RunAsync(async token =>
    {
        var source = captureActiveGraph(); // on the UI thread, before compiling
        var destination = client ?? throw new InvalidOperationException(Text("Offline"));
        if (source.Graph.AssetId is null) throw new InvalidOperationException(Text("TransferNeedsAsset"));
        var engine = destination.Endpoint.Engine;
        var project = connectedProject?.Invoke(engine);
        var name = Path.GetFileNameWithoutExtension(source.Name);
        SetStatus("TransferCompiling", name, engine);
        var package = await Task.Run(() => LiveGameGraphCompiler.CompileAssetOverride(source, engine, project), token)
            .WaitAsync(token);
        token.ThrowIfCancellationRequested();
        SetStatus("Transferring", name);
        var response = await destination.OverrideAssetAsync(package, name, token);
        Accept(response, "Transferred", name);
    });
    private async Task RevokeAsync() => await RunAsync(async token =>
    {
        var selected = SelectedOverride ?? throw new InvalidOperationException(Text("SelectOverride"));
        Accept(await client!.RevokeAssetAsync(selected.Asset, token), "Revoked", OverrideName(selected));
    });
    private async Task RevokeAllAsync() => await RunAsync(async token =>
        Accept(await client!.RevokeAllAssetsAsync(token), "RevokedAll"));
    private static string OverrideName(LiveGameAssetOverride item) =>
        string.IsNullOrWhiteSpace(item.Label) ? item.Asset : item.Label;
    private async Task RunAsync(Func<CancellationToken, Task> action)
    {
        Dispatcher.UIThread.VerifyAccess();
        if (disposed || Busy) return;
        using var current = new CancellationTokenSource(timeout);
        operation = current;
        Busy = true;
        var version = connectionVersion;
        try { await action(current.Token); }
        catch (LiveGameOutcomeUnknownException) { if (!disposed && version == connectionVersion) SetStatus("UnknownOutcome"); }
        catch (OperationCanceledException) { if (!disposed && version == connectionVersion) SetStatus("Cancelled"); }
        catch (Exception error) { if (!disposed && version == connectionVersion) SetStatus("Failed", error.Message); }
        finally
        {
            operation = null;
            Busy = false;
            OnPropertyChanged(nameof(Connected));
            OnPropertyChanged(nameof(RequiresRefresh));
            NotifyCommands();
        }
    }
    private void Accept(LiveGameResponse response, string success, string? name = null)
    {
        if (disposed || operation?.IsCancellationRequested == true) return;
        var selected = SelectedInstance?.Target;
        Instances.Clear();
        foreach (var instance in response.Instances) Instances.Add(instance);
        SelectedInstance = Instances.FirstOrDefault(instance => instance.Target == selected);
        if (response.Overrides is { } overrides)
        {
            var selectedAsset = SelectedOverride?.Asset;
            Overrides.Clear();
            foreach (var item in overrides) Overrides.Add(item);
            SelectedOverride = Overrides.FirstOrDefault(item => item.Asset == selectedAsset);
        }
        var assetOperation = name is not null || success == "RevokedAll";
        if (response.Result == "Ok")
            SetStatus(success, assetOperation ? new object?[] { name, Overrides.Count } : [Instances.Count]);
        else SetStatus(assetOperation ? "TransferRejected" : "Rejected", response.Result, response.Error ?? string.Empty);
    }
    private void ClearOverrides()
    {
        Overrides.Clear();
        SelectedOverride = null;
    }
    private void NotifyCommands()
    {
        ConnectCommand.NotifyCanExecuteChanged(); RefreshCommand.NotifyCanExecuteChanged();
        ApplyCommand.NotifyCanExecuteChanged(); DisconnectCommand.NotifyCanExecuteChanged(); CancelCommand.NotifyCanExecuteChanged();
        TransferCommand.NotifyCanExecuteChanged(); RevokeCommand.NotifyCanExecuteChanged(); RevokeAllCommand.NotifyCanExecuteChanged();
        OnPropertyChanged(nameof(CanIncludeDebugDraw));
        OnPropertyChanged(nameof(SupportsAssetOverride));
    }
    private void Disconnect()
    {
        // Only debug resources are released. No Stop/Destroy/Finish command.
        var version = ++connectionVersion;
        operation?.Cancel();
        IncludeDebugDraw = false;
        var detached = client;
        client = null;
        Instances.Clear();
        SelectedInstance = null;
        ClearOverrides(); // the game keeps its overrides; this window just stops showing them
        SetStatus(detached is null ? "Offline" : detached.SupportsDebugDisconnect ? "DebugClearing" : "DebugClearUnsupported");
        OnPropertyChanged(nameof(Destination));
        OnPropertyChanged(nameof(Connected)); OnPropertyChanged(nameof(RequiresRefresh));
        NotifyCommands();
        if (detached is not null)
        {
            DebugDisconnectCompletion = DisconnectCapturedAsync(detached, version);
            ObserveCleanup(DebugDisconnectCompletion);
        }
    }
    private async Task DisconnectCapturedAsync(LiveGameSpoolClient detached, long version)
    {
        try
        {
            var response = await detached.DisconnectDebugAsync();
            if (!disposed) await Dispatcher.UIThread.InvokeAsync(() =>
            {
                if (!disposed && version == connectionVersion)
                    SetStatus(response is null ? "DebugClearUnsupported" : "DebugCleared");
            });
        }
        catch (Exception error)
        {
            if (!disposed) await Dispatcher.UIThread.InvokeAsync(() =>
            {
                if (!disposed && version == connectionVersion) SetStatus("DebugClearFailed", error.Message);
            });
            throw; // acknowledgement remains observable by the host/test caller
        }
    }
    private static void ObserveCleanup(Task task) =>
        _ = task.ContinueWith(failed => { _ = failed.Exception; }, CancellationToken.None,
            TaskContinuationOptions.OnlyOnFaulted, TaskScheduler.Default);
    public void Dispose()
    {
        if (disposed) return;
        disposed = true;
        Disconnect();
    }
    private void SetStatus(string key, params object?[] values)
    { statusKey = key; statusValues = values; OnPropertyChanged(nameof(Status)); }
    public void RefreshLocalizedText()
    { OnPropertyChanged(nameof(Status)); OnPropertyChanged(nameof(Destination)); }
    public void ReportLocalFailure(Exception error) => SetStatus("Failed", error.Message);
    private static string Text(string key, params object?[] values) => LocalizationService.Shared.Get("LiveGame." + key, values);
}
