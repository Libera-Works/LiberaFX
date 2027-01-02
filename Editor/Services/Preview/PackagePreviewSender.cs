using System.Buffers.Binary;
using System.Globalization;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Preview;

// What one connection is sent of the shown effect: packages, changed values, the time and Editor Send, the last as the engine's signal
// control. A Program frame is the LFXP package, or with resource bindings (EnginePreview.PackageWithBindings) "LFXU", the byte count
// and JSON of the bindings, and the package. The engines read all of it with one part of Core (LbLivePreviewSession).
internal sealed class PackagePreviewSender(string signalControl = "godot_preview_signals", bool withBindings = false)
{
    private static readonly JsonSerializerOptions BindingsJson = new(JsonSerializerDefaults.Web);
    private const int MaxSignalRequests = 32;
    private PreviewPublication? _good;
    private PreviewPublication? _failed;
    private PreviewPublication? _lastTransport;
    private long _lastSent;
    private bool _changedSincePackage; // the engine's package is older than the values it plays
    private long _signalSequence;
    private string? _signalDocument;
    private object? _signalGraph;

    public CompiledPreviewMessage? Prepare(PreviewPublication publication, bool force,
        ResourceIdentityRenderContext? resources = null, bool supportsCurveDelta = false,
        bool supportsParameterDelta = true, string? engine = null)
    {
        var sameSignalStream = _signalDocument == publication.DocumentId &&
            ReferenceEquals(_signalGraph, publication.Graph);
        if (sameSignalStream && _signalSequence != publication.SignalRequestSequence)
        {
            if (_good is null || !SameGraph(_good, publication))
                return Error(publication, "Package preview has no successfully loaded program for Editor Send.");
            var requests = publication.SignalRequests
                .Where(request => request.Sequence > _signalSequence).ToArray();
            if (publication.SignalRequestSequence < _signalSequence ||
                publication.SignalRequestSequence - _signalSequence != requests.Length ||
                requests.Length > MaxSignalRequests ||
                requests.Where((request, index) => request.Sequence != _signalSequence + index + 1).Any())
                return Error(publication,
                    "Preview Send history exceeded its bounded window; reconnect the preview before sending again.");

            try
            {
                var payload = JsonSerializer.SerializeToUtf8Bytes(new
                {
                    type = signalControl,
                    sequence = publication.Sequence.ToString(CultureInfo.InvariantCulture),
                    timeSeconds = PlaybackTime(publication),
                    baseSequence = _signalSequence.ToString(CultureInfo.InvariantCulture),
                    requests = requests.Select(request => new
                    {
                        sequence = request.Sequence.ToString(CultureInfo.InvariantCulture),
                        nodeId = request.NodeId.ToString("D")
                    })
                });
                return new(CompiledPreviewProtocol.CreateControl(payload), CompiledPreviewKind.Control, publication);
            }
            catch (Exception ex) when (ex is not OutOfMemoryException and not StackOverflowException)
            {
                return Error(publication, ex.Message);
            }
        }
        if (force || !sameSignalStream)
        {
            _signalDocument = publication.DocumentId;
            _signalGraph = publication.Graph;
            _signalSequence = publication.SignalRequestSequence;
        }
        if (!force && _failed is not null && SameGraph(_failed, publication) &&
            _failed.SignalRequestSequence == publication.SignalRequestSequence) return null;
        var playback = !force && _good is not null && SameGraph(_good, publication) &&
            _good.Playback?.DebugDrawStopped == publication.Playback?.DebugDrawStopped &&
            _lastSent < publication.Sequence;
        if (playback && !(_changedSincePackage && _lastTransport is not null && CompiledPreviewProtocol.GoesBack(_lastTransport, publication)))
            return CompiledPreviewProtocol.CreatePayload(publication, CompiledPreviewKind.Playback, [],
                checked((ulong)_lastSent));
        try
        {
            if (!force && supportsParameterDelta && _good is { } prev &&
                prev.DocumentId == publication.DocumentId &&
                _lastTransport is not null && CompiledPreviewProtocol.SamePlayback(_lastTransport, publication) &&
                prev.IncludePreviewDebugDraw == publication.IncludePreviewDebugDraw &&
                prev.Lines == publication.Lines &&
                prev.HiddenPreviewNodeIds.SetEquals(publication.HiddenPreviewNodeIds) &&
                prev.Playback?.DebugDrawStopped == publication.Playback?.DebugDrawStopped &&
                PackageParameterDelta.TryCreatePayload(prev.Graph, publication.Graph, publication.Sequence, out var deltaBytes, supportsCurveDelta))
            {
                return new(deltaBytes!, CompiledPreviewKind.Scene, publication);
            }
            if (publication.ParametersOnly && !force && _good is not null) return null;
            var package = SpawnableGroupPackage.Compile(publication.Graph, includePreviewSignalKeys: true,
                options: new VfxCompileOptions
                {
                    IncludePreviewDebugDraw = publication.IncludePreviewDebugDraw &&
                        publication.Playback?.DebugDrawStopped != true,
                    HiddenPreviewNodeIds = publication.HiddenPreviewNodeIds,
                    Lines = publication.Lines
                }, resourceContext: resources);
            // An automatic end does not wait for GPU particles without a known longest lifetime (#290): engines refuse it.
            if (package.RootGpuLifetime is { Known: false }) package = package with { AutoDestroyWhenIdle = false };
            if (engine is not null) package = package.WithRendererLevels(engine); // #391: the preview shows what the engine's export does
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            if (withBindings) bytes = WithBindings(bytes, resources);
            if (TooLarge(bytes.Length) is { } reason) throw new InvalidDataException(reason);
            return CompiledPreviewProtocol.CreatePayload(publication, CompiledPreviewKind.Program, bytes, 0);
        }
        catch (Exception ex) when (ex is not OutOfMemoryException and not StackOverflowException and not OperationCanceledException)
        {
            return Error(publication, ex.Message);
        }
    }

    public void Sent(CompiledPreviewMessage message)
    {
        // Control frames (Editor Send) stand outside the frame sequence: engines never record them, so the next
        // Playback still builds on the last Program, Playback or Scene frame.
        if (message.Kind is CompiledPreviewKind.Program or CompiledPreviewKind.Playback or CompiledPreviewKind.Scene)
        {
            _lastSent = message.Publication.Sequence;
            _lastTransport = message.Publication;
        }
        _signalSequence = message.Publication.SignalRequestSequence;
        if (message.Kind is CompiledPreviewKind.Program or CompiledPreviewKind.Scene) _changedSincePackage = message.Kind == CompiledPreviewKind.Scene;
        if (message.Kind is CompiledPreviewKind.Program or CompiledPreviewKind.Scene) { _good = message.Publication; _failed = null; }
        else if (message.Kind == CompiledPreviewKind.CompileError) _failed = message.Publication;
        else _failed = null;
    }

    /// <summary>Why a package of this size cannot be shown, or null. Every engine takes the same size (#647).</summary>
    internal static string? TooLarge(long byteCount) => byteCount <= CompiledPreviewProtocol.MaxProgramBytes ? null
        : $"The effect has {(byteCount + (1 << 20) - 1) >> 20} MiB; the live preview shows at most {CompiledPreviewProtocol.MaxProgramBytes >> 20} MiB." +
            LimitRegistry.Cite("live-preview-size");

    /// <summary>The package as an engine with the framing "packageWithBindings" takes it.</summary>
    internal static byte[] WithBindings(byte[] package, ResourceIdentityRenderContext? resources)
    {
        var bindings = JsonSerializer.SerializeToUtf8Bytes(resources?.UnityPreviewBindings(), BindingsJson);
        if (bindings.Length > CompiledPreviewProtocol.MaxSceneBytes) throw new InvalidDataException("The resource bindings of the preview are too large.");
        var payload = new byte[8 + bindings.Length + package.Length];
        "LFXU"u8.CopyTo(payload);
        BinaryPrimitives.WriteInt32LittleEndian(payload.AsSpan(4), bindings.Length);
        bindings.CopyTo(payload, 8);
        package.CopyTo(payload, 8 + bindings.Length);
        return payload;
    }

    private static bool SameGraph(PreviewPublication a, PreviewPublication b) =>
        a.DocumentId == b.DocumentId && ReferenceEquals(a.Graph, b.Graph) &&
        a.IncludePreviewDebugDraw == b.IncludePreviewDebugDraw && a.Lines == b.Lines &&
        a.Playback?.DebugDrawStopped == b.Playback?.DebugDrawStopped;

    private static double PlaybackTime(PreviewPublication publication)
    {
        var playback = publication.Playback;
        if (playback is null) return 0;
        if (!double.IsFinite(playback.FramesPerSecond) || playback.FramesPerSecond <= 0)
            throw new InvalidDataException("Package preview needs a positive finite playback frame rate.");
        var time = playback.Frame / playback.FramesPerSecond;
        if (!double.IsFinite(time) || time < 0)
            throw new InvalidDataException("Package preview needs a finite non-negative playback time.");
        return time;
    }

    private static CompiledPreviewMessage Error(PreviewPublication publication, string diagnostic)
    {
        var error = new byte[CompiledPreviewProtocol.MaxErrorBytes];
        Encoding.UTF8.GetEncoder().Convert(diagnostic.AsSpan(), error, true, out _, out var written, out _);
        return CompiledPreviewProtocol.CreatePayload(publication, CompiledPreviewKind.CompileError,
            error[..written], 0);
    }
}
