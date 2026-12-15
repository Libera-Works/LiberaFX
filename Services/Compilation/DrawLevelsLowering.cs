using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// The compiler's quality and LOD pass (docs/design/quality-lod.md §3.2, §4.1, #146/#185). Like the draw order pass it
/// runs on the authored document, before any lowering copies or moves renderers. Per scope it resolves the LOD bands of
/// each tier (a preset's current bands from the project settings, else the saved copy: baked into the package) and
/// rewrites every limited renderer's hidden "drawLevels" parameter into the index of its entry in the scope's
/// "drawLevels" (equal memberships share one entry); RenderTargets.Resolve writes it as the target's "levels".
/// A membership in a band its tier no longer has is dropped (Notes reports it). Renderers drawn at every tier and
/// distance get no entry, and a scope without entries writes no drawLevels.
/// </summary>
public static class DrawLevelsLowering
{
    public const string Property = "drawLevels";

    /// <summary>One scope's resolved settings and entries.</summary>
    public sealed record ScopeTable(double Hysteresis, IReadOnlyList<IReadOnlyList<double>> Bands,
        IReadOnlyList<IReadOnlyList<TierMembership>> Entries);

    /// <summary>The drawLevels of each scope: the root under null, each Spawnable Group under its node id.</summary>
    public sealed class Table
    {
        internal Dictionary<Guid, ScopeTable> Spawnables { get; } = [];
        public ScopeTable? Root { get; internal set; }
        public static Table Default { get; } = new();

        public ScopeTable? For(Guid? scope) => scope is { } id ? Spawnables.GetValueOrDefault(id) : Root;
    }

    public static GraphSnapshot Lower(GraphSnapshot graph, out Table table, IReadOnlyList<LodPreset>? presets = null)
    {
        presets ??= QualityLevels.Presets;
        table = new Table();
        IReadOnlyList<DrawOrderScope> scopes;
        try { scopes = DrawOrder.Build(graph); }
        catch (InvalidDataException error) { throw new InvalidDataException("Quality and LOD: " + error.Message, error); }
        var changes = new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>();
        foreach (var scope in scopes)
        {
            var levels = ScopeLevels(graph, scope);
            var bands = levels.Tiers.Select(tier => DrawLevels.Resolve(tier, presets, out _)).ToArray();
            var entries = new List<IReadOnlyList<TierMembership>>();
            var keys = new Dictionary<string, int>(StringComparer.Ordinal);
            foreach (var entry in scope.Entries)
            {
                var membership = Fit(Membership(entry.Renderer), bands);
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
            var resolved = entries.Count == 0 ? null : new ScopeTable(levels.Hysteresis, bands, entries);
            if (scope.GroupId is { } id) { if (resolved is not null) table.Spawnables[id] = resolved; }
            else table.Root = resolved;
        }
        return DrawOrderEdits.Apply(graph, changes);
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
        // #146: the project's default tier, for engines choosing bands while the game provides none (High: omitted).
        if (QualityLevels.CurrentDefaultTier != QualityLevels.DefaultTier)
            root[Property]!["defaultTier"] = QualityLevels.CurrentDefaultTier;
        return JsonSerializer.SerializeToUtf8Bytes(root);
    }

    /// <summary>
    /// What compiling this document with these presets would note: a preset missing from the project (its copy is
    /// used) and memberships in bands a tier no longer has (dropped). Shown by the converter and the editor.
    /// </summary>
    public static IReadOnlyList<string> Notes(GraphSnapshot graph, IReadOnlyList<LodPreset>? presets = null)
    {
        presets ??= QualityLevels.Presets;
        var notes = new List<string>();
        foreach (var scope in DrawOrder.Build(graph))
        {
            var levels = ScopeLevels(graph, scope);
            var bands = new IReadOnlyList<double>[QualityLevels.TierCount];
            for (var tier = 0; tier < bands.Length; tier++)
            {
                bands[tier] = DrawLevels.Resolve(levels.Tiers[tier], presets, out var note);
                if (note is not null) notes.Add($"{scope.Name}, {QualityLevels.Effective(QualityLevels.Tiers)[tier].Name}: {note}");
            }
            foreach (var entry in scope.Entries)
            {
                var membership = Membership(entry.Renderer);
                for (var tier = 0; tier < bands.Length; tier++)
                    foreach (var band in membership[tier].Bands.Where(band => band >= bands[tier].Count))
                        notes.Add($"'{entry.Renderer.Name}' was drawn in band {band + 1} of {QualityLevels.Effective(QualityLevels.Tiers)[tier].Name} " +
                            $"in {scope.Name}; that band no longer exists.");
            }
        }
        return notes;
    }

    private static ScopeLodLevels ScopeLevels(GraphSnapshot root, DrawOrderScope scope)
    {
        try
        {
            if (scope.GroupId is not { } id) return DrawLevels.Effective(DrawLevels.Normalize(root.LodLevels));
            return DrawLevels.Effective(DrawOrderEdits.Find(root, id) is { } node ? DrawLevels.Stored(node) : null);
        }
        catch (InvalidDataException error) { throw new InvalidDataException($"Quality and LOD of '{scope.Name}': {error.Message}", error); }
    }

    private static IReadOnlyList<TierMembership> Membership(GraphNodeSnapshot renderer)
    {
        try { return DrawLevels.Membership(renderer); }
        catch (InvalidDataException error)
        {
            throw new InvalidDataException($"Renderer '{renderer.Name}' (node {renderer.Id:D}): {error.Message}", error);
        }
    }

    /// <summary>The membership without bands its tier does not have.</summary>
    private static IReadOnlyList<TierMembership> Fit(IReadOnlyList<TierMembership> membership, IReadOnlyList<IReadOnlyList<double>> bands) =>
        membership.Select((tier, index) => tier.All || tier.Bands.All(band => band < bands[index].Count) ? tier
            : new TierMembership(false, tier.Bands.Where(band => band < bands[index].Count).ToArray())).ToArray();
}
