using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// The compiler's quality and LOD pass (docs/design/quality-lod.md §3.2, §4.1, §5, #146/#185/#247). Like the draw order
/// pass it runs on the authored document, before any lowering copies or moves renderers. Every scope compiles with the
/// effect's bands (an Effect node copy with its own effect's), each tier resolved from a preset's current bands in the
/// project settings or the saved copy (baked into the package). Each card's membership is met with every row above it
/// in the Quality and LOD table (its draw and Spawnable Groups, DrawLevelsTree.Effective), and every limited renderer's
/// hidden "drawLevels" parameter is rewritten into the index of its entry in the scope's "drawLevels" (equal
/// memberships share one entry); RenderTargets.Resolve writes it as the target's "levels". A membership in a band its
/// tier no longer has is dropped (Notes reports it). Renderers drawn at every tier and distance get no entry, and a
/// scope without entries writes no drawLevels.
/// </summary>
public static class DrawLevelsLowering
{
    public const string Property = "drawLevels";

    /// <summary>One scope's resolved settings and entries.</summary>
    public sealed record ScopeTable(double Hysteresis, IReadOnlyList<IReadOnlyList<double>> Bands,
        IReadOnlyList<IReadOnlyList<TierMembership>> Entries, double Transition = DrawLevels.DefaultTransition);

    /// <summary>The drawLevels of each scope: the root under null, each Spawnable Group under its node id.</summary>
    public sealed class Table
    {
        internal Dictionary<Guid, ScopeTable> Spawnables { get; } = [];
        public ScopeTable? Root { get; internal set; }
        public static Table Default { get; } = new();

        public ScopeTable? For(Guid? scope) => scope is { } id ? Spawnables.GetValueOrDefault(id) : Root;

        /// <summary>#231: the rows set to Stop that are off at some tier.</summary>
        public List<Stop> Stops { get; } = [];
    }

    /// <summary>
    /// #231 a row set to Stop (quality-lod.md §8.1.4): its kind ("spawnable", "cpu", "gpu"), the scope holding the
    /// system (null: the root; a Spawnable Group's own id for kind spawnable), its node id and the tiers it is stopped at
    /// (bit t = off at tier t: its effective membership there is never).
    /// </summary>
    public sealed record Stop(string Kind, Guid? Container, Guid Node, int Tiers);

    public const string StopsProperty = "simulationStops";

    public static GraphSnapshot Lower(GraphSnapshot graph, out Table table, IReadOnlyList<LodPreset>? presets = null)
    {
        presets ??= QualityLevels.Presets;
        table = new Table();
        IReadOnlyList<DrawOrderScope> scopes;
        try { scopes = DrawOrder.Build(graph); }
        catch (InvalidDataException error) { throw new InvalidDataException("Quality and LOD: " + error.Message, error); }
        var changes = new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>();
        var effective = Effective(graph, scopes, out var sources);
        table.Stops.AddRange(Stops(graph, scopes));
        foreach (var scope in scopes)
        {
            var levels = ScopeLevels(graph, scope, sources);
            var bands = levels.Tiers.Select(tier => DrawLevels.Resolve(tier, presets, out _)).ToArray();
            var entries = new List<IReadOnlyList<TierMembership>>();
            var keys = new Dictionary<string, int>(StringComparer.Ordinal);
            foreach (var entry in scope.Entries)
            {
                var membership = Fit(effective[entry.Renderer.Id], bands);
                int? index = null;
                if (!membership.All(tier => tier.All))
                {
                    var key = DrawLevels.SerializeMembership(membership);
                    if (!keys.TryGetValue(key, out var existing))
                    {
                        existing = entries.Count;
                        keys[key] = existing;
                        entries.Add(membership);
                    }
                    index = existing;
                }
                changes[entry.Renderer.Id] = index is { } value
                    ? DrawOrderEdits.With(entry.Renderer.Parameters, DrawLevels.RendererParameterId, "int", JsonSerializer.SerializeToElement(value))
                    : DrawOrderEdits.With(entry.Renderer.Parameters, DrawLevels.RendererParameterId, "string", JsonSerializer.SerializeToElement(""));
            }
            var resolved = entries.Count == 0 ? null : new ScopeTable(levels.Hysteresis, bands, entries,
                levels.Transition ?? QualityLevels.CurrentTransition);
            if (scope.GroupId is { } id) { if (resolved is not null) table.Spawnables[id] = resolved; }
            else table.Root = resolved;
        }
        return DrawOrderEdits.Apply(graph, changes);
    }

    /// <summary>
    /// Adds "simulationStops" to the root render configuration (LbSpawnableHostQualityStops.cpp); unchanged without
    /// stops. nodeId maps a system's authored id into the package's (an Effect node's shared body, #180).
    /// </summary>
    public static byte[] AddStops(byte[] render, IReadOnlyList<Stop> stops, Func<Guid?, Guid, Guid> nodeId)
    {
        if (stops.Count == 0) return render;
        var root = JsonNode.Parse(render)!.AsObject();
        var list = new JsonArray();
        foreach (var stop in stops)
        {
            var item = new JsonObject { ["kind"] = stop.Kind };
            if (stop.Kind == "spawnable") item["container"] = stop.Node.ToString("D");
            else
            {
                if (stop.Container is { } container) item["container"] = container.ToString("D");
                item["system"] = nodeId(stop.Container, stop.Node).ToString("D");
            }
            item["tiers"] = stop.Tiers;
            list.Add(item);
        }
        root[StopsProperty] = list;
        return JsonSerializer.SerializeToUtf8Bytes(root);
    }

    // The Stop rows (Spawnable Groups, CPU / GPU Particles) and the tiers their effective membership is never at.
    private static IEnumerable<Stop> Stops(GraphSnapshot graph, IReadOnlyList<DrawOrderScope> scopes)
    {
        foreach (var place in DrawLevelsTree.Walk(DrawLevelsTree.Build(graph, scopes)))
        {
            var node = place.Row.Node;
            if (!DrawLevels.Stops(node)) continue;
            var membership = DrawLevelsTree.Effective(place);
            var tiers = 0;
            for (var tier = 0; tier < membership.Count; tier++)
                if (membership[tier].IsNever) tiers |= 1 << tier;
            if (tiers == 0) continue;
            var container = place.Ancestors.LastOrDefault(row => row.Kind == DrawLevelsRowKind.Group)?.Node.Id;
            var kind = node.Kind == GraphNodeKind.SpawnableGroup ? "spawnable" : node.Kind.Value == "CpuParticle" ? "cpu" : "gpu";
            yield return new Stop(kind, kind == "spawnable" ? node.Id : container, node.Id, tiers);
        }
    }

    /// <summary>#233: the root render configuration's budget settings (LbSpawnableHostQualityStops.cpp loadBudget).</summary>
    public const string BudgetProperty = "budget";

    /// <summary>
    /// Adds the effect's budget group, priority and When over budget to the root render configuration; unchanged for
    /// the defaults (no group, priority 0, Hide), so packages of effects without budget settings stay the same.
    /// </summary>
    public static byte[] AddBudget(byte[] render, EffectBudget? budget)
    {
        if (budget is null || budget.IsDefault) return render;
        EffectBudget.Validate(budget);
        var root = JsonNode.Parse(render)!.AsObject();
        var item = new JsonObject();
        if (!string.IsNullOrEmpty(budget.Group)) item["group"] = budget.Group;
        if (budget.Priority != 0) item["priority"] = budget.Priority;
        item["whenOver"] = budget.WhenOver;
        root[BudgetProperty] = item;
        return JsonSerializer.SerializeToUtf8Bytes(root);
    }

    /// <summary>
    /// #289: the effect's game tags in the root render configuration (LbSpawnableHostGameTags.cpp loadGameTags); no entry
    /// without tags, so packages of effects without game tags stay the same.
    /// </summary>
    public static byte[] AddGameTags(byte[] render, IReadOnlyList<string>? tags)
    {
        var normalized = GameTags.Normalize(tags);
        if (normalized is null) return render;
        if (GameTags.Error(normalized) is { } error) throw new InvalidDataException(error);
        var root = JsonNode.Parse(render)!.AsObject();
        var array = new JsonArray();
        foreach (var tag in normalized) array.Add(tag);
        root[GameTags.RenderProperty] = array;
        return JsonSerializer.SerializeToUtf8Bytes(root);
    }

    /// <summary>The root render configuration's project default tier (#146): Core uses it while the game provides none.</summary>
    public const string DefaultTierProperty = "defaultQualityTier";

    /// <summary>
    /// Bakes the project's default tier into the root render configuration (Core: not provided → this tier → High).
    /// High needs no entry, so packages of projects that keep High are unchanged.
    /// </summary>
    public static byte[] AddDefaultTier(byte[] render, int defaultTier)
    {
        if (defaultTier == QualityLevels.DefaultTier || defaultTier < 0 || defaultTier >= QualityLevels.TierCount) return render;
        var root = JsonNode.Parse(render)!.AsObject();
        root[DefaultTierProperty] = defaultTier;
        return JsonSerializer.SerializeToUtf8Bytes(root);
    }

    /// <summary>Adds the scope's "drawLevels" to its render configuration (LbDrawLevels.h); unchanged without one.</summary>
    public static byte[] AddTo(byte[] render, ScopeTable? scope)
    {
        if (scope is null) return render;
        var root = JsonNode.Parse(render)!.AsObject();
        root[Property] = new JsonObject
        {
            ["hysteresis"] = scope.Hysteresis,
            ["tiers"] = new JsonArray(scope.Bands.Select(bands =>
                (JsonNode)new JsonArray(bands.Select(band => (JsonNode)JsonValue.Create(band)).ToArray())).ToArray()),
            ["entries"] = new JsonArray(scope.Entries.Select(entry => (JsonNode)DrawLevels.PackageEntry(entry)).ToArray())
        };
        // #249: the transition window in seconds (the default 0.5: omitted).
        if (scope.Transition != DrawLevels.DefaultTransition) root[Property]!["transition"] = scope.Transition;
        // #146: the project's default tier, for engines choosing bands while the game provides none (High: omitted).
        if (QualityLevels.CurrentDefaultTier != QualityLevels.DefaultTier)
            root[Property]!["defaultTier"] = QualityLevels.CurrentDefaultTier;
        return JsonSerializer.SerializeToUtf8Bytes(root);
    }

    /// <summary>
    /// What compiling this document with these presets would note: a preset missing from the project (its copy is
    /// used) and rows (cards, draws, Spawnable Groups) in bands a tier no longer has (dropped). Shown by the converter
    /// and the editor.
    /// </summary>
    public static IReadOnlyList<string> Notes(GraphSnapshot graph, IReadOnlyList<LodPreset>? presets = null)
    {
        presets ??= QualityLevels.Presets;
        var notes = new List<string>();
        var tierNames = QualityLevels.Effective(QualityLevels.Tiers);
        var scopes = DrawOrder.Build(graph);
        var rows = DrawLevelsTree.Build(graph, scopes);
        var resolved = new Dictionary<Guid, IReadOnlyList<double>[]>();
        IReadOnlyList<double>[] Bands(DrawLevelsRow? source, string name)
        {
            var key = source?.Node.Id ?? Guid.Empty;
            if (resolved.TryGetValue(key, out var known)) return known;
            var levels = source is null ? Settings(graph.LodLevels, name) : Settings(DrawLevels.Stored(source.Node), name);
            var bands = new IReadOnlyList<double>[QualityLevels.TierCount];
            for (var tier = 0; tier < bands.Length; tier++)
            {
                bands[tier] = DrawLevels.Resolve(levels.Tiers[tier], presets, out var note);
                if (note is not null) notes.Add($"{name}, {tierNames[tier].Name}: {note}");
            }
            return resolved[key] = bands;
        }
        Bands(null, scopes[0].Name);
        foreach (var place in DrawLevelsTree.Walk(rows))
        {
            if (place.Row.OwnBands) continue;
            var source = place.BandSource;
            var bands = Bands(source, source?.Node.Name ?? scopes[0].Name);
            var membership = Membership(place.Row.Node);
            for (var tier = 0; tier < bands.Length; tier++)
                foreach (var band in membership[tier].Bands.Where(band => band >= bands[tier].Count))
                    notes.Add($"'{place.Row.Node.Name}' was drawn in band {band + 1} of {tierNames[tier].Name}; that band no longer exists.");
        }
        return notes;
    }

    // Each card's membership met with the rows above it, and for each Spawnable scope the Effect node copy whose bands
    // it counts (absent: the effect's).
    private static Dictionary<Guid, IReadOnlyList<TierMembership>> Effective(GraphSnapshot graph, IReadOnlyList<DrawOrderScope> scopes,
        out Dictionary<Guid, GraphNodeSnapshot?> sources)
    {
        var result = new Dictionary<Guid, IReadOnlyList<TierMembership>>();
        sources = [];
        IReadOnlyList<DrawLevelsRow> rows;
        try { rows = DrawLevelsTree.Build(graph, scopes); }
        catch (InvalidDataException error) { throw new InvalidDataException("Quality and LOD: " + error.Message, error); }
        foreach (var place in DrawLevelsTree.Walk(rows))
        {
            try
            {
                // Rows above are visited first, so a broken membership is reported on its own row.
                _ = DrawLevels.Membership(place.Row.Node);
                if (place.Row.Kind == DrawLevelsRowKind.Group) sources[place.Row.Node.Id] = place.BandSource?.Node;
                if (place.Row.Kind == DrawLevelsRowKind.Card) result[place.Row.Node.Id] = DrawLevelsTree.Effective(place);
            }
            catch (InvalidDataException error)
            {
                throw new InvalidDataException($"Quality and LOD of '{place.Row.Node.Name}' (node {place.Row.Node.Id:D}): {error.Message}", error);
            }
        }
        return result;
    }

    private static ScopeLodLevels ScopeLevels(GraphSnapshot root, DrawOrderScope scope, Dictionary<Guid, GraphNodeSnapshot?> sources)
    {
        var source = scope.GroupId is { } id ? sources.GetValueOrDefault(id) : null;
        return source is null ? Settings(root.LodLevels, scope.Name) : Settings(DrawLevels.Stored(source), source.Name);
    }

    private static ScopeLodLevels Settings(ScopeLodLevels? levels, string name)
    {
        try { return DrawLevels.Effective(DrawLevels.Normalize(levels)); }
        catch (InvalidDataException error) { throw new InvalidDataException($"Quality and LOD of '{name}': {error.Message}", error); }
    }

    private static IReadOnlyList<TierMembership> Membership(GraphNodeSnapshot node)
    {
        try { return DrawLevels.Membership(node); }
        catch (InvalidDataException error)
        {
            throw new InvalidDataException($"Renderer '{node.Name}' (node {node.Id:D}): {error.Message}", error);
        }
    }

    /// <summary>The membership without bands its tier does not have.</summary>
    private static IReadOnlyList<TierMembership> Fit(IReadOnlyList<TierMembership> membership, IReadOnlyList<IReadOnlyList<double>> bands) =>
        membership.Select((tier, index) => tier.All || tier.Bands.All(band => band < bands[index].Count) ? tier
            : new TierMembership(false, tier.Bands.Where(band => band < bands[index].Count).ToArray())).ToArray();
}
