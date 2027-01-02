using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Preview;

/// <summary>#445: the error that ended an effect (LiberaResult, Base.h) and the ids of the nodes it may come from, nearest first:
/// the node that gave it, the nodes around it, the CPU Particle and the Spawnable Group it is in. The converter makes nodes
/// that the author never placed, so the first id the graph has is the place to look at (<see cref="Locate"/>).</summary>
public sealed record EffectFailure(int Result, IReadOnlyList<Guid> Nodes)
{
    public EffectFailurePlace? Locate(GraphSnapshot graph)
    {
        if (Nodes.Count == 0) return null;
        var places = new Dictionary<Guid, EffectFailurePlace>();
        Dictionary<Guid, NodeContent.Owner>? lines = null;
        Add(graph, [], []);
        for (var index = 0; index < Nodes.Count; index++)
            if (places.TryGetValue(Nodes[index], out var place) || CardOf(Nodes[index]) is { } card && places.TryGetValue(card, out place)) return place with { Exact = index == 0 };
        return null;

        // #648: a line of a content is not in the author's graph, but its card is.
        Guid? CardOf(Guid node)
        {
            if (lines is null)
            {
                lines = [];
                try { NodeContent.Expand(graph, lines); }
                catch (InvalidDataException) { } // the graph was changed since, and has a mistake now
            }
            return lines.TryGetValue(node, out var line) ? line.Card : null;
        }

        void Add(GraphSnapshot scope, Guid[] path, string[] names)
        {
            foreach (var node in scope.Nodes)
            {
                string[] label = [.. names, node.Name];
                places.TryAdd(node.Id, new(path, node.Id, string.Join(" / ", label), false));
                if (node.ChildGraph is { } child) Add(child, [.. path, node.Id], label);
            }
        }
    }

    /// <summary>What went wrong and where, in the editor's language; <paramref name="place"/> null: no node of the graph.</summary>
    public string Describe(EffectFailurePlace? place)
    {
        var what = LocalizationService.Shared.Get("PlayError." + (Kinds.TryGetValue(Result, out var kind) ? kind : "Other"));
        return place is null ? LocalizationService.Shared.Get("PlayError.Stopped", what, Result)
            : LocalizationService.Shared.Get(place.Exact ? "PlayError.StoppedAt" : "PlayError.StoppedNear", what, Result, place.Name);
    }

    /// <summary>For the MCP answers; the texts there are English.</summary>
    internal object Describe(GraphSnapshot graph) => Locate(graph) is { } place
        ? new { result = Result, error = Kind, nodeId = (Guid?)place.NodeId, path = place.Path, name = place.Name, exact = place.Exact }
        : new { result = Result, error = Kind, nodeId = (Guid?)null, path = (IReadOnlyList<Guid>)[], name = "", exact = false };

    /// <summary>One English sentence with the node, for an MCP error.</summary>
    internal string Sentence(GraphSnapshot graph) => $"The effect stopped with an error: {Kind} (result {Result})" + (Locate(graph) is { } place
        ? $" {(place.Exact ? "at" : "in or beside")} the node '{place.Name}' (nodeId {place.NodeId:D}, path [{string.Join(", ", place.Path.Select(id => id.ToString("D")))}])." : ".");

    private string Kind => Kinds.TryGetValue(Result, out var kind) ? char.ToLowerInvariant(kind[0]) + kind[1..] : "other";

    // LiberaResult (Core/include/liberafx/Base.h); the texts are PlayError.<name>.
    private static readonly IReadOnlyDictionary<int, string> Kinds = new Dictionary<int, string>
    {
        [1] = "InvalidArgument", [4] = "OutOfMemory", [9] = "DivideByZero", [10] = "NonFinite", [11] = "InvalidValueType",
        [12] = "UnknownNode", [14] = "TooManySteps", [18] = "Overflow"
    };
}

/// <summary>Where a node is: the ids of the groups around it from the root, its id, its name with theirs, and whether it is the
/// node that gave the error (else the error is in it or beside it).</summary>
public sealed record EffectFailurePlace(IReadOnlyList<Guid> Path, Guid NodeId, string Name, bool Exact);

/// <summary>#352: an Output Signal of a playing effect, and how often it was sent since the effect started.</summary>
public sealed record SentSignal(Guid Node, ulong Count);

/// <summary>#581: a value that a node does not take (a count below 0). The effect plays on with 0 or the nearest value. Note is
/// the key of Core's text (LbValueNoteTexts.h, PlayNote.&lt;key&gt;); the nodes are as in <see cref="EffectFailure"/>.</summary>
public sealed record EffectValueNote(string Note, IReadOnlyList<Guid> Nodes)
{
    public EffectFailurePlace? Locate(GraphSnapshot graph) => new EffectFailure(0, Nodes).Locate(graph);

    public string Describe(EffectFailurePlace? place)
    {
        var what = LocalizationService.Shared.Get("PlayNote." + (Known.Contains(Note) ? Note : "Other"));
        return place is null ? what : LocalizationService.Shared.Get(place.Exact ? "PlayNote.At" : "PlayNote.Near", place.Name, what);
    }

    /// <summary>For the MCP answers.</summary>
    internal object Describe(GraphSnapshot graph) => Locate(graph) is { } place
        ? new { note = Note, nodeId = (Guid?)place.NodeId, path = place.Path, name = place.Name, exact = place.Exact }
        : new { note = Note, nodeId = (Guid?)null, path = (IReadOnlyList<Guid>)[], name = "", exact = false };

    /// <summary>The keys of LbValueNoteTexts.h.</summary>
    internal static readonly IReadOnlySet<string> Known = new HashSet<string>(StringComparer.Ordinal)
    {
        "Rate", "Burst", "Total", "Size", "Lifetime", "Age", "Shape", "Neighbours", "CrowdedField", "Stream", "Sweep", "Location", "Points", "Loop",
        "GroupLife", "Delay", "Divide", "NotFinite", "NotAllowed", "Whole", "Rotation", "Seed", "Endless", "FieldNumber"
    };
}

/// <summary>What libera_spawnable_host_copy_preview_report tells of one playing effect (docs/design/preview-report.md); an engine
/// sends one for each effect it plays in the "effects" of its statistics.</summary>
public sealed record PreviewReport(EffectFailure? Failure, IReadOnlyList<SentSignal> Signals, IReadOnlyList<EffectValueNote> Values)
{
    private const int MaximumNodes = 66, MaximumSignals = 1024, MaximumValues = 64;

    /// <summary>Null when the text is not such a report.</summary>
    public static PreviewReport? Read(JsonElement value)
    {
        if (value.ValueKind != JsonValueKind.Object || value.EnumerateObject().Any(item => item.Name is not ("failure" or "signals" or "values")) ||
            !value.TryGetProperty("signals", out var list) || list.ValueKind != JsonValueKind.Array || list.GetArrayLength() > MaximumSignals) return null;
        EffectFailure? failure = null;
        if (value.TryGetProperty("failure", out var error))
        {
            if (error.ValueKind != JsonValueKind.Object || error.EnumerateObject().Count() != 2 ||
                !error.TryGetProperty("result", out var result) || result.ValueKind != JsonValueKind.Number || !result.TryGetInt32(out var code) || code is < 1 or > 255 ||
                Nodes(error) is not { } nodes) return null;
            failure = new(code, nodes);
        }
        var values = new List<EffectValueNote>();
        if (value.TryGetProperty("values", out var notes))
        {
            if (notes.ValueKind != JsonValueKind.Array || notes.GetArrayLength() > MaximumValues) return null;
            foreach (var item in notes.EnumerateArray())
            {
                if (item.ValueKind != JsonValueKind.Object || item.EnumerateObject().Count() != 2 || !item.TryGetProperty("note", out var key) ||
                    key.ValueKind != JsonValueKind.String || key.GetString() is not { Length: > 0 and <= 64 } note || Nodes(item) is not { } nodes) return null;
                values.Add(new(note, nodes));
            }
        }
        var signals = new List<SentSignal>();
        foreach (var item in list.EnumerateArray())
        {
            if (item.ValueKind != JsonValueKind.Object || item.EnumerateObject().Count() != 2 ||
                !item.TryGetProperty("node", out var node) || node.ValueKind != JsonValueKind.String || !node.TryGetGuid(out var id) ||
                !item.TryGetProperty("count", out var number) || number.ValueKind != JsonValueKind.Number || !number.TryGetUInt64(out var count)) return null;
            signals.Add(new(id, count));
        }
        return new(failure, signals.AsReadOnly(), values.AsReadOnly());
    }

    private static IReadOnlyList<Guid>? Nodes(JsonElement owner)
    {
        if (!owner.TryGetProperty("nodes", out var ids) || ids.ValueKind != JsonValueKind.Array || ids.GetArrayLength() > MaximumNodes) return null;
        var nodes = new List<Guid>();
        foreach (var item in ids.EnumerateArray())
        {
            if (item.ValueKind != JsonValueKind.String || !item.TryGetGuid(out var id)) return null;
            nodes.Add(id);
        }
        return nodes.AsReadOnly();
    }
}
