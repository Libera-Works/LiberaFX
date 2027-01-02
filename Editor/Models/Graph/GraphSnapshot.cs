using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

public sealed record GraphSnapshot(
    IReadOnlyList<GraphNodeSnapshot> Nodes,
    IReadOnlyList<GraphConnectionSnapshot> Connections,
    IReadOnlyList<GroupExposedItem>? ExposedItems = null)
{
    public bool AutoDestroyWhenIdle { get; init; } = true;
    public double WarmupTime { get; init; }
    public int WarmupFps { get; init; } = WarmupSettings.DefaultFps;
    // #147 fixed-step simulation (root only): 0 = one step per frame, else 30/60/120 Hz (FixedStepSettings).
    public int FixedStepRate { get; init; }
    public int FixedStepMaxSteps { get; init; } = FixedStepSettings.DefaultMaxSteps;
    // #416 Use Seed: of the effect (root; null = on, 0), or a number for every instance of a Spawnable Group or Effect node (its
    // child graph; null = each its own).
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public SeedSetting? Seed { get; init; }
    // #289 the effect's game tags (root only; GameTags): the team's game rules, never the effect tags of World Fields.
    public IReadOnlyList<string>? GameTags { get; init; }
    // #270 the effect's F-Curve table defaults (root only, Advanced); null = CurveLutSettings.Default.
    public CurveLutSettings? CurveLut { get; init; }
    // #178 the preview time range the user set (root only); null = Auto (play until the effect ends).
    public PreviewTimeRange? PreviewRange { get; init; }
    // #179 the preview motion (root only, saved in the .lfxproj); null = Stationary.
    public PreviewMotion? PreviewMotion { get; init; }
    // Resource identities are document state, not editor preferences. Keeping them on the
    // root snapshot makes edits participate in the same undo tree as graph/material edits.
    public ResourceIdentityDocument? ResourceIdentities { get; init; }
    // #97 target engines (root only): a subset of EngineTargets.All; null means all of them.
    public IReadOnlyList<string>? TargetEngines { get; init; }
    // #130 the effect root's Sort Groups (root only; Spawnable Groups keep theirs in a hidden parameter); null = one Default group.
    public IReadOnlyList<SortGroup>? SortGroups { get; init; }
    // #146/#185 the effect root's LOD bands per quality tier and hysteresis (root only; Spawnable Groups keep theirs in
    // a hidden parameter); null = no bands.
    public ScopeLodLevels? LodLevels { get; init; }
    // #127 the Render View this scope draws into (effect root and each Spawnable Group's child graph); null = Game.
    public string? RenderView { get; init; }
    // #141 the saved asset's identity (root only; kept by the workspace, not by history): every package compiled from
    // the document carries it, so a game can tell which of its assets a transferred package overrides. Null until
    // the document is saved or exported once.
    public Guid? AssetId { get; init; }
    // #395 the names of the lines of a saved text (root only, kept as AssetId): what it was read from, for the next save. Never a part of the graph.
    [JsonIgnore] public LiberaFx.Converter.Language.EffectLines? Lines { get; init; }
    // #180 (a Spawnable Group's child graph only): the scope is an Effect node's copy of another effect; each instance
    // ends naturally once idle, as that effect's root does with End automatically when idle (EffectNodeSchema).
    public bool EndWhenIdle { get; init; }
    // #360 (a Graph Group's child graph only): the places its author lets it be used in; null = wherever it works (GroupPlaces).
    [System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public IReadOnlyList<string>? GroupPlaces { get; init; }

    // #612 (a Graph Group's child graph only): the text of a Code node, as its author wrote it. The nodes are what this text says (CodeText.Read); null for
    // every other graph. When something else changed the nodes, the file gets them and not the text (EffectPrinter).
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Code { get; init; }

    /// <param name="ignoreKeyIds">For two files: the ids of the keys of a curve or a signal are not in a file; they come from the names on the way to the key
    /// (#395), so a new name of a node above them gives them others.</param>
    public static bool ContentEquals(GraphSnapshot left, GraphSnapshot right, bool ignoreKeyIds = false) =>
        left.AutoDestroyWhenIdle == right.AutoDestroyWhenIdle &&
        left.EndWhenIdle == right.EndWhenIdle &&
        left.WarmupTime.Equals(right.WarmupTime) &&
        left.WarmupFps == right.WarmupFps &&
        left.FixedStepRate == right.FixedStepRate &&
        left.FixedStepMaxSteps == right.FixedStepMaxSteps &&
        left.Seed == right.Seed &&
        (left.CurveLut ?? CurveLutSettings.Default) == (right.CurveLut ?? CurveLutSettings.Default) &&
        left.PreviewRange == right.PreviewRange &&
        left.PreviewMotion == right.PreviewMotion &&
        RenderViews.Effective(left.RenderView) == RenderViews.Effective(right.RenderView) &&
        ResourceIdentitiesEqual(left.ResourceIdentities, right.ResourceIdentities) &&
        EngineTargets.Effective(left).SequenceEqual(EngineTargets.Effective(right)) &&
        DrawOrder.Effective(left.SortGroups).SequenceEqual(DrawOrder.Effective(right.SortGroups)) &&
        DrawLevels.SerializeScope(left.LodLevels) == DrawLevels.SerializeScope(right.LodLevels) &&
        GroupExposedItems.Equal(left.ExposedItems, right.ExposedItems) &&
        left.Nodes.Count == right.Nodes.Count &&
        left.Nodes.Zip(right.Nodes).All(pair =>
            pair.First with { Curve = null, ChildGraph = null, Parameters = null, GroupOverrides = null, SignalKeys = null } ==
                pair.Second with { Curve = null, ChildGraph = null, Parameters = null, GroupOverrides = null, SignalKeys = null } &&
            SignalTimeline.Equal(pair.First.SignalKeys, pair.Second.SignalKeys, ignoreKeyIds) &&
            ParametersEqual(pair.First.Parameters, pair.Second.Parameters) &&
            GroupExposedItems.OverridesEqual(pair.First.GroupOverrides, pair.Second.GroupOverrides, ignoreKeyIds) &&
            (pair.First.Curve is null && pair.Second.Curve is null ||
             pair.First.Curve is not null && pair.Second.Curve is not null &&
             pair.First.Curve.SameKeys(pair.Second.Curve, ignoreKeyIds)) &&
            (pair.First.ChildGraph is null && pair.Second.ChildGraph is null ||
             pair.First.ChildGraph is not null && pair.Second.ChildGraph is not null &&
             ContentEquals(pair.First.ChildGraph, pair.Second.ChildGraph, ignoreKeyIds))) &&
        Graph.GroupPlaces.Equal(left, right) &&
        left.Code == right.Code &&
        left.Connections.SequenceEqual(right.Connections);

    private static bool ResourceIdentitiesEqual(ResourceIdentityDocument? left, ResourceIdentityDocument? right)
    {
        if (ReferenceEquals(left, right)) return true;
        if (left is null || right is null) return false;
        // JsonElement is immutable and the serializer normalizes its raw whitespace. The
        // ordered arrays are intentionally compared as serialized: their order is persisted.
        return JsonSerializer.Serialize(left) == JsonSerializer.Serialize(right);
    }

    /// <summary>What the graph does and not how it is arranged: every node at 0, 0, no comments, and wires in place of reroutes,
    /// also named ones. A copy of a module that was arranged again or divided into blocks since is still the same module (#358).</summary>
    public static GraphSnapshot WithoutArrangement(GraphSnapshot graph)
    {
        static GraphSnapshot Bare(GraphSnapshot graph) => graph with
        {
            Code = null,
            Nodes = graph.Nodes.Where(node => node.Kind != GraphNodeKind.Comment)
                .Select(node => node with { X = 0, Y = 0, ChildGraph = node.ChildGraph is { } child ? Bare(child) : null }).ToArray()
        };
        return Bare(RerouteLowering.Lower(graph));
    }

    /// <summary>The same module, ids and arrangement aside (<see cref="WithoutArrangement"/>).</summary>
    public static bool SameModule(GraphSnapshot left, GraphSnapshot right) =>
        EquivalentIgnoringIds(left, right, ignorePlaces: true) || EquivalentIgnoringIds(WithoutArrangement(left), WithoutArrangement(right));

    /// <param name="ignorePlaces">Where the nodes stand does not count either: a copy of a module that was arranged
    /// again since is still the same module (#358).</param>
    public static bool EquivalentIgnoringIds(GraphSnapshot left, GraphSnapshot right, bool ignorePlaces = false) =>
        AlikeIgnoringIds(left, right, ignorePlaces) ||
        // #395: one of them may come from a file, which has one form for what can be stored in two ways.
        AlikeIgnoringIds(LiberaFx.Converter.Language.EffectForm.Of(left), LiberaFx.Converter.Language.EffectForm.Of(right), ignorePlaces);

    private static bool AlikeIgnoringIds(GraphSnapshot left, GraphSnapshot right, bool ignorePlaces)
    {
        if (left.AutoDestroyWhenIdle != right.AutoDestroyWhenIdle || left.EndWhenIdle != right.EndWhenIdle ||
            !left.WarmupTime.Equals(right.WarmupTime) ||
            left.WarmupFps != right.WarmupFps ||
            left.FixedStepRate != right.FixedStepRate ||
            left.FixedStepMaxSteps != right.FixedStepMaxSteps ||
            left.Seed != right.Seed ||
            left.Code != right.Code ||
            (left.CurveLut ?? CurveLutSettings.Default) != (right.CurveLut ?? CurveLutSettings.Default) ||
            left.PreviewRange != right.PreviewRange ||
            left.PreviewMotion != right.PreviewMotion ||
            RenderViews.Effective(left.RenderView) != RenderViews.Effective(right.RenderView) ||
            left.Nodes.Count != right.Nodes.Count || left.Connections.Count != right.Connections.Count) return false;
        var ids = new Dictionary<Guid, Guid>();
        for (var index = 0; index < left.Nodes.Count; index++)
        {
            var a = left.Nodes[index];
            var b = right.Nodes[index];
            if (ignorePlaces) b = b with { X = a.X, Y = a.Y };
            if (!ids.TryAdd(a.Id, b.Id) ||
                (a.ContentCard is null) != (b.ContentCard is null) ||
                a with { Id = Guid.Empty, Curve = null, ChildGraph = null, Parameters = null, GroupOverrides = null, SignalKeys = null, ExpressionOwner = null, ReadsParameter = null, ContentCard = null } !=
                b with { Id = Guid.Empty, Curve = null, ChildGraph = null, Parameters = null, GroupOverrides = null, SignalKeys = null, ExpressionOwner = null, ReadsParameter = null, ContentCard = null } ||
                !SignalTimeline.Equal(a.SignalKeys, b.SignalKeys) ||
                !ParametersEqual(a.Parameters, b.Parameters) ||
                !GroupExposedItems.OverridesEqual(a.GroupOverrides, b.GroupOverrides, ignoreKeyIds: true) ||
                (a.Curve is null) != (b.Curve is null) ||
                (a.Curve is not null && !a.Curve.SameKeys(b.Curve!, ignoreIds: true)) ||
                (a.ChildGraph is null) != (b.ChildGraph is null) ||
                (a.ChildGraph is not null && !AlikeIgnoringIds(a.ChildGraph, b.ChildGraph!, ignorePlaces)))
                return false;
        }
        if (!GroupExposedItems.Equal(left.ExposedItems, right.ExposedItems, ids) || !Graph.GroupPlaces.Equal(left, right)) return false;
        for (var index = 0; index < left.Nodes.Count; index++)
        {
            var (ao, bo) = (left.Nodes[index].ExpressionOwner, right.Nodes[index].ExpressionOwner);
            if ((ao is null) != (bo is null)) return false;
            if (ao is not null && (!ids.TryGetValue(ao.NodeId, out var ownerTarget) || ownerTarget != bo!.NodeId || ao.PortId != bo.PortId))
                return false;
            var (ar, br) = (left.Nodes[index].ReadsParameter, right.Nodes[index].ReadsParameter);
            if ((ar is null) != (br is null)) return false;
            if (ar is not null && (!ids.TryGetValue(ar.NodeId, out var readTarget) || readTarget != br!.NodeId || ar.ParameterId != br.ParameterId))
                return false;
        }
        var leftNodes = left.Nodes.ToDictionary(node => node.Id);
        var rightNodes = new Dictionary<Guid, GraphNodeSnapshot>();
        foreach (var node in right.Nodes)
            if (!rightNodes.TryAdd(node.Id, node)) return false;
        return left.Connections.Zip(right.Connections).All(pair =>
            ids.TryGetValue(pair.First.SourceNodeId, out var source) && source == pair.Second.SourceNodeId &&
            ids.TryGetValue(pair.First.TargetNodeId, out var target) && target == pair.Second.TargetNodeId &&
            SpawnableGroupSchema.RemapPort(leftNodes[pair.First.TargetNodeId], rightNodes[target].ChildGraph,
                pair.First.TargetPortId) == pair.Second.TargetPortId &&
            SpawnableGroupSchema.RemapPort(leftNodes[pair.First.SourceNodeId], rightNodes[source].ChildGraph,
                pair.First.SourcePortId) == pair.Second.SourcePortId);
    }

    private static bool ParametersEqual(IReadOnlyList<NodeParameterSnapshot>? left, IReadOnlyList<NodeParameterSnapshot>? right) =>
        left is null && right is null ||
        left is not null && right is not null && left.Count == right.Count &&
        left.Zip(right).All(pair => pair.First.Id == pair.Second.Id && pair.First.Type == pair.Second.Type &&
                                     NodeParameter.ValuesEqual(pair.First.Value, pair.Second.Value));
}

public sealed record ExpressionOwner(Guid NodeId, string? PortId);

/// <summary>#621: a value of another node that a formula reads by its name (<c>noise1.frequency</c>). The node with this mark is a constant with the same value.</summary>
public sealed record ParameterReference(Guid NodeId, string ParameterId);

public sealed record GraphNodeSnapshot(
    Guid Id,
    GraphNodeKind Kind,
    string Name,
    double X,
    double Y,
    string PortType,
    GraphPortCategory PortCategory,
    FCurveSnapshot? Curve = null,
    GraphSnapshot? ChildGraph = null,
    IReadOnlyList<NodeParameterSnapshot>? Parameters = null,
    GroupAssetReference? GroupAsset = null,
    bool IsPolymorphic = false,
    IReadOnlyList<GroupInstanceValue>? GroupOverrides = null)
{
    public IReadOnlyList<SignalTimelineKey>? SignalKeys { get; init; }
    public ExpressionOwner? ExpressionOwner { get; init; }
    public ParameterReference? ReadsParameter { get; init; }
    /// <summary>#621: this node was a constant without inputs until its number became a formula. It keeps the look of that constant, and becomes it again.</summary>
    public GraphNodeKind? ConstantKind { get; init; }
    /// <summary>#648, only while a package is made: the card of the author whose content this node is a line of (ContentCards).</summary>
    [JsonIgnore] public Guid? ContentCard { get; init; }
    /// <summary>The node with these parameter values (id, type, value); its other parameters stay.</summary>
    internal GraphNodeSnapshot WithValues(params (string Id, string Type, object Value)[] values)
    {
        var parameters = Parameters?.ToList() ?? [];
        foreach (var (id, type, value) in values)
        {
            var updated = new NodeParameterSnapshot(id, type, JsonSerializer.SerializeToElement(value));
            var index = parameters.FindIndex(parameter => parameter.Id == id);
            if (index < 0) parameters.Add(updated);
            else parameters[index] = updated;
        }
        return this with { Parameters = parameters };
    }

    public string KindDomain => Services.Gpu.GpuParticleEditorService.IsGpu(Kind) ? "GpuParticle" : "Cpu";
}

public sealed record GroupAssetReference(Guid Id, long Revision, bool Locked);

public sealed record GraphConnectionSnapshot(
    Guid SourceNodeId, Guid TargetNodeId, string? TargetPortId = null, string? SourcePortId = null);

/// <summary>
/// #419: the Effect Warmup. The effect's first frame runs so many seconds in steps, in Core, so it shows at a time t what it
/// shows at t + the warm-up without one. A step is 1/fps s, or the effect's fixed step when it has one.
/// </summary>
public static class WarmupSettings
{
    public const int DefaultFps = 60;
    public const int MinFps = 1;
    public const int MaxFps = 240;
    public const double MaxTimeSeconds = 600.0;
    /// <summary>All of them run in one frame. Matches kLbWarmupMaxSteps in LbSpawnablePackage.h.</summary>
    public const int MaxSteps = 1200;

    public static void Validate(double timeSeconds, int fps)
    {
        if (!double.IsFinite(timeSeconds) || timeSeconds < 0 || timeSeconds > MaxTimeSeconds)
            throw new InvalidDataException($"Warmup time must be between 0 and {MaxTimeSeconds} seconds.");
        if (fps < MinFps || fps > MaxFps)
            throw new InvalidDataException($"Warmup FPS must be between {MinFps} and {MaxFps}.");
    }

    public static int Steps(double timeSeconds, int fps, int fixedStepRate) =>
        (int)Math.Ceiling(timeSeconds * Rate(fps, fixedStepRate) - 1e-6);

    private static int Rate(int fps, int fixedStepRate) => fixedStepRate == 0 ? fps : fixedStepRate;

    public static void RequireSteps(double timeSeconds, int fps, int fixedStepRate)
    {
        Validate(timeSeconds, fps);
        if (Steps(timeSeconds, fps, fixedStepRate) is var steps && steps > MaxSteps)
            throw new InvalidDataException(FormattableString.Invariant(
                $"The Effect Warmup of {timeSeconds:0.###} s takes {steps} steps in the first frame. At most {MaxSteps} are allowed: {(double)MaxSteps / Rate(fps, fixedStepRate):0.##} s at {Rate(fps, fixedStepRate)} steps per second."));
    }

    public static string FormatSummary(double timeSeconds, int fps, int fixedStepRate) => Services.Settings.HostTexts.Get("Warmup.Summary", "{0} steps · dt = {1} ms",
        Steps(timeSeconds, fps, fixedStepRate), FormattableString.Invariant($"{1000.0 / Rate(fps, fixedStepRate):0.##}"));
}
