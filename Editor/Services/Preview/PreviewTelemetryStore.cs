using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using System.Globalization;
using System.Text.Json;

namespace LiberaFx.Services.Preview;

public sealed record PreviewMetric(string Event, Guid? NodeId, ulong Calls, ulong InclusiveNs,
    ulong ExclusiveNs, ulong MinNs, ulong MaxNs)
{
    public double InclusiveMs => InclusiveNs / 1_000_000d;
    public double ExclusiveMs => ExclusiveNs / 1_000_000d;
    public double MinMs => MinNs / 1_000_000d;
    public double MaxMs => MaxNs / 1_000_000d;
}

public sealed record PreviewProfile(long ProgramSequence, ulong SnapshotId, ulong Dropped,
    IReadOnlyList<PreviewMetric> Metrics);
public sealed record PreviewValue(Guid NodeId, IReadOnlyList<double> Components);
public sealed record PreviewValues(long ProgramSequence, double EvaluationTime, IReadOnlyList<PreviewValue> Values);
public sealed record PreviewProfileControl(bool Enabled, bool Nodes, bool Accessors, int IntervalMs);
// #263: the engine's statistics of the previewed effect (cumulative counters of LbStatistics.h and the limits behind
// them), sent when they change. Only the keys in PreviewTelemetryStore.StatisticsCounters / StatisticsLimits are kept.
public sealed record PreviewStatistics(long ProgramSequence, IReadOnlyDictionary<string, ulong> Counters,
    IReadOnlyDictionary<string, ulong> Limits, IReadOnlyList<PreviewGroupLimit> Groups, IReadOnlyList<PreviewDrawnBox> Boxes,
    IReadOnlyList<PreviewReport> Effects);
/// <summary>#376: a Spawnable Group that left new instances out: how many, and the limit it reached (live instances, or
/// bytes when <paramref name="Memory"/>). Name is empty when the engine does not know it.</summary>
public sealed record PreviewGroupLimit(Guid Id, string Name, ulong Rejected, ulong Limit, bool Memory);
public sealed record PreviewPeer(Guid ClientId, int Protocol, string? Engine, string? Role,
    IReadOnlyList<string> Capabilities, PreviewProfile? Profile, PreviewValues? Values,
    bool ProfilePending, PreviewProfileControl? RequestedProfile, IReadOnlyList<Guid> WatchedNodes,
    string? ViewerName = null, string? EngineVersion = null, string? Platform = null,
    string? RemoteAddress = null, DateTimeOffset ConnectedAt = default, DateTimeOffset LastReceivedAt = default,
    long? SentProgramSequence = null, long? AcknowledgedProgramSequence = null,
    bool AwaitingProgramAcknowledgement = false, PreviewStatistics? Statistics = null, string? Renderer = null)
{
    /// <summary>#391: the renderer the engine draws with, as its definition names it; the reported id when it lists none like it.</summary>
    public string? RendererName => KnownRenderer?.Name ?? Renderer;
    /// <summary>The sentence for a renderer that the engine's definition does not list, or null.</summary>
    public string? RendererWarning => Renderer is null || KnownRenderer is not null || EngineTargets.Find(Engine) is not { } engine ? null :
        LocalizationService.Shared.Get("Connections.UnknownRenderer", engine.DisplayName, Renderer,
            string.Join(", ", (engine.Renderers ?? []).Select(renderer => renderer.Id)));
    private EngineRenderer? KnownRenderer => EngineTargets.Find(Engine)?.Renderers?.FirstOrDefault(renderer => renderer.Id == Renderer);
    /// <summary>The warning the editor shows for this engine's statistics (#263), or null.</summary>
    public string? StatisticsWarning => PreviewStatisticsWarnings.Describe(this);
    /// <summary>#445: the errors that stopped the effects of the program the engine has now, each once.</summary>
    public IReadOnlyList<EffectFailure> Failures => IsCurrent ? Statistics!.Effects.Select(effect => effect.Failure).OfType<EffectFailure>()
        .DistinctBy(failure => (failure.Result, failure.Nodes.FirstOrDefault())).ToArray() : [];
    /// <summary>#581: the values that its effects play on without, each node once.</summary>
    public IReadOnlyList<EffectValueNote> ValueNotes => IsCurrent ? Statistics!.Effects.SelectMany(effect => effect.Values)
        .DistinctBy(note => (note.Note, note.Nodes.FirstOrDefault())).ToArray() : [];
    /// <summary>#352: the Output Signals sent by all its effects of that program, one entry for each card.</summary>
    public IReadOnlyList<SentSignal> SentSignals => IsCurrent ? Statistics!.Effects.SelectMany(effect => effect.Signals)
        .GroupBy(signal => signal.Node).Select(group => new SentSignal(group.Key, group.Aggregate(0ul, (sum, signal) => unchecked(sum + signal.Count)))).ToArray() : [];
    private bool IsCurrent => Statistics is { } statistics && (SentProgramSequence is not { } sent || statistics.ProgramSequence == sent);
}

// Host-scoped, bounded and independent of the UI dispatcher. Only complete snapshots are published.
public sealed class PreviewTelemetryStore
{
    public const int MaxFrameBytes = 128 * 1024;
    public const int MaxMetrics = 10013;
    /// <summary>#263: counters (StatisticsCounter ids, LbLimits.generated.h) and limits the store keeps from a
    /// "statistics" message; other keys are ignored, so engines can send every counter.</summary>
    public static readonly IReadOnlySet<string> StatisticsCounters = new HashSet<string>(StringComparer.Ordinal) { "signalValueRejects" };
    public static readonly IReadOnlySet<string> StatisticsLimits = new HashSet<string>(StringComparer.Ordinal) { "signalValuesPerFrame" };
    private readonly object _sync = new();
    private readonly Dictionary<Guid, PeerState> _peers = [];

    private sealed class PeerState(int protocol, Func<byte[], Task> send)
    {
        public readonly int Protocol = protocol;
        public readonly Func<byte[], Task> Send = send;
        public string? Engine;
        public string? Role;
        public string[] Capabilities = [];
        public PreviewProfile? Profile;
        public PreviewValues? Values;
        public PreviewStatistics? Statistics;
        public PendingProfile? Pending;
        public PreviewProfileControl? RequestedProfile;
        public IReadOnlyList<Guid> WatchedNodes = System.Array.Empty<Guid>();
        public string? ViewerName;
        public string? EngineVersion;
        public string? Platform;
        public string? Renderer;
        public string? RemoteAddress;
        public readonly DateTimeOffset ConnectedAt = DateTimeOffset.UtcNow;
        public DateTimeOffset LastReceivedAt = DateTimeOffset.UtcNow;
        public long? SentProgramSequence;
        public long? AcknowledgedProgramSequence;
    }

    private sealed class PendingProfile(long sequence, ulong id, int total, ulong dropped)
    {
        public readonly long Sequence = sequence;
        public readonly ulong Id = id;
        public readonly int Total = total;
        public readonly ulong Dropped = dropped;
        public readonly List<PreviewMetric> Metrics = new(total);
        public readonly HashSet<(string, Guid?)> Keys = [];
    }

    public void Connect(Guid id, int protocol, Func<byte[], Task> send, string? remoteAddress = null)
    {
        lock (_sync)
        {
            if (_peers.Count >= 16 || !_peers.TryAdd(id, new(protocol, send)))
                throw new InvalidOperationException("Preview peer limit reached.");
            _peers[id].RemoteAddress = remoteAddress;
        }
    }

    public void Disconnect(Guid id) { lock (_sync) _peers.Remove(id); }

    public IReadOnlyList<PreviewPeer> Clients(Guid? id = null)
    {
        lock (_sync)
        {
            if (id.HasValue && !_peers.ContainsKey(id.Value))
                throw new InvalidOperationException("Preview client is disconnected or unknown.");
            return _peers.Where(pair => !id.HasValue || pair.Key == id.Value).Select(pair =>
            {
                var p = pair.Value;
                return new PreviewPeer(pair.Key, p.Protocol, p.Engine, p.Role,
                    System.Array.AsReadOnly(p.Capabilities), p.Profile, p.Values, p.Pending is not null,
                    p.RequestedProfile, p.WatchedNodes, p.ViewerName, p.EngineVersion, p.Platform,
                    p.RemoteAddress, p.ConnectedAt, p.LastReceivedAt,
                    p.SentProgramSequence, p.AcknowledgedProgramSequence,
                    p.SentProgramSequence is { } sent && p.AcknowledgedProgramSequence != sent, p.Statistics, p.Renderer);
            }).ToArray();
        }
    }

    public void ExpectProgramAcknowledgement(Guid id, long sequence)
    {
        if (sequence < 0) throw new ArgumentOutOfRangeException(nameof(sequence));
        lock (_sync)
        {
            if (_peers.TryGetValue(id, out var peer) &&
                (peer.SentProgramSequence is null || sequence >= peer.SentProgramSequence))
                peer.SentProgramSequence = sequence;
        }
    }

    public void AcknowledgeProgram(Guid id, long sequence)
    {
        lock (_sync)
        {
            if (_peers.TryGetValue(id, out var peer) && peer.SentProgramSequence == sequence)
                peer.AcknowledgedProgramSequence = sequence;
        }
    }

    public bool Receive(Guid id, ReadOnlyMemory<byte> utf8)
    {
        if (utf8.Length == 0 || utf8.Length > MaxFrameBytes) return false;
        try
        {
            _ = new System.Text.UTF8Encoding(false, true).GetString(utf8.Span);
            using var json = JsonDocument.Parse(utf8, new JsonDocumentOptions { MaxDepth = 12 });
            var root = json.RootElement;
            ValidateObject(root);
            var type = Text(root, "type", 32);
            lock (_sync)
            {
                if (!_peers.TryGetValue(id, out var peer) || peer.Protocol != 3) return false;
                peer.LastReceivedAt = DateTimeOffset.UtcNow;
                switch (type)
                {
                    case "hello":
                        if (peer.Engine is not null || Int(root, "version") != 1) return false;
                        var engine = Text(root, "engine", 64);
                        var role = Text(root, "role", 16);
                        if (role is not ("editor" or "runtime" or "viewer")) return false;
                        var caps = Array(root, "capabilities", 16);
                        var capabilities = caps.EnumerateArray().Select(c => String(c, 32)).ToArray();
                        if (capabilities.Distinct(StringComparer.Ordinal).Count() != capabilities.Length) return false;
                        var viewerName = OptionalText(root, "viewerName", 128);
                        var engineVersion = OptionalText(root, "engineVersion", 64);
                        var platform = OptionalText(root, "platform", 64);
                        var renderer = OptionalText(root, "renderer", 128);
                        peer.Engine = engine;
                        peer.Role = role;
                        peer.Capabilities = capabilities;
                        peer.ViewerName = viewerName;
                        peer.EngineVersion = engineVersion;
                        peer.Platform = platform;
                        peer.Renderer = renderer;
                        return true;
                    case "profile":
                        if (!peer.Capabilities.Contains("profiling", StringComparer.Ordinal)) return false;
                        return ReceiveProfile(peer, root);
                    case "values":
                        if (!peer.Capabilities.Contains("values", StringComparer.Ordinal)) return false;
                        return ReceiveValues(peer, root);
                    case "statistics":
                        if (!peer.Capabilities.Contains("statistics", StringComparer.Ordinal)) return false;
                        return ReceiveStatistics(peer, root);
                    default: return false;
                }
            }
        }
        catch (Exception ex) when (ex is JsonException or InvalidOperationException or FormatException or
            OverflowException or KeyNotFoundException or System.Text.DecoderFallbackException)
        {
            return false;
        }
    }

    private static string? OptionalText(JsonElement root, string name, int limit) =>
        root.TryGetProperty(name, out var value) ? String(value, limit) : null;

    public Task SceneControlAsync(ReadOnlyMemory<byte> json, Guid clientId, string capability = "assets")
    {
        Func<byte[], Task> send;
        lock (_sync)
        {
            if (!_peers.TryGetValue(clientId, out var peer) || peer.Protocol != 3 ||
                peer.Role != "editor" || !peer.Capabilities.Contains(capability, StringComparer.Ordinal))
                throw new InvalidOperationException("Selected editor does not support this scene operation.");
            send = peer.Send;
        }
        return send(CompiledPreviewProtocol.CreateScene(json.Span));
    }

    private static bool ReceiveProfile(PeerState peer, JsonElement root)
    {
        var sequence = Sequence(root);
        var id = UInt(root, "snapshotId");
        var offset = Int(root, "offset");
        var total = Int(root, "total");
        var dropped = UInt(root, "dropped");
        var metrics = Array(root, "metrics", 256);
        var length = metrics.GetArrayLength();
        if (total is < 0 or > MaxMetrics || offset < 0 || offset > total ||
            length > total - offset || (total > 0 && length == 0)) return false;
        var parsed = new List<PreviewMetric>(length);
        foreach (var metric in metrics.EnumerateArray())
        {
            ValidateObject(metric);
            var node = metric.GetProperty("nodeId");
            Guid? nodeId = node.ValueKind == JsonValueKind.Null ? null : GuidValue(node);
            var calls = UInt(metric, "calls");
            var inclusive = UInt(metric, "inclusiveNs");
            var exclusive = UInt(metric, "exclusiveNs");
            var min = UInt(metric, "minNs");
            var max = UInt(metric, "maxNs");
            if (exclusive > inclusive || min > max ||
                (calls == 0 && (inclusive != 0 || exclusive != 0 || min != 0 || max != 0)) ||
                (calls > 0 && max > inclusive)) return false;
            parsed.Add(new(Text(metric, "event", 64), nodeId, calls, inclusive, exclusive, min, max));
        }
        if (offset == 0)
        {
            if (peer.Profile is { } previous &&
                (sequence < previous.ProgramSequence || (sequence == previous.ProgramSequence && id <= previous.SnapshotId)))
                return false;
            if (peer.Pending is { } old &&
                (sequence < old.Sequence || (sequence == old.Sequence && id <= old.Id))) return false;
            peer.Pending = new(sequence, id, total, dropped);
        }
        var pending = peer.Pending;
        if (pending is null || pending.Sequence != sequence || pending.Id != id || pending.Total != total ||
            pending.Dropped != dropped || pending.Metrics.Count != offset) return false;
        foreach (var metric in parsed)
            if (!pending.Keys.Add((metric.Event, metric.NodeId))) return false;
        pending.Metrics.AddRange(parsed);
        if (pending.Metrics.Count == total)
        {
            peer.Profile = new(sequence, id, dropped, pending.Metrics.AsReadOnly());
            peer.Pending = null;
            if (peer.SentProgramSequence == sequence) peer.AcknowledgedProgramSequence = sequence;
        }
        return true;
    }

    private static bool ReceiveValues(PeerState peer, JsonElement root)
    {
        var sequence = Sequence(root);
        var time = Finite(root.GetProperty("evaluationTime"));
        var values = Array(root, "values", 64);
        var parsed = new List<PreviewValue>(values.GetArrayLength());
        var ids = new HashSet<Guid>();
        foreach (var value in values.EnumerateArray())
        {
            ValidateObject(value);
            var nodeId = GuidValue(value.GetProperty("nodeId"));
            var components = Array(value, "components", 4);
            if (components.GetArrayLength() == 0 || !ids.Add(nodeId)) return false;
            parsed.Add(new(nodeId, System.Array.AsReadOnly(components.EnumerateArray().Select(Finite).ToArray())));
        }
        if (peer.Values is { } previous && sequence < previous.ProgramSequence) return false;
        peer.Values = new(sequence, time, parsed.AsReadOnly());
        if (peer.SentProgramSequence == sequence) peer.AcknowledgedProgramSequence = sequence;
        return true;
    }

    // #263: {"type":"statistics","programSequence":N,"counters":{id:u64},"limits":{id:u64}}. Every value is an
    // unsigned integer and every object has at most 32 keys; a message about an older program is refused.
    // #445, #352: "effects" is optional, a PreviewReport for each of at most 64 effects that play.
    // #376: "groups" is optional, at most 32 of {"id":uuid,"name":text,"rejected":u64,"limit":u64,"memory":bool}.
    private static bool ReceiveStatistics(PeerState peer, JsonElement root)
    {
        if (root.EnumerateObject().Any(p => p.Name is not ("type" or "programSequence" or "counters" or "limits" or "groups" or "boxes" or "effects"))) return false;
        var sequence = Sequence(root);
        var counters = Numbers(root.GetProperty("counters"), StatisticsCounters);
        var limits = Numbers(root.GetProperty("limits"), StatisticsLimits);
        var groups = root.TryGetProperty("groups", out var list) ? GroupLimits(list) : [];
        var boxes = root.TryGetProperty("boxes", out var drawn) ? DrawnBoxes(drawn) : [];
        var effects = root.TryGetProperty("effects", out var playing) ? Effects(playing) : [];
        if (counters is null || limits is null || groups is null || boxes is null || effects is null) return false;
        if (peer.Statistics is { } previous && sequence < previous.ProgramSequence) return false;
        peer.Statistics = new(sequence, counters, limits, groups, boxes, effects);
        return true;
    }

    private static IReadOnlyList<PreviewReport>? Effects(JsonElement value)
    {
        if (value.ValueKind != JsonValueKind.Array || value.GetArrayLength() > 64) return null;
        var effects = value.EnumerateArray().Select(PreviewReport.Read).ToArray();
        return effects.Contains(null) ? null : [.. effects.OfType<PreviewReport>()];
    }

    private static IReadOnlyList<PreviewGroupLimit>? GroupLimits(JsonElement value)
    {
        if (value.ValueKind != JsonValueKind.Array || value.GetArrayLength() > 32) return null;
        var groups = new List<PreviewGroupLimit>();
        foreach (var item in value.EnumerateArray())
        {
            ValidateObject(item);
            if (item.EnumerateObject().Count() != 5 ||
                !item.TryGetProperty("id", out var id) || id.ValueKind != JsonValueKind.String || !id.TryGetGuid(out var group) ||
                !item.TryGetProperty("name", out var name) || name.ValueKind != JsonValueKind.String || name.GetString()!.Length > 4096 ||
                !item.TryGetProperty("rejected", out var rejected) || rejected.ValueKind != JsonValueKind.Number || !rejected.TryGetUInt64(out var count) ||
                !item.TryGetProperty("limit", out var limit) || limit.ValueKind != JsonValueKind.Number || !limit.TryGetUInt64(out var most) ||
                !item.TryGetProperty("memory", out var memory) || memory.ValueKind is not (JsonValueKind.True or JsonValueKind.False)) return null;
            groups.Add(new(group, name.GetString()!, count, most, memory.GetBoolean()));
        }
        return groups.AsReadOnly();
    }

    // #413: where the GPU renderers have drawn since the program came.
    private static IReadOnlyList<PreviewDrawnBox>? DrawnBoxes(JsonElement value)
    {
        if (value.ValueKind != JsonValueKind.Array || value.GetArrayLength() > 64) return null;
        var boxes = new List<PreviewDrawnBox>();
        foreach (var item in value.EnumerateArray())
        {
            ValidateObject(item);
            if (item.EnumerateObject().Count() != 7 ||
                !item.TryGetProperty("node", out var id) || id.ValueKind != JsonValueKind.String || !id.TryGetGuid(out var node) ||
                !item.TryGetProperty("renderer", out var name) || name.ValueKind != JsonValueKind.String || name.GetString()!.Length is 0 or > 256 ||
                !item.TryGetProperty("camera", out var camera) || camera.ValueKind is not (JsonValueKind.True or JsonValueKind.False) ||
                Box(item, "min", "max") is not { } box || Box(item, "nearMin", "nearMax") is not { } near) return null;
            boxes.Add(new(node, name.GetString()!, camera.GetBoolean(), box, near));
        }
        return boxes.AsReadOnly();

        static DrawnBox? Box(JsonElement item, string min, string max) =>
            Place(item, min) is { } low && Place(item, max) is { } high && low.Zip(high).All(pair => pair.First <= pair.Second) ? new(low, high) : null;
        static double[]? Place(JsonElement item, string name)
        {
            if (!item.TryGetProperty(name, out var value) || value.ValueKind != JsonValueKind.Array || value.GetArrayLength() != 3) return null;
            var place = new double[3];
            for (var i = 0; i < 3; i++)
                if (value[i].ValueKind != JsonValueKind.Number || !value[i].TryGetDouble(out place[i]) || !double.IsFinite(place[i])) return null;
            return place;
        }
    }

    private static IReadOnlyDictionary<string, ulong>? Numbers(JsonElement value, IReadOnlySet<string> known)
    {
        ValidateObject(value);
        var kept = new SortedDictionary<string, ulong>(StringComparer.Ordinal);
        var count = 0;
        foreach (var property in value.EnumerateObject())
        {
            if (++count > 32 || property.Name.Length is 0 or > 64 || property.Value.ValueKind != JsonValueKind.Number ||
                !property.Value.TryGetUInt64(out var number)) return null;
            if (known.Contains(property.Name)) kept[property.Name] = number;
        }
        return kept.AsReadOnly();
    }

    public async Task ProfileControlAsync(bool enabled, bool nodes, bool accessors, int intervalMs, Guid? clientId = null)
    {
        if (intervalMs is < 100 or > 5000) throw new ArgumentException("intervalMs must be 100..5000.");
        var control = new PreviewProfileControl(enabled, nodes, accessors, intervalMs);
        var (id, peer) = Resolve(clientId, "profiling");
        await peer.Send(CompiledPreviewProtocol.CreateControl(JsonSerializer.SerializeToUtf8Bytes(
            new { type = "profile_control", enabled, nodes, accessors, intervalMs })));
        lock (_sync)
            if (_peers.TryGetValue(id, out var current) && ReferenceEquals(peer, current)) current.RequestedProfile = control;
    }

    public async Task WatchValuesAsync(IEnumerable<Guid> nodeIds, Guid? clientId = null)
    {
        var ids = nodeIds.Take(65).ToArray();
        if (ids.Length > 64 || ids.Any(nodeId => nodeId == Guid.Empty) || ids.Distinct().Count() != ids.Length)
            throw new ArgumentException("Watch at most 64 distinct nonempty node IDs.");
        var (id, peer) = Resolve(clientId, "values");
        await peer.Send(CompiledPreviewProtocol.CreateControl(JsonSerializer.SerializeToUtf8Bytes(
            new { type = "watch_values", nodeIds = ids })));
        lock (_sync)
            if (_peers.TryGetValue(id, out var current) && ReferenceEquals(peer, current)) current.WatchedNodes = System.Array.AsReadOnly(ids);
    }

    private (Guid, PeerState) Resolve(Guid? id, string capability)
    {
        lock (_sync)
        {
            if (!id.HasValue)
            {
                if (_peers.Count != 1) throw new InvalidOperationException("Select clientId unless exactly one preview client is connected.");
                id = _peers.Keys.Single();
            }
            if (!_peers.TryGetValue(id.Value, out var peer)) throw new InvalidOperationException("Preview client is disconnected or unknown.");
            if (peer.Protocol != 3 || !peer.Capabilities.Contains(capability, StringComparer.Ordinal))
                throw new InvalidOperationException("Preview client has not advertised the required capability.");
            return (id.Value, peer);
        }
    }

    private static bool ValidPreviewMatrices(JsonElement matrices)
    {
        if (matrices.ValueKind != JsonValueKind.Array) return false;
        var count = matrices.GetArrayLength();
        if (count == 0 || count % 16 != 0 || count > 16 * 64) return false;
        var lanes = new double[count];
        var index = 0;
        foreach (var value in matrices.EnumerateArray())
        {
            if (!value.TryGetDouble(out lanes[index]) || !double.IsFinite(lanes[index]) || Math.Abs(lanes[index]) > 1000) return false;
            index++;
        }
        for (var matrix = 0; matrix < count; matrix += 16)
            if (lanes[matrix + 12] != 0 || lanes[matrix + 13] != 0 || lanes[matrix + 14] != 0 || lanes[matrix + 15] != 1) return false;
        return true;
    }

    internal static void ValidateControl(JsonElement root)
    {
        ValidateObject(root);
        switch (Text(root, "type", 32))
        {
            case "preview_motion":
                // #179 1-64 owner matrices, 16 numbers each in one flat array (row-major, column vectors, effect
                // space, metres; last row 0 0 0 1).
                if (root.EnumerateObject().Count() != 2 || !root.TryGetProperty("matrices", out var matrices) ||
                    !ValidPreviewMatrices(matrices))
                    throw new InvalidOperationException("Invalid preview motion matrices.");
                break;
            case "preview_reset":
                if (root.EnumerateObject().Count() != 1) throw new InvalidOperationException("Invalid preview reset.");
                break;
            case "preview_quality":
                // #109 tier preview (#145: it was missing here, so choosing a tier dropped the connection).
                if (root.EnumerateObject().Count() != 2 || Int(root, "tier") is < -1 or > 4)
                    throw new InvalidOperationException("Invalid preview quality.");
                break;
            case "preview_lod_distance":
                // #146/#185 LOD distance preview: metres, or -1 = Auto.
                if (root.EnumerateObject().Count() != 2 || !root.TryGetProperty("distance", out var distance) ||
                    distance.ValueKind != JsonValueKind.Number || !double.IsFinite(distance.GetDouble()) ||
                    distance.GetDouble() is < 0 and not -1)
                    throw new InvalidOperationException("Invalid preview LOD distance.");
                break;
            case "profile_control":
                if (root.EnumerateObject().Count() != 5 || Int(root, "intervalMs") is < 100 or > 5000)
                    throw new InvalidOperationException("Invalid profile control.");
                root.GetProperty("enabled").GetBoolean();
                root.GetProperty("nodes").GetBoolean();
                root.GetProperty("accessors").GetBoolean();
                break;
            case "watch_values":
                if (root.EnumerateObject().Count() != 2) throw new InvalidOperationException("Invalid watch control.");
                var ids = Array(root, "nodeIds", 64).EnumerateArray().Select(GuidValue).ToArray();
                if (ids.Distinct().Count() != ids.Length) throw new InvalidOperationException("Duplicate watch IDs.");
                break;
            default:
                // Editor Send: each engine definition names its signal control; its framing fixes the shape.
                var type = root.GetProperty("type").GetString();
                var preview = EngineTargets.Definitions.Select(engine => engine.Preview)
                    .FirstOrDefault(item => item?.SignalControl == type) ??
                    throw new InvalidOperationException("Unknown preview control.");
                if (preview.Framing == EnginePreview.PackageWithBindings) ValidateBindingsSignals(root);
                else ValidatePackageSignals(root);
                break;
        }
    }

    // Editor Send of the "package" framing: sequence, playback time, base sequence and numbered requests.
    private static void ValidatePackageSignals(JsonElement root)
    {
        if (root.EnumerateObject().Count() != 5)
            throw new InvalidOperationException("Invalid signal control.");
        var sequence = NonnegativeSequence(root.GetProperty("sequence"));
        var baseSequence = NonnegativeSequence(root.GetProperty("baseSequence"));
        var timeSeconds = Finite(root.GetProperty("timeSeconds"));
        var requests = Array(root, "requests", 32).EnumerateArray().ToArray();
        if (sequence < 0 || baseSequence < 0 || baseSequence > long.MaxValue - requests.Length ||
            !double.IsFinite(timeSeconds) || timeSeconds < 0 || requests.Length is < 1 or > 32)
            throw new InvalidOperationException("Invalid signal control values.");
        foreach (var request in requests)
        {
            ValidateObject(request);
            if (request.EnumerateObject().Count() != 2 ||
                NonnegativeSequence(request.GetProperty("sequence")) != ++baseSequence)
                throw new InvalidOperationException("Invalid signal request sequence.");
            _ = GuidValue(request.GetProperty("nodeId"));
        }
        if (baseSequence > sequence)
            throw new InvalidOperationException("Signal requests exceed their publication sequence.");
    }

    // Editor Send of the "packageWithBindings" framing: the requests only.
    private static void ValidateBindingsSignals(JsonElement root)
    {
        if (root.EnumerateObject().Count() != 2) throw new InvalidOperationException("Invalid signal control.");
        var requests = Array(root, "requests", 32).EnumerateArray().ToArray();
        if (requests.Length is < 1 or > 32) throw new InvalidOperationException("Invalid signal control values.");
        foreach (var request in requests)
        {
            ValidateObject(request);
            if (request.EnumerateObject().Count() != 1) throw new InvalidOperationException("Invalid signal request.");
            _ = GuidValue(request.GetProperty("nodeId"));
        }
    }

    private static void ValidateObject(JsonElement value)
    {
        if (value.ValueKind != JsonValueKind.Object ||
            value.EnumerateObject().Select(p => p.Name).Distinct(StringComparer.Ordinal).Count() != value.EnumerateObject().Count())
            throw new InvalidOperationException("Expected an object with unique properties.");
    }

    private static JsonElement Array(JsonElement value, string key, int maximum)
    {
        var array = value.GetProperty(key);
        if (array.ValueKind != JsonValueKind.Array || array.GetArrayLength() > maximum)
            throw new InvalidOperationException("Invalid array.");
        return array;
    }

    private static string Text(JsonElement value, string key, int maximum) => String(value.GetProperty(key), maximum);
    private static string String(JsonElement value, int maximum)
    {
        var text = value.GetString();
        if (string.IsNullOrWhiteSpace(text) || text.Length > maximum || text.Any(char.IsControl))
            throw new InvalidOperationException("Invalid text.");
        return text;
    }
    private static Guid GuidValue(JsonElement value)
    {
        if (!Guid.TryParseExact(value.GetString(), "D", out var id) || id == Guid.Empty)
            throw new InvalidOperationException("Invalid node ID.");
        return id;
    }
    private static int Int(JsonElement value, string key) => value.GetProperty(key).GetInt32();
    private static ulong UInt(JsonElement value, string key) => value.GetProperty(key).GetUInt64();
    private static long Sequence(JsonElement value)
    {
        var sequence = value.GetProperty("programSequence").GetInt64();
        if (sequence < 0) throw new InvalidOperationException("Invalid program sequence.");
        return sequence;
    }
    private static long NonnegativeSequence(JsonElement value)
    {
        var text = String(value, 19);
        if (text.Length > 1 && text[0] == '0' ||
            !long.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out var sequence) ||
            sequence.ToString(CultureInfo.InvariantCulture) != text)
            throw new InvalidOperationException("Invalid nonnegative sequence.");
        return sequence;
    }
    private static double Finite(JsonElement value)
    {
        var number = value.GetDouble();
        if (!double.IsFinite(number)) throw new InvalidOperationException("Expected a finite number.");
        return number;
    }
}
