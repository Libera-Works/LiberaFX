using System.Collections.Concurrent;
using System.Net;
using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Text.Json;
using System.Threading.Channels;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Connections;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;

namespace LiberaFx.Services.Preview;

public sealed class PreviewHost : IDisposable
{
    public const int Port = 8766;
    public const string Endpoint = "wss://127.0.0.1:8766/preview";
    private readonly int _port;
    /// <summary>Where engines connect: 127.0.0.1, or the placeholder for this PC's address when other computers may connect.</summary>
    public string ActualEndpoint => $"wss://{(LoopbackOnly ? "127.0.0.1" : "<editor-ip>")}:{_port}/preview";
    private const int MaxClients = 16;
    private readonly X509Certificate2 _certificate = CreateCertificate();
    private readonly SemaphoreSlim _clientSlots = new(MaxClients, MaxClients);
    private readonly ConcurrentDictionary<Guid, WebSocket> _sockets = new();
    private readonly Dictionary<Guid, PreviewClient> _clients = [];
    private readonly object _sync = new();
    private WebApplication? _app;
    private PreviewListener? _listener;
    private bool _allowOtherComputers;
    private MainViewModel? _model;
    private GraphWorkspaceViewModel? _graph;
    private PreviewPublication? _latest;
    private long _sequence;
    private long _signalRequestSequence;
    private const int SignalRequestHistoryLimit = 256;
    private readonly List<PreviewSignalRequest> _signalRequests = [];
    private PreviewTelemetryStore? _telemetry;
    private PreviewAssetStore? _assets;

    public string AccessToken { get; } = Convert.ToHexString(RandomNumberGenerator.GetBytes(32));
    public string Fingerprint => Convert.ToHexString(SHA256.HashData(_certificate.RawData));
    public string PublicCertificatePem => _certificate.ExportCertificatePem();

    /// <param name="allowOtherComputers">The setting "Allow preview from other computers" (#339).</param>
    public PreviewHost(int port = Port, bool allowOtherComputers = false)
    {
        _port = port;
        _allowOtherComputers = allowOtherComputers;
    }

    // Tests replace both: a listener on every network would make Windows ask about the firewall, and no other computer connects.
    internal IPAddress Everywhere { get; init; } = IPAddress.Any;
    internal Func<IPAddress, bool> IsThisPc { get; set; } = IPAddress.IsLoopback;

    /// <summary>What decides before the setting: LIBERAFX_PREVIEW_LOOPBACK_ONLY (1 = this PC only; the test runners set it),
    /// then an isolated debug instance, which scripts start from new folders: this PC only. Null: the setting decides.</summary>
    public static bool? ForcedLoopbackOnly => Environment.GetEnvironmentVariable("LIBERAFX_PREVIEW_LOOPBACK_ONLY") is { Length: > 0 } set
        ? set == "1" : Environment.GetEnvironmentVariable("LIBERAFX_DEBUG_ISOLATED_INSTANCE") == "1" ? true : null;

    /// <summary>Listen on 127.0.0.1 and ::1 only, the default (#339): Windows asks about the firewall only for a listener that
    /// other computers can reach, once for each folder the editor starts from.</summary>
    public bool LoopbackOnly => ForcedLoopbackOnly ?? !_allowOtherComputers;

    /// <summary>The setting changed. Engines on this PC stay connected; when it goes off, the ones on other computers are
    /// disconnected. Throws when the port cannot be opened that way; the preview then listens as before.</summary>
    public async Task AllowOtherComputersAsync(bool allow)
    {
        var before = _allowOtherComputers;
        _allowOtherComputers = allow;
        if (_listener is not { } listener) return;
        try { await listener.ChangeAsync(LoopbackOnly); }
        catch
        {
            _allowOtherComputers = before;
            throw;
        }
        if (!LoopbackOnly) return;
        WebSocket[] away;
        lock (_sync) away = [.. _clients.Where(entry => !entry.Value.OnThisPc).Select(entry => _sockets.GetValueOrDefault(entry.Key)).OfType<WebSocket>()];
        foreach (var socket in away) socket.Abort();
    }

    public async Task StartAsync(MainViewModel model)
    {
        var builder = WebApplication.CreateSlimBuilder(new WebApplicationOptions
        {
            Args = [],
            ApplicationName = typeof(PreviewHost).Assembly.FullName,
            EnvironmentName = Environments.Production
        });
        builder.Configuration.Sources.Clear();
        builder.WebHost.ConfigureKestrel(options =>
        {
            options.Limits.MaxConcurrentConnections = 64;
            options.Limits.RequestHeadersTimeout = TimeSpan.FromSeconds(10);
            // The address is PreviewListener's, which opens the port for this PC only or for every network.
            options.Listen(IPAddress.Loopback, _port, listen => listen.UseHttps(_certificate));
        });
        var listener = new PreviewListener(_port, LoopbackOnly, Everywhere);
        builder.Services.AddSingleton<IConnectionListenerFactory>(listener);

        var app = builder.Build();
        app.UseWebSockets(new WebSocketOptions { KeepAliveInterval = TimeSpan.FromSeconds(30) });
        app.Map("/preview", HandleClientAsync);
        try
        {
            await app.StartAsync();
            _app = app;
            _listener = listener;
            await Dispatcher.UIThread.InvokeAsync(() =>
            {
                _model = model;
                _telemetry = model.PreviewTelemetry;
                _assets = model.PreviewAssets;
                model.ActiveGraphProvider.PropertyChanged += OnActiveGraphChanged;
                model.Playback.StateChanged += OnPlaybackChanged;
                model.PropertyChanged += OnPreviewOptionsChanged;
                model.PreviewVisibility.Changed += OnPreviewVisibilityChanged;
                AttachGraph(model.ActiveGraphProvider.Graph.Document);
                Publish();
            });
        }
        catch
        {
            await Dispatcher.UIThread.InvokeAsync(DetachGraph);
            await app.DisposeAsync();
            _app = null;
            _listener = null;
            throw;
        }
    }

    public async Task StopAsync()
    {
        await Dispatcher.UIThread.InvokeAsync(DetachGraph);
        _listener = null;
        foreach (var socket in _sockets.Values) socket.Abort();
        if (_app is null) return;
        await _app.StopAsync();
        await _app.DisposeAsync();
        _app = null;
    }

    private void OnActiveGraphChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName != nameof(ActiveGraphProvider.Graph) || _model is null) return;
        var document = _model.ActiveGraphProvider.Graph.Document;
        if (ReferenceEquals(_graph, document)) return;
        AttachGraph(document);
        OnHistoryChanged(null, EventArgs.Empty);
    }

    private void AttachGraph(GraphWorkspaceViewModel graph)
    {
        if (_graph is not null)
        {
            _graph.History.StateChanged -= OnHistoryChanged;
            _graph.PreviewSignalRequested -= OnPreviewSignalRequested;
            _graph.PreviewRefreshRequested -= OnPreviewRefreshRequested;
            _graph.PreviewLiveParameter -= OnPreviewLiveParameter;
        }
        lock (_sync)
        {
            _signalRequests.Clear();
            _latest = null;
        }
        _graph = graph;
        graph.History.StateChanged += OnHistoryChanged;
        graph.PreviewSignalRequested += OnPreviewSignalRequested;
        graph.PreviewRefreshRequested += OnPreviewRefreshRequested;
        graph.PreviewLiveParameter += OnPreviewLiveParameter;
    }

    private void DetachGraph()
    {
        if (_model is not null) _model.PropertyChanged -= OnPreviewOptionsChanged;
        if (_model is not null) _model.PreviewVisibility.Changed -= OnPreviewVisibilityChanged;
        if (_model is not null) _model.ActiveGraphProvider.PropertyChanged -= OnActiveGraphChanged;
        if (_model is not null) _model.Playback.StateChanged -= OnPlaybackChanged;
        if (_graph is not null)
        {
            _graph.History.StateChanged -= OnHistoryChanged;
            _graph.PreviewSignalRequested -= OnPreviewSignalRequested;
            _graph.PreviewRefreshRequested -= OnPreviewRefreshRequested;
            _graph.PreviewLiveParameter -= OnPreviewLiveParameter;
        }

        lock (_sync)
        {
            _signalRequests.Clear();
            _latest = null;
        }
        _model = null;
        _graph = null;
    }

    private void OnPreviewOptionsChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(MainViewModel.IncludePreviewDebugDraw)) Publish();
    }

    private void OnPreviewVisibilityChanged(object? sender, EventArgs e) => Publish();

    private void OnHistoryChanged(object? sender, EventArgs e)
    {
        try { Publish(motionOnly: true); }
        catch (Exception ex)
        {
            if (_model is not null) _model.PreviewStatus = $"Snapshot error: {ex.Message}";
        }
    }

    private void OnPlaybackChanged(object? sender, EventArgs e)
    {
        try { Publish(reuseGraph: true); }
        catch (Exception ex)
        {
            if (_model is not null) _model.PreviewStatus = $"Snapshot error: {ex.Message}";
        }
    }

    private void OnPreviewRefreshRequested(object? sender, EventArgs e)
    {
        lock (_sync)
        {
            foreach (var client in _clients.Values)
            {
                Interlocked.Exchange(ref client.ForceSnapshot, 1);
            }
        }
        try { Publish(); }
        catch (Exception ex)
        {
            if (_model is not null) _model.PreviewStatus = $"Snapshot error: {ex.Message}";
        }
    }

    // The engine asked for the program again during a drag: it does not take this value as a parameter.
    private bool _liveRefused;

    private void OnPreviewLiveParameter(LiveParameter? live)
    {
        lock (_sync)
        {
            if (live is null) _liveRefused = false;
            else if (_liveRefused) return;
            // Nobody watches, or the end of a drag that set its value: the edit was published already.
            if (live is null ? _latest?.ParametersOnly != true : _clients.Count == 0) return;
        }
        try { Publish(live: live); }
        catch (Exception ex)
        {
            if (_model is not null) _model.PreviewStatus = $"Snapshot error: {ex.Message}";
        }
    }

    private void OnPreviewSignalRequested(object? sender, Guid nodeId)
    {
        if (_graph is null || sender is not GraphWorkspaceViewModel source ||
            !ReferenceEquals(source.Document, _graph) || _model is null) return;
        var node = _graph.Nodes.FirstOrDefault(node => node.Id == nodeId);
        if (node is null || !_graph.CanSendPreviewSignal(node))
        {
            SetSignalStatus("Editor.SignalSend.InstanceTargetRequired");
            return;
        }
        lock (_sync)
        {
            if (!_clients.Any(entry => PreviewEngine(entry.Key, entry.Value) is not null) ||
                _latest is null || _latest.DocumentId != _model.ActiveDocument?.Id)
            {
                SetSignalStatus("Editor.SignalSend.CompiledClientRequired");
                return;
            }
            _signalRequests.Add(new PreviewSignalRequest(++_signalRequestSequence, nodeId));
            if (_signalRequests.Count > SignalRequestHistoryLimit) _signalRequests.RemoveAt(0);
            Publish(reuseGraph: true, reusePlayback: true);
        }
        SetSignalStatus("Editor.SignalSend.Requested");
    }

    private void SetSignalStatus(string key)
    {
        if (_model is not null) _model.PreviewStatus = LocalizationService.Shared.Get(key);
        _graph?.SetConnectionStatus(key);
    }

    // Two states of a document, without their Motion graphs, that play the same: the preview's motion is all that can differ.
    internal static bool SameEffect(GraphSnapshot before, GraphSnapshot after) =>
        ReferenceEquals(before.GameTags, after.GameTags) && before.AssetId == after.AssetId &&
        GraphSnapshot.ContentEquals(before with { PreviewMotion = after.PreviewMotion }, after);

    private void Publish(bool reuseGraph = false, bool reusePlayback = false, bool motionOnly = false, LiveParameter? live = null)
    {
        if (_model?.ActiveDocument is not { } document || _graph is null) return;
        // Invalidate commands before capturing the new history state, even if capture fails.
        var before = _latest?.DocumentId == document.Id ? _latest.Graph : null;
        var parametersOnly = live is not null || reuseGraph && _latest?.ParametersOnly == true;
        PreviewSignalRequest[] requests = [];
        if (!reuseGraph || before is null)
        {
            lock (_sync)
            {
                requests = _signalRequests.ToArray();
                _signalRequests.Clear();
                _latest = null;
            }
        }
        var graph = reuseGraph && before is not null ? before : PreviewMotionGraph.Strip(_graph.CreateSnapshot());
        if (live is not null) graph = live.PutInto(graph);
        // #187: an edit of the preview's motion alone leaves the effect playing; only the matrices change.
        var sameEffect = motionOnly && before is not null && !ReferenceEquals(graph, before) && SameEffect(before, graph);
        if (sameEffect) graph = before!;
        lock (_sync)
        {
            if (sameEffect) _signalRequests.AddRange(requests);
            var publication = new PreviewPublication(++_sequence, document.Id, graph, GraphNodeDefinition.All,
                reusePlayback ? _latest?.Playback : _model.Playback.Snapshot)
            {
                SignalRequests = _signalRequests.ToArray(),
                SignalRequestSequence = _signalRequestSequence,
                IncludePreviewDebugDraw = _model.IncludePreviewDebugDraw,
                ParametersOnly = parametersOnly,
                HiddenPreviewNodeIds = PreviewVisibilityFilter.ComputeHiddenIds(
                    graph, _model.PreviewVisibility.MutedSnapshot, _model.PreviewVisibility.SoloSnapshot)
            };
            _latest = publication;
            foreach (var client in _clients.Values)
            {
                client.Channel.Writer.TryWrite(publication);
                client.EndOlder(publication);
            }
        }
        if (_model.PreviewStatus.StartsWith("Snapshot error:", StringComparison.Ordinal))
            _model.PreviewStatus = "Running (TLS; token required)";
    }

    private async Task HandleClientAsync(HttpContext context)
    {
        if (context.Request.Headers.ContainsKey("Origin"))
        {
            context.Response.StatusCode = StatusCodes.Status403Forbidden;
            return;
        }
        var supplied = Encoding.UTF8.GetBytes(context.Request.Headers["X-LiberaFx-Preview-Token"].ToString());
        var expected = Encoding.UTF8.GetBytes(AccessToken);
        if (supplied.Length != expected.Length || !CryptographicOperations.FixedTimeEquals(supplied, expected))
        {
            context.Response.StatusCode = StatusCodes.Status401Unauthorized;
            return;
        }
        if (!context.WebSockets.IsWebSocketRequest)
        {
            context.Response.StatusCode = StatusCodes.Status400BadRequest;
            return;
        }
        if (!await _clientSlots.WaitAsync(0))
        {
            context.Response.StatusCode = StatusCodes.Status503ServiceUnavailable;
            return;
        }

        var version = context.Request.Query["protocol"].ToString();
        if (version != "3")
        {
            _clientSlots.Release();
            context.Response.StatusCode = StatusCodes.Status400BadRequest;
            return;
        }
        var id = Guid.NewGuid();
        // A client may ask for package preview before its hello with the query flag <capability>=1.
        var client = new PreviewClient(EngineTargets.FindPreview(capability => context.Request.Query[capability] == "1"))
        {
            OnThisPc = context.Connection.RemoteIpAddress is { } address && IsThisPc(address)
        };
        try
        {
            using var socket = await context.WebSockets.AcceptWebSocketAsync();
            _sockets[id] = socket;
            lock (_sync)
            {
                _clients.Add(id, client);
                if (_latest is not null && client.QueryPreview is not null)
                    client.Channel.Writer.TryWrite(_latest);
            }
            if (LoopbackOnly && !client.OnThisPc) return; // accepted just before the setting went off
            UpdateClientCount();
            using var cancel = CancellationTokenSource.CreateLinkedTokenSource(context.RequestAborted);
            var clientCancellation = cancel.Token;
            _telemetry?.Connect(id, 3, bytes => SendControlAsync(socket, client, bytes, clientCancellation),
                context.Connection.RemoteIpAddress?.ToString());
            var sending = Task.Run(() => SendAsync(socket, id, client, cancel.Token), cancel.Token);
            try
            {
                var receiving = ReceiveAsync(socket, id, client, cancel.Token);
                await Task.WhenAny(sending, receiving);
                cancel.Cancel();
                socket.Abort();
                await receiving;
            }
            finally
            {
                cancel.Cancel();
                try { await sending; }
                catch (OperationCanceledException) { }
                catch (WebSocketException) { } // the socket closed or the session ended
            }
        }
        catch (OperationCanceledException) { }
        catch (WebSocketException) { } // the socket closed or the session ended
        finally
        {
            lock (_sync) _clients.Remove(id);
            _telemetry?.Disconnect(id);
            _assets?.Disconnect(id);
            _sockets.TryRemove(id, out _);
            client.Channel.Writer.TryComplete();
            _clientSlots.Release();
            UpdateClientCount();
        }
    }

    private async Task SendAsync(WebSocket socket, Guid id, PreviewClient client, CancellationToken cancellation)
    {
        EngineDefinition? senderEngine = null;
        var package = new PackagePreviewSender();
        var bindingsPackage = new BindingsPackagePreviewSender();
        GraphSnapshot? resourceGraph = null;
        ResourceIdentityRenderContext? resourceContext = null;
        var resourceFailed = false;
        string? displayedDocument = null;
        double[][]? lastMotion = null;
        var lastQuality = -1;
        var lastLodDistance = -1.0;
        var unsupportedReported = false;
        string? lastLoggedError = null;
        await foreach (var publication in client.Channel.Reader.ReadAllAsync(cancellation))
        {
            // The engine definition JSON says how this client takes package preview (EnginePreview).
            var engineDefinition = PreviewEngine(id, client);
            if (engineDefinition?.Preview is not { } preview)
            {
                if (!unsupportedReported && (_assets?.Supports(id, "rendering") == true ||
                    _assets?.Supports(id, "gpuParticles") == true))
                {
                    var error = CompiledPreviewProtocol.CreateError(publication,
                        "This preview client does not support protocol 3 LFXP package preview; update the engine integration.");
                    await SendSerializedAsync(socket, client, error.Bytes, WebSocketMessageType.Binary, cancellation);
                    unsupportedReported = true;
                }
                continue;
            }
            unsupportedReported = false;
            if (!ReferenceEquals(senderEngine, engineDefinition))
            {
                senderEngine = engineDefinition;
                package = new PackagePreviewSender(preview.SignalControl);
                bindingsPackage = new BindingsPackagePreviewSender(preview.SignalControl);
            }
            var withBindings = preview.Framing == EnginePreview.PackageWithBindings;
            var force = Interlocked.Exchange(ref client.ForceSnapshot, 0) != 0;
            if (displayedDocument is not null && displayedDocument != publication.DocumentId)
            {
                var reset = CompiledPreviewProtocol.CreateControl("{\"type\":\"preview_reset\"}"u8);
                await SendSerializedAsync(socket, client, reset, WebSocketMessageType.Binary, cancellation);
                force = true;
                resourceGraph = null;
            }
            displayedDocument = publication.DocumentId;
            CompiledPreviewMessage? message;
            try
            {
                if (force || !ReferenceEquals(resourceGraph, publication.Graph))
                {
                    resourceGraph = publication.Graph;
                    resourceContext = null;
                    resourceFailed = false;
                    var hasRibbon = ParticleTopology.DescribeDrafts(publication.Graph)
                        .Any(draft => draft.Backend == ParticleTopologyBackend.CPU &&
                                      draft.Settings.Kind != ParticleTopologySettingsKind.Draft);
                    if (hasRibbon && publication.ParametersOnly && !force) continue; // a ribbon has no parameters to send
                    if (hasRibbon)
                    {
                        if (!preview.ProjectResources)
                            throw new InvalidDataException("This package preview backend does not resolve project-scoped resources.");
                        resourceContext = await PreviewResourceBindings.ResolveUnrealRibbonEffectAsync(publication.Graph, _assets!, id, cancellation);
                    }
                    else if (PreviewResourceBindings.HasMappings(publication.Graph))
                    {
                        // #97: the assets recorded for this peer's engine; slots without one keep their value.
                        var engine = engineDefinition.Id;
                        resourceContext = EnginePackageExport.PreviewContext(publication.Graph, engine,
                            _assets?.CachedProject(id)?.Project);
                    }
                }
                if (resourceFailed)
                {
                    continue;
                }
                var supportsCurveDelta = _assets?.Supports(id, "fcurveDeltaV1") == true;
                var supportsParameterDelta = preview.ParameterDeltaCapability is not { } deltaCapability ||
                    _assets?.Supports(id, deltaCapability) == true;
                using var _ = client.Compiles(publication);
                message = withBindings ? bindingsPackage.Prepare(publication, force, resourceContext, supportsCurveDelta, engineDefinition.Id) :
                    package.Prepare(publication, force, resourceContext, supportsCurveDelta, supportsParameterDelta, engineDefinition.Id);
            }
            catch (OperationCanceledException) when (!cancellation.IsCancellationRequested)
            {
                // A newer effect is waiting already. The engine keeps the last one until then.
                if (force) Interlocked.Exchange(ref client.ForceSnapshot, 1);
                continue;
            }
            catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or
                TimeoutException or JsonException or ArgumentException or NotSupportedException)
            {
                resourceFailed = true;
                message = CompiledPreviewProtocol.CreateError(publication, ex.Message);
            }
            // #109/#145: the tier goes out before the frame, so an engine that starts a program while applying it
            // spawns the first particles at the chosen tier (engines hold it until a program arrives).
            if (publication.Playback is { } tierPlayback && (tierPlayback.QualityTier != lastQuality ||
                    message?.Kind == CompiledPreviewKind.Program && tierPlayback.QualityTier >= 0))
            {
                var quality = CompiledPreviewProtocol.CreateControl(JsonSerializer.SerializeToUtf8Bytes(new { type = "preview_quality", tier = tierPlayback.QualityTier }));
                await SendSerializedAsync(socket, client, quality, WebSocketMessageType.Binary, cancellation);
                lastQuality = tierPlayback.QualityTier;
            }
            // #146/#185 the LOD distance preview, like the tier: before the frame, again with each new program.
            if (publication.Playback is { } lodPlayback && (lodPlayback.LodDistance != lastLodDistance ||
                    message?.Kind == CompiledPreviewKind.Program && lodPlayback.LodDistance >= 0))
            {
                var lod = CompiledPreviewProtocol.CreateControl(JsonSerializer.SerializeToUtf8Bytes(new { type = "preview_lod_distance", distance = lodPlayback.LodDistance }));
                await SendSerializedAsync(socket, client, lod, WebSocketMessageType.Binary, cancellation);
                lastLodDistance = lodPlayback.LodDistance;
            }
            if (message is not null)
            {
                if (message.Kind == CompiledPreviewKind.Program)
                {
                    lastLoggedError = null;
                    _telemetry?.ExpectProgramAcknowledgement(id, publication.Sequence);
                    Dispatcher.UIThread.Post(() => _model?.RefreshPreviewConnections());
                }
                else if (message.Kind == CompiledPreviewKind.CompileError &&
                         message.Bytes.Length > CompiledPreviewProtocol.HeaderSize)
                {
                    var errorText = Encoding.UTF8.GetString(message.Bytes.AsSpan(CompiledPreviewProtocol.HeaderSize));
                    if (!string.Equals(errorText, lastLoggedError, StringComparison.Ordinal))
                    {
                        lastLoggedError = errorText;
                        Dispatcher.UIThread.Post(() => _model?.Log.Add("Preview", errorText));
                    }
                }
                await SendSerializedAsync(socket, client, message.Bytes, WebSocketMessageType.Binary, cancellation);
                if (withBindings) bindingsPackage.Sent(message);
                else package.Sent(message);
            }
            if (publication.Playback is { } playback && (Moves(playback) || lastMotion is not null))
            {
                // #179 one owner matrix per preview instance (Scatter plays several copies of the same package).
                var instances = EditorPlayback.PreviewInstances(playback);
                if (message?.Kind == CompiledPreviewKind.Program || lastMotion is null || !SameInstances(instances, lastMotion))
                {
                    // Flat: 16 numbers per instance, so every engine's JSON reader takes it as one number array.
                    var matrices = instances.SelectMany(matrix => matrix).ToArray();
                    var motion = CompiledPreviewProtocol.CreateControl(JsonSerializer.SerializeToUtf8Bytes(new { type = "preview_motion", matrices }));
                    await SendSerializedAsync(socket, client, motion, WebSocketMessageType.Binary, cancellation);
                    lastMotion = Moves(playback) ? instances : null;
                }
            }
        }
    }

    // #179 a Stationary motion sends nothing (after once returning the owner to the origin).
    private static bool Moves(PreviewPlaybackState playback) =>
        playback.MotionSettings is { Kind: not LiberaFx.Models.Graph.PreviewMotionKind.Stationary };

    private static bool SameInstances(double[][] left, double[][] right) =>
        left.Length == right.Length && left.Zip(right).All(pair => pair.First.SequenceEqual(pair.Second));

    private static async Task SendSerializedAsync(WebSocket socket, PreviewClient client, byte[] bytes,
        WebSocketMessageType type, CancellationToken cancellation)
    {
        await client.SendGate.WaitAsync(cancellation);
        try { await socket.SendAsync(bytes.AsMemory(), type, true, cancellation); }
        finally { client.SendGate.Release(); }
    }

    private static async Task SendControlAsync(WebSocket socket, PreviewClient client, byte[] bytes,
        CancellationToken cancellation)
    {
        // Controls never enter the drop-oldest publication channel. Bound concurrent control writers.
        if (!await client.ControlSlots.WaitAsync(0, cancellation))
            throw new InvalidOperationException("Preview control queue is full.");
        try
        {
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellation);
            timeout.CancelAfter(TimeSpan.FromSeconds(10));
            await SendSerializedAsync(socket, client, bytes, WebSocketMessageType.Binary, timeout.Token);
        }
        finally { client.ControlSlots.Release(); }
    }

    private async Task ReceiveAsync(WebSocket socket, Guid id, PreviewClient client, CancellationToken cancellation)
    {
        var limit = CompiledPreviewProtocol.MaxSceneBytes;
        var buffer = new byte[limit + 1];
        while (!cancellation.IsCancellationRequested)
        {
            var count = 0;
            var fragments = 0;
            ValueWebSocketReceiveResult result;
            do
            {
                result = await socket.ReceiveAsync(buffer.AsMemory(count), cancellation);
                if (result.MessageType == WebSocketMessageType.Close) return;
                count += result.Count;
                if (result.MessageType != WebSocketMessageType.Text || count > limit || ++fragments > 1024)
                    return;
            } while (!result.EndOfMessage);
            try
            {
                using var request = JsonDocument.Parse(buffer.AsMemory(0, count));
                if (request.RootElement.ValueKind != JsonValueKind.Object ||
                    !request.RootElement.TryGetProperty("type", out var type) || type.ValueKind != JsonValueKind.String) return;
                if (type.GetString() != "resync")
                {
                    if (type.GetString() == "package_preview_ack" &&
                        PreviewEngine(id, client) is not null &&
                        request.RootElement.EnumerateObject().Count() == 2 &&
                        request.RootElement.TryGetProperty("programSequence", out var sequence) &&
                        sequence.TryGetInt64(out var acknowledged) && acknowledged >= 0)
                    {
                        _telemetry?.AcknowledgeProgram(id, acknowledged);
                        UpdateClientCount();
                        continue;
                    }
                    if (_telemetry?.Receive(id, buffer.AsMemory(0, count)) != true &&
                        _assets?.Receive(id, buffer.AsMemory(0, count)) != true) return;
                    UpdateClientCount();
                    if (type.GetString() == "hello" &&
                        (_assets?.Supports(id, "rendering") == true || _assets?.Supports(id, "gpuParticles") == true ||
                         client.QueryPreview is null && PreviewEngine(id, client) is not null))
                    {
                        lock (_sync)
                        {
                            Interlocked.Exchange(ref client.ForceSnapshot, 1);
                            if (_latest is not null) client.Channel.Writer.TryWrite(_latest);
                        }
                        Dispatcher.UIThread.Post(() => _model?.OnPreviewEngineGreeted());
                    }
                    continue;
                }
                if (request.RootElement.EnumerateObject().Count() != 1) return;
            }
            catch (Exception ex) when (ex is JsonException or InvalidOperationException) { return; }
            lock (_sync)
            {
                Interlocked.Exchange(ref client.ForceSnapshot, 1);
                if (_latest?.ParametersOnly == true) _liveRefused = true;
                if (_latest is not null) client.Channel.Writer.TryWrite(_latest);
            }
        }
    }

    // The engine whose package preview this client takes: asked for with the query flag, or announced in its hello.
    private EngineDefinition? PreviewEngine(Guid id, PreviewClient client) =>
        client.QueryPreview ?? EngineTargets.FindPreview(capability => _assets?.Supports(id, capability) == true);

    private sealed class PreviewClient(EngineDefinition? queryPreview)
    {
        public EngineDefinition? QueryPreview { get; } = queryPreview;
        public bool OnThisPc { get; init; }
        public int ForceSnapshot;
        public SemaphoreSlim SendGate { get; } = new(1, 1);
        public SemaphoreSlim ControlSlots { get; } = new(16, 16);
        public Channel<PreviewPublication> Channel { get; } = System.Threading.Channels.Channel.CreateBounded<PreviewPublication>(
            new BoundedChannelOptions(1) { FullMode = BoundedChannelFullMode.DropOldest, SingleReader = true });

        private readonly Lock _compiling = new();
        private (GraphSnapshot Graph, CancellationTokenSource Stop)? _compiled;

        /// <summary>#542: until this is disposed, a newer effect ends the steps of repeated pictures that the package waits for.</summary>
        public IDisposable Compiles(PreviewPublication publication)
        {
            var stop = new CancellationTokenSource();
            lock (_compiling) _compiled = (publication.Graph, stop);
            if (Channel.Reader.TryPeek(out var newer)) EndOlder(newer);
            var scope = Converter.Cpu.PictureRepeats.Until(stop.Token);
            return new Compiling(() =>
            {
                scope.Dispose();
                lock (_compiling) _compiled = null;
            });
        }

        // Live values alone do not make a new package, so they must not end one.
        public void EndOlder(PreviewPublication newer)
        {
            lock (_compiling)
                if (_compiled is { } older && !newer.ParametersOnly && !ReferenceEquals(older.Graph, newer.Graph)) older.Stop.Cancel();
        }

        private sealed class Compiling(Action done) : IDisposable
        {
            public void Dispose() => done();
        }
    }

    private void UpdateClientCount()
    {
        Dispatcher.UIThread.Post(() =>
        {
            if (_model is not null) _model.PreviewClientCount = _sockets.Count;
            _model?.RefreshPreviewConnections();
        });
    }

    private static X509Certificate2 CreateCertificate()
    {
        using var key = RSA.Create(2048);
        var request = new CertificateRequest("CN=LIBERA FX Preview", key, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
        request.CertificateExtensions.Add(new X509BasicConstraintsExtension(false, false, 0, true));
        request.CertificateExtensions.Add(new X509KeyUsageExtension(X509KeyUsageFlags.DigitalSignature, true));
        request.CertificateExtensions.Add(new X509EnhancedKeyUsageExtension(
            new OidCollection { new("1.3.6.1.5.5.7.3.1") }, false));
        var names = new SubjectAlternativeNameBuilder();
        names.AddDnsName("localhost");
        names.AddIpAddress(IPAddress.Loopback);
        request.CertificateExtensions.Add(names.Build());
        using var certificate = request.CreateSelfSigned(DateTimeOffset.UtcNow.AddMinutes(-5), DateTimeOffset.UtcNow.AddDays(1));
        return X509CertificateLoader.LoadPkcs12(certificate.Export(X509ContentType.Pfx), null,
            // macOS refuses a key that is only in memory, and TLS on Windows cannot use one.
            OperatingSystem.IsLinux() ? X509KeyStorageFlags.EphemeralKeySet : X509KeyStorageFlags.UserKeySet);
    }

    public void Dispose()
    {
        _certificate.Dispose();
        _clientSlots.Dispose();
    }
}
