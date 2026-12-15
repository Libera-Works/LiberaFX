using System.Text.Json;

namespace LiberaFx.Models.Graph;

// #146/#185 edits of the Quality and LOD screen (docs/design/quality-lod.md §5). Each returns the changed document (or
// the same instance when nothing changes): a scope's settings on the root (GraphSnapshot.LodLevels) or a Spawnable
// Group (hidden "lodLevels"), a renderer's membership (hidden "drawLevels"). Band edits keep every renderer's
// membership pointing at the same distances: inserting a band shifts later indices, removing one drops it.
public static class DrawLevelsEdits
{
    /// <summary>A scope's effective settings (the default when nothing is stored).</summary>
    public static ScopeLodLevels Levels(GraphSnapshot root, Guid? scopeId)
    {
        if (scopeId is null) return DrawLevels.Effective(root.LodLevels);
        var node = DrawOrderEdits.Find(root, scopeId.Value) ?? throw new InvalidOperationException("The Spawnable Group is not in the document.");
        return DrawLevels.Effective(DrawLevels.Stored(node));
    }

    /// <summary>Stores a scope's settings.</summary>
    public static GraphSnapshot SetLevels(GraphSnapshot root, Guid? scopeId, ScopeLodLevels levels)
    {
        var stored = DrawLevels.Normalize(levels);
        if (scopeId is null)
            return DrawLevels.SerializeScope(root.LodLevels) == DrawLevels.SerializeScope(stored) ? root : root with { LodLevels = stored };
        var node = DrawOrderEdits.Find(root, scopeId.Value) ?? throw new InvalidOperationException("The Spawnable Group is not in the document.");
        if (node.Kind != GraphNodeKind.SpawnableGroup) throw new InvalidOperationException("Only the effect and Spawnable Groups have LOD settings.");
        var text = DrawLevels.SerializeScope(stored);
        if (DrawOrder.Text(node.Parameters, DrawLevels.ScopeParameterId) == text) return root;
        return DrawOrderEdits.Apply(root, new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>
        {
            [node.Id] = DrawOrderEdits.With(node.Parameters, DrawLevels.ScopeParameterId, "string", JsonSerializer.SerializeToElement(text))
        });
    }

    public static GraphSnapshot SetHysteresis(GraphSnapshot root, Guid? scopeId, double hysteresis) =>
        SetLevels(root, scopeId, Levels(root, scopeId) with { Hysteresis = hysteresis });

    /// <summary>A tier uses a project preset (its bands copied), or with null custom bands (the current bands kept).</summary>
    public static GraphSnapshot SetPreset(GraphSnapshot root, Guid? scopeId, int tier, Guid? presetId, IReadOnlyList<LodPreset> presets)
    {
        CheckTier(tier);
        var levels = Levels(root, scopeId);
        var current = levels.Tiers[tier];
        if (presetId is null) return SetTier(root, scopeId, tier, current with { Preset = null }, current.Bands);
        var preset = presets.FirstOrDefault(item => item.Id == presetId) ?? throw new InvalidOperationException("The project has no such LOD preset.");
        return SetTier(root, scopeId, tier, new LodTierBands(preset.Id, preset.Bands), current.Bands);
    }

    /// <summary>A tier's custom bands (metres, increasing). Memberships keep their distances where a band still exists.</summary>
    public static GraphSnapshot SetBands(GraphSnapshot root, Guid? scopeId, int tier, IReadOnlyList<double> bands)
    {
        CheckTier(tier);
        QualityLevels.ValidateBands(bands);
        var current = Levels(root, scopeId).Tiers[tier];
        return SetTier(root, scopeId, tier, new LodTierBands(null, bands.ToArray()), current.Bands);
    }

    /// <summary>Adds a band at distance (metres) to a tier's custom bands; a preset tier becomes custom.</summary>
    public static GraphSnapshot AddBand(GraphSnapshot root, Guid? scopeId, int tier, double distance)
    {
        CheckTier(tier);
        var bands = Levels(root, scopeId).Tiers[tier].Bands;
        if (bands.Contains(distance)) throw new InvalidOperationException("That LOD band already exists.");
        return SetBands(root, scopeId, tier, bands.Append(distance).Order().ToArray());
    }

    public static GraphSnapshot RemoveBand(GraphSnapshot root, Guid? scopeId, int tier, int band)
    {
        CheckTier(tier);
        var bands = Levels(root, scopeId).Tiers[tier].Bands;
        if (band < 0 || band >= bands.Count) throw new InvalidOperationException("No such LOD band.");
        return SetBands(root, scopeId, tier, bands.Where((_, index) => index != band).ToArray());
    }

    /// <summary>Changes one band's distance; it must stay between its neighbours.</summary>
    public static GraphSnapshot MoveBand(GraphSnapshot root, Guid? scopeId, int tier, int band, double distance)
    {
        CheckTier(tier);
        var bands = Levels(root, scopeId).Tiers[tier].Bands.ToArray();
        if (band < 0 || band >= bands.Length) throw new InvalidOperationException("No such LOD band.");
        bands[band] = distance;
        QualityLevels.ValidateBands(bands);
        var levels = Levels(root, scopeId);
        return SetLevels(root, scopeId, levels with
        {
            Tiers = levels.Tiers.Select((item, index) => index == tier ? new LodTierBands(null, bands) : item).ToArray()
        });
    }

    /// <summary>A renderer's membership at one tier (All LODs, some bands, or never).</summary>
    public static GraphSnapshot SetMembership(GraphSnapshot root, Guid rendererId, int tier, TierMembership membership)
    {
        CheckTier(tier);
        var renderer = DrawOrderEdits.Find(root, rendererId) ?? throw new InvalidOperationException("The renderer is not in the document.");
        if (!DrawOrder.IsRenderer(renderer.Kind)) throw new InvalidOperationException("Only renderer cards have a quality / LOD membership.");
        var list = DrawLevels.Membership(renderer).ToArray();
        list[tier] = membership.All ? TierMembership.Always : new TierMembership(false, membership.Bands.Distinct().Order().ToArray());
        return SetRendererMembership(root, renderer, list);
    }

    /// <summary>The renderer cards of a scope (Draw Stack order).</summary>
    public static IReadOnlyList<DrawOrderEntry> Entries(GraphSnapshot root, Guid? scopeId) =>
        DrawOrder.Build(root).FirstOrDefault(scope => scope.GroupId == scopeId)?.Entries
            ?? throw new InvalidOperationException("The scope is not in the document.");

    private static GraphSnapshot SetRendererMembership(GraphSnapshot root, GraphNodeSnapshot renderer, IReadOnlyList<TierMembership> membership)
    {
        var text = DrawLevels.SerializeMembership(membership);
        if ((DrawOrder.Text(renderer.Parameters, DrawLevels.RendererParameterId) ?? "") == text) return root;
        return DrawOrderEdits.Apply(root, new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>
        {
            [renderer.Id] = DrawOrderEdits.With(renderer.Parameters, DrawLevels.RendererParameterId, "string", JsonSerializer.SerializeToElement(text))
        });
    }

    // A tier's new bands; each renderer's band indices follow their distances (a removed distance drops out).
    private static GraphSnapshot SetTier(GraphSnapshot root, Guid? scopeId, int tier, LodTierBands next, IReadOnlyList<double> before)
    {
        var levels = Levels(root, scopeId);
        var after = next.Bands;
        var remap = before.Select(distance => after.ToList().IndexOf(distance)).ToArray();
        var changed = SetLevels(root, scopeId, levels with { Tiers = levels.Tiers.Select((item, index) => index == tier ? next : item).ToArray() });
        if (remap.Select((target, index) => target == index).All(same => same) && after.Count >= before.Count) return changed;
        foreach (var entry in Entries(changed, scopeId))
        {
            var renderer = DrawOrderEdits.Find(changed, entry.Renderer.Id)!;
            var membership = DrawLevels.Membership(renderer).ToArray();
            if (membership[tier].All || membership[tier].Bands.Count == 0) continue;
            var bands = membership[tier].Bands.Where(band => band < remap.Length && remap[band] >= 0).Select(band => remap[band]).ToArray();
            membership[tier] = new TierMembership(false, bands);
            changed = SetRendererMembership(changed, renderer, membership);
        }
        return changed;
    }

    private static void CheckTier(int tier)
    {
        if (tier < 0 || tier >= QualityLevels.TierCount) throw new ArgumentOutOfRangeException(nameof(tier), "Quality tiers are 0..4.");
    }
}
