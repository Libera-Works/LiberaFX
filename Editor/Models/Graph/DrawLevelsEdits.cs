using System.Text.Json;

namespace LiberaFx.Models.Graph;

// #146/#185/#247 edits of the Quality and LOD screen (docs/design/quality-lod.md §5). Each returns the changed document
// (or the same instance when nothing changes): the effect's bands and hysteresis (GraphSnapshot.LodLevels, one set for
// the whole effect) or one row's membership (hidden "drawLevels" of a Spawnable Group, a draw or a renderer card).
// Band edits keep every row on the same distances: inserting a band shifts later indices, removing one drops it, and
// a tier left without bands draws its rows at every distance. A row is edited only while every row above it draws at
// that tier (the parent rule), and not inside an Effect node copy.
public static class DrawLevelsEdits
{
    /// <summary>The effect's LOD settings (the default when nothing is stored).</summary>
    public static ScopeLodLevels Levels(GraphSnapshot root) => DrawLevels.Effective(root.LodLevels);

    /// <summary>Stores the effect's LOD settings.</summary>
    public static GraphSnapshot SetLevels(GraphSnapshot root, ScopeLodLevels levels)
    {
        var stored = DrawLevels.Normalize(levels);
        return DrawLevels.SerializeScope(root.LodLevels) == DrawLevels.SerializeScope(stored) ? root : root with { LodLevels = stored };
    }

    public static GraphSnapshot SetHysteresis(GraphSnapshot root, double hysteresis) =>
        SetLevels(root, Levels(root) with { Hysteresis = hysteresis });

    /// <summary>#249: the effect's LOD transition window in seconds (0 = instant; null = the project's value).</summary>
    public static GraphSnapshot SetTransition(GraphSnapshot root, double? seconds) =>
        SetLevels(root, Levels(root) with { Transition = seconds });

    /// <summary>#233: the effect's budget group (null or "" = none), priority and When over budget.</summary>
    public static GraphSnapshot SetBudget(GraphSnapshot root, EffectBudget budget)
    {
        var normalized = budget with { Group = string.IsNullOrWhiteSpace(budget.Group) ? null : budget.Group.Trim() };
        EffectBudget.Validate(normalized);
        return SetLevels(root, Levels(root) with { Budget = normalized.IsDefault ? null : normalized });
    }

    public static EffectBudget Budget(GraphSnapshot root) => Levels(root).Budget ?? EffectBudget.Default;

    /// <summary>A tier uses a project preset (its bands copied), or with null custom bands (the current bands kept).</summary>
    public static GraphSnapshot SetPreset(GraphSnapshot root, int tier, Guid? presetId, IReadOnlyList<LodPreset> presets)
    {
        CheckTier(tier);
        var current = Levels(root).Tiers[tier];
        if (presetId is null) return SetTier(root, tier, current with { Preset = null }, current.Bands);
        var preset = presets.FirstOrDefault(item => item.Id == presetId) ?? throw new InvalidOperationException("The project has no such LOD preset.");
        return SetTier(root, tier, new LodTierBands(preset.Id, preset.Bands), current.Bands);
    }

    /// <summary>A tier's custom bands (metres, increasing). Rows keep their distances where a band still exists.</summary>
    public static GraphSnapshot SetBands(GraphSnapshot root, int tier, IReadOnlyList<double> bands)
    {
        CheckTier(tier);
        QualityLevels.ValidateBands(bands);
        return SetTier(root, tier, new LodTierBands(null, bands.ToArray()), Levels(root).Tiers[tier].Bands);
    }

    /// <summary>Adds a band at distance (metres) to a tier's custom bands; a preset tier becomes custom.</summary>
    public static GraphSnapshot AddBand(GraphSnapshot root, int tier, double distance)
    {
        CheckTier(tier);
        var bands = Levels(root).Tiers[tier].Bands;
        if (bands.Contains(distance)) throw new InvalidOperationException("That LOD band already exists.");
        return SetBands(root, tier, bands.Append(distance).Order().ToArray());
    }

    /// <summary>The distance the "+ LOD" button gives a new band: 20 m first, then twice the last border.</summary>
    public static double NextBandDistance(GraphSnapshot root, int tier)
    {
        CheckTier(tier);
        var bands = Levels(root).Tiers[tier].Bands;
        return bands.Count == 0 ? 20 : Math.Min(bands[^1] * 2, 1e9);
    }

    public static GraphSnapshot RemoveBand(GraphSnapshot root, int tier, int band)
    {
        CheckTier(tier);
        var bands = Levels(root).Tiers[tier].Bands;
        if (band < 0 || band >= bands.Count) throw new InvalidOperationException("No such LOD band.");
        return SetBands(root, tier, bands.Where((_, index) => index != band).ToArray());
    }

    /// <summary>Changes one band's distance; it must stay between its neighbours. Rows keep their band indices.</summary>
    public static GraphSnapshot MoveBand(GraphSnapshot root, int tier, int band, double distance)
    {
        CheckTier(tier);
        var levels = Levels(root);
        var bands = levels.Tiers[tier].Bands.ToArray();
        if (band < 0 || band >= bands.Length) throw new InvalidOperationException("No such LOD band.");
        bands[band] = distance;
        QualityLevels.ValidateBands(bands);
        return SetLevels(root, levels with
        {
            Tiers = levels.Tiers.Select((item, index) => index == tier ? new LodTierBands(null, bands) : item).ToArray()
        });
    }

    /// <summary>
    /// A row's membership at one tier (every distance, some bands, or never). Refused inside an Effect node copy, for
    /// band lists on an Effect node (it counts its own effect's bands), and while a row above it is off at that tier.
    /// </summary>
    public static GraphSnapshot SetMembership(GraphSnapshot root, Guid nodeId, int tier, TierMembership membership)
    {
        CheckTier(tier);
        var place = Editable(root, nodeId, tier);
        if (place.Row.TiersOnly && !membership.All && membership.Bands.Count > 0)
            throw new InvalidOperationException(place.Row.OwnBands ? $"'{place.Row.Node.Name}' plays its own effect's LOD: it is on or off per tier."
                : $"'{place.Row.Node.Name}' has no LOD: it is on or off per tier.");
        var list = place.Row.Membership.ToArray();
        list[tier] = membership.All ? TierMembership.Always : new TierMembership(false, membership.Bands.Distinct().Order().ToArray());
        return SetRowMembership(root, place.Row.Node, list);
    }

    /// <summary>The Quality Profiles check: on draws at every distance, off never draws at that tier.</summary>
    public static GraphSnapshot SetTierOn(GraphSnapshot root, Guid nodeId, int tier, bool on) =>
        SetMembership(root, nodeId, tier, on ? TierMembership.Always : TierMembership.Never);

    /// <summary>
    /// #391 the check of a row at a Feature Level (1..3). Refused inside an Effect node copy and while a row above it is off there.
    /// </summary>
    public static GraphSnapshot SetFeatureLevelOn(GraphSnapshot root, Guid nodeId, int level, bool on)
    {
        var bit = DrawLevels.LevelBit(level);
        var place = Editable(root, nodeId);
        if (place.Ancestors.FirstOrDefault(ancestor => (ancestor.OffAt & bit) != 0) is { } off)
            throw new InvalidOperationException($"'{off.Node.Name}' above '{place.Row.Node.Name}' is off at Feature Level {level}.");
        var before = place.Row.OffAt;
        var mask = on ? before & ~bit : before | bit;
        return mask == before ? root : DrawOrderEdits.Apply(root, new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>
        {
            [nodeId] = DrawOrderEdits.With(place.Row.Node.Parameters, DrawLevels.OffAtParameterId, "string",
                JsonSerializer.SerializeToElement(DrawLevels.SerializeOffAt(mask)))
        });
    }

    /// <summary>
    /// The check of one LOD (band index; the band count = beyond the last band) in a tier's LOD list. Beyond the last
    /// band a row draws only when it draws at every distance, so checking it needs every band on and unchecking any band
    /// unchecks it. A row keeps at least one band: turn it off in Quality Profiles instead.
    /// </summary>
    public static GraphSnapshot SetLodOn(GraphSnapshot root, Guid nodeId, int tier, int band, bool on)
    {
        CheckTier(tier);
        var count = Levels(root).Tiers[tier].Bands.Count;
        if (band < 0 || band > count) throw new InvalidOperationException("No such LOD band.");
        var current = Editable(root, nodeId, tier).Row.Membership[tier];
        if (current.IsNever) throw new InvalidOperationException("The row is off at that tier; turn it on in Quality Profiles first.");
        var bands = current.All ? Enumerable.Range(0, count).ToList() : current.Bands.ToList();
        TierMembership next;
        if (band == count)
        {
            if (on && bands.Count < count) throw new InvalidOperationException("A row draws beyond the last LOD only when it is on in every LOD.");
            next = on ? TierMembership.Always : new TierMembership(false, bands);
        }
        else
        {
            if (on) { if (!bands.Contains(band)) bands.Add(band); }
            else bands.Remove(band);
            next = current.All && on ? current : new TierMembership(false, bands.Order().ToArray());
        }
        if (next.IsNever) throw new InvalidOperationException("A row stays on in at least one LOD; turn it off in Quality Profiles instead.");
        return SetMembership(root, nodeId, tier, next);
    }

    /// <summary>
    /// #231 a row's When off: Stop (its simulation stops where the row is off at the quality tier) or Hide (only its
    /// drawing stops). Spawnable Groups and CPU / GPU Particles only; refused inside an Effect node copy.
    /// </summary>
    public static GraphSnapshot SetStop(GraphSnapshot root, Guid nodeId, bool stop)
    {
        var place = DrawLevelsTree.Find(DrawLevelsTree.Build(root), nodeId)
            ?? throw new InvalidOperationException("Only Spawnable Groups and CPU / GPU Particles can stop where they are off.");
        if (!DrawLevels.CanStop(place.Row.Node))
            throw new InvalidOperationException($"'{place.Row.Node.Name}' only draws: it has no simulation to stop.");
        if (place.Row.ReadOnly) throw new InvalidOperationException($"'{place.Row.Node.Name}' is inside an Effect node copy; edit its effect file.");
        if (DrawLevels.Stops(place.Row.Node) == stop) return root;
        return DrawOrderEdits.Apply(root, new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>
        {
            [nodeId] = DrawOrderEdits.With(place.Row.Node.Parameters, DrawLevels.WhenOffParameterId, "string",
                JsonSerializer.SerializeToElement(stop ? DrawLevels.StopValue : ""))
        });
    }

    /// <summary>The renderer cards of a scope (Draw Stack order).</summary>
    public static IReadOnlyList<DrawOrderEntry> Entries(GraphSnapshot root, Guid? scopeId) =>
        DrawOrder.Build(root).FirstOrDefault(scope => scope.GroupId == scopeId)?.Entries
            ?? throw new InvalidOperationException("The scope is not in the document.");

    private static DrawLevelsPlace Editable(GraphSnapshot root, Guid nodeId, int tier)
    {
        var place = Editable(root, nodeId);
        if (place.Ancestors.FirstOrDefault(ancestor => ancestor.Membership[tier].IsNever) is { } off)
            throw new InvalidOperationException($"'{off.Node.Name}' above '{place.Row.Node.Name}' is off at that tier.");
        return place;
    }

    private static DrawLevelsPlace Editable(GraphSnapshot root, Guid nodeId)
    {
        var place = DrawLevelsTree.Find(DrawLevelsTree.Build(root), nodeId)
            ?? throw new InvalidOperationException("Only Spawnable Groups, draws and renderer cards have a quality / LOD membership.");
        if (place.Row.ReadOnly) throw new InvalidOperationException($"'{place.Row.Node.Name}' is inside an Effect node copy; edit its effect file.");
        return place;
    }

    private static GraphSnapshot SetRowMembership(GraphSnapshot root, GraphNodeSnapshot node, IReadOnlyList<TierMembership> membership)
    {
        var text = DrawLevels.SerializeMembership(membership);
        if ((DrawOrder.Text(node.Parameters, DrawLevels.RendererParameterId) ?? "") == text) return root;
        return DrawOrderEdits.Apply(root, new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>
        {
            [node.Id] = DrawOrderEdits.With(node.Parameters, DrawLevels.RendererParameterId, "string", JsonSerializer.SerializeToElement(text))
        });
    }

    // A tier's new bands; each row's band indices follow their distances (a removed distance drops out), and a tier left
    // without bands draws the rows that drew somewhere at every distance. Rows inside Effect node copies count their own
    // effect's bands and are not touched.
    private static GraphSnapshot SetTier(GraphSnapshot root, int tier, LodTierBands next, IReadOnlyList<double> before)
    {
        var levels = Levels(root);
        var after = next.Bands;
        var remap = before.Select(distance => after.ToList().IndexOf(distance)).ToArray();
        var changed = SetLevels(root, levels with { Tiers = levels.Tiers.Select((item, index) => index == tier ? next : item).ToArray() });
        if (remap.Select((target, index) => target == index).All(same => same) && after.Count >= before.Count) return changed;
        foreach (var place in DrawLevelsTree.Walk(DrawLevelsTree.Build(changed)).ToArray())
        {
            if (place.Row.ReadOnly || place.Row.TiersOnly) continue;
            var node = DrawOrderEdits.Find(changed, place.Row.Node.Id)!;
            var membership = DrawLevels.Membership(node).ToArray();
            if (membership[tier].All || membership[tier].Bands.Count == 0) continue;
            var bands = membership[tier].Bands.Where(band => band < remap.Length && remap[band] >= 0).Select(band => remap[band]).ToArray();
            membership[tier] = after.Count == 0 ? TierMembership.Always : new TierMembership(false, bands);
            changed = SetRowMembership(changed, node, membership);
        }
        return changed;
    }

    private static void CheckTier(int tier)
    {
        if (tier < 0 || tier >= QualityLevels.TierCount) throw new ArgumentOutOfRangeException(nameof(tier), "Quality tiers are 0..4.");
    }
}
