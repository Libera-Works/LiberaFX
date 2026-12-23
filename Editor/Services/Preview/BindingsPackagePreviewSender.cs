using System.Buffers.Binary;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Preview;

// Package preview for the "packageWithBindings" framing (EnginePreview): "LFXU", the resource bindings JSON, then
// the LFXP package; Editor Send goes out as the engine's signal control.
internal sealed class BindingsPackagePreviewSender(string signalControl = "unity_preview_signals")
{
    private const int MaxFrameBytes = 16 * 1024 * 1024;
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);
    private PreviewPublication? _last;
    private bool _loaded;
    private long _signalSequence;
    private bool _changedSincePackage; // the engine's package is older than the values it plays

    public CompiledPreviewMessage? Prepare(PreviewPublication publication, bool force,
        ResourceIdentityRenderContext? resources, bool supportsCurveDelta = false)
    {
        var sameGraph = _last is { } last && last.DocumentId == publication.DocumentId &&
            ReferenceEquals(last.Graph, publication.Graph) &&
            last.IncludePreviewDebugDraw == publication.IncludePreviewDebugDraw &&
            last.Playback?.DebugDrawStopped == publication.Playback?.DebugDrawStopped;
        if (sameGraph && !force)
        {
            if (publication.SignalRequestSequence != _signalSequence)
            {
                if (!_loaded)
                    throw new NotSupportedException("Package preview has no loaded program for Editor Send.");
                var requests = publication.SignalRequests
                    .Where(request => request.Sequence > _signalSequence).ToArray();
                if (publication.SignalRequestSequence < _signalSequence ||
                    publication.SignalRequestSequence - _signalSequence != requests.Length ||
                    requests.Length > 32 ||
                    requests.Where((request, index) => request.Sequence != _signalSequence + index + 1).Any())
                    throw new InvalidDataException("Preview Send history exceeded its bounded window; reconnect the preview before sending again.");
                _signalSequence = publication.SignalRequestSequence;
                var signalPayload = JsonSerializer.SerializeToUtf8Bytes(new
                {
                    type = signalControl,
                    requests = requests.Select(request => new { nodeId = request.NodeId.ToString("D") })
                }, JsonOptions);
                return new(CompiledPreviewProtocol.CreateControl(signalPayload), CompiledPreviewKind.Control, publication);
            }
            if (!_loaded || _last!.Sequence >= publication.Sequence) return null;
            if (!_changedSincePackage || !CompiledPreviewProtocol.GoesBack(_last, publication))
                return CompiledPreviewProtocol.CreatePayload(publication, CompiledPreviewKind.Playback, [],
                    checked((ulong)_last.Sequence));
        }

        if (SkeletalPoseSchema.ContainsSource(publication.Graph))
        {
            throw new NotSupportedException("Package preview does not support SOURCE skeletal poses.");
        }
        if (!force && _loaded && _last is { } prev &&
            prev.DocumentId == publication.DocumentId &&
            CompiledPreviewProtocol.SamePlayback(prev, publication) &&
            prev.IncludePreviewDebugDraw == publication.IncludePreviewDebugDraw &&
            prev.HiddenPreviewNodeIds.SetEquals(publication.HiddenPreviewNodeIds) &&
            prev.Playback?.DebugDrawStopped == publication.Playback?.DebugDrawStopped &&
            PackageParameterDelta.TryCreatePayload(prev.Graph, publication.Graph, publication.Sequence, out var deltaBytes, supportsCurveDelta))
        {
            return new(deltaBytes!, CompiledPreviewKind.Scene, publication);
        }
        if (publication.ParametersOnly && !force && _loaded) return null;
        var package = SpawnableGroupPackage.Compile(publication.Graph, includePreviewSignalKeys: true,
            options: new VfxCompileOptions
            {
                IncludePreviewDebugDraw = publication.IncludePreviewDebugDraw &&
                    publication.Playback?.DebugDrawStopped != true,
                HiddenPreviewNodeIds = publication.HiddenPreviewNodeIds
            }, resourceContext: resources);
        // An automatic end does not wait for GPU particles without a known longest lifetime (#290): engines refuse it.
        if (package.RootGpuLifetime is { Known: false }) package = package with { AutoDestroyWhenIdle = false };
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var metadata = JsonSerializer.SerializeToUtf8Bytes(resources?.UnityPreviewBindings(), JsonOptions);
        if (metadata.Length > CompiledPreviewProtocol.MaxSceneBytes ||
            (long)metadata.Length + bytes.Length + 8 + CompiledPreviewProtocol.HeaderSize > MaxFrameBytes)
        {
            throw new InvalidDataException("The preview package exceeds the transport limit.");
        }
        var payload = new byte[8 + metadata.Length + bytes.Length];
        "LFXU"u8.CopyTo(payload);
        BinaryPrimitives.WriteInt32LittleEndian(payload.AsSpan(4), metadata.Length);
        metadata.CopyTo(payload, 8);
        bytes.CopyTo(payload, 8 + metadata.Length);
        return CompiledPreviewProtocol.CreatePayload(publication, CompiledPreviewKind.Program, payload, 0);
    }

    public void Sent(CompiledPreviewMessage message)
    {
        _signalSequence = message.Publication.SignalRequestSequence;
        // Control frames stand outside the frame sequence (header sequence 0; Core's cursor never records them), so
        // the next Playback still builds on the last Program, Playback or Scene frame the engine took.
        if (message.Kind == CompiledPreviewKind.Control) return;
        if (message.Kind is CompiledPreviewKind.Program or CompiledPreviewKind.Scene) _changedSincePackage = message.Kind == CompiledPreviewKind.Scene;
        _last = message.Publication;
        _loaded = message.Kind != CompiledPreviewKind.CompileError;
    }
}
