using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #146/#185/#247 the Quality and LOD screen (docs/design/quality-lod.md §5). It is a second page of the Draw Stack
// screen: the root overview's Quality and LOD card (under the Draw Order card) opens the Draw Stack on this page. Every
// edit rewrites the effect's LOD settings or a row's hidden drawLevels as one undoable document edit.
public sealed partial class GraphWorkspaceViewModel
{
    private bool _qualityLodPage;

    /// <summary>The Draw Stack screen shows its Quality and LOD page.</summary>
    public bool IsQualityLodOverview => IsDrawOrderOverview && _document._qualityLodPage;

    /// <summary>The Draw Stack screen shows its draw order page.</summary>
    public bool IsDrawOrderPage => IsDrawOrderOverview && !_document._qualityLodPage;

    public void ShowQualityLodOverview()
    {
        if (!ReferenceEquals(_document, this)) { _document.ShowQualityLodOverview(); return; }
        ShowDrawOrderOverview();
        if (!IsDrawOrderOverview) return;
        _qualityLodPage = true;
        RaiseQualityLodPage();
        RefreshBreadcrumbs();
    }

    /// <summary>Switches the Draw Stack screen between its draw order and Quality and LOD pages.</summary>
    public void SetQualityLodPage(bool qualityLod)
    {
        if (!ReferenceEquals(_document, this)) { _document.SetQualityLodPage(qualityLod); return; }
        if (_qualityLodPage == qualityLod) return;
        _qualityLodPage = qualityLod;
        RaiseQualityLodPage();
        RefreshBreadcrumbs();
    }

    internal void RaiseQualityLodPage()
    {
        OnPropertyChanged(nameof(IsQualityLodOverview));
        OnPropertyChanged(nameof(IsDrawOrderPage));
    }

    /// <summary>The effect's LOD settings (the default when nothing is stored).</summary>
    public ScopeLodLevels QualityLodLevels() => DrawLevelsEdits.Levels(_document.CreateSnapshot());

    /// <summary>#247 the rows of the Quality and LOD table (draws, their cards, Spawnable Groups).</summary>
    public IReadOnlyList<DrawLevelsRow> QualityLodRows() => DrawLevelsTree.Build(_document.CreateSnapshot());

    /// <summary>The project's LOD presets.</summary>
    public IReadOnlyList<LodPreset> LodPresets => QualityLevels.Presets;

    private int? _qualityLodTier;

    /// <summary>#247 the tier card selected on the page; the Inspector edits its LODs. Null = none.</summary>
    public int? SelectedQualityLodTier
    {
        get => _document._qualityLodTier;
        set
        {
            if (!ReferenceEquals(_document, this)) { _document.SelectedQualityLodTier = value; return; }
            if (value is { } tier && (tier < 0 || tier >= QualityLevels.TierCount)) throw new ArgumentOutOfRangeException(nameof(value));
            if (_qualityLodTier == value) return;
            _qualityLodTier = value;
            OnPropertyChanged(nameof(SelectedQualityLodTier));
        }
    }

    /// <summary>What a compile would note: a preset missing from the project, a membership in a removed band.</summary>
    public IReadOnlyList<string> QualityLodNotes() => DrawLevelsLowering.Notes(_document.CreateSnapshot(), QualityLevels.Presets);

    /// <summary>
    /// The Quality and LOD card's summary: tiers in use, tiers with LODs, rows limited somewhere,
    /// e.g. "Tiers: Low, Medium, High · LOD: High 20 / 60 m · 2 limited draws".
    /// </summary>
    public string QualityLodSummary()
    {
        var text = LocalizationService.Shared;
        var tiers = string.Join(", ", QualityLevels.UsedTiers().Select(index => QualityLevels.Tiers[index].Name));
        var root = _document.CreateSnapshot();
        var levels = DrawLevelsEdits.Levels(root);
        var bands = new List<string>();
        for (var tier = 0; tier < QualityLevels.TierCount; tier++)
            if (levels.Tiers[tier].Bands.Count > 0)
                bands.Add($"{QualityLevels.Tiers[tier].Name} {DrawLevels.Describe(levels.Tiers[tier].Bands)}");
        var limited = DrawLevelsTree.Walk(DrawLevelsTree.Build(root)).Count(place => place.Row.Membership.Any(item => !item.All));
        return text.Get("QualityLod.Summary", tiers, bands.Count == 0 ? text.Get("QualityLod.NoBands") : string.Join(" · ", bands.Take(4)), limited);
    }

    /// <summary>#233: the effect's budget group, priority and When over budget (quality-lod.md §8.3).</summary>
    public bool SetEffectBudget(EffectBudget budget) =>
        ApplyQualityEdit(root => DrawLevelsEdits.SetBudget(root, budget));

    public bool SetLodHysteresis(double hysteresis) =>
        ApplyQualityEdit(root => DrawLevelsEdits.SetHysteresis(root, hysteresis));

    /// <summary>#249: the effect's LOD transition window in seconds (null = the project's value).</summary>
    public bool SetLodTransition(double? seconds) =>
        ApplyQualityEdit(root => DrawLevelsEdits.SetTransition(root, seconds));

    /// <summary>A tier uses a project preset, or (null) custom bands.</summary>
    public bool SetLodPreset(int tier, Guid? presetId) =>
        ApplyQualityEdit(root => DrawLevelsEdits.SetPreset(root, tier, presetId, QualityLevels.Presets));

    public bool SetLodBands(int tier, IReadOnlyList<double> bands) =>
        ApplyQualityEdit(root => DrawLevelsEdits.SetBands(root, tier, bands));

    /// <summary>The "+ LOD" button: a band at 20 m, or twice the last border.</summary>
    public bool AddLodBand(int tier) =>
        ApplyQualityEdit(root => DrawLevelsEdits.AddBand(root, tier, DrawLevelsEdits.NextBandDistance(root, tier)));

    public bool AddLodBand(int tier, double distance) =>
        ApplyQualityEdit(root => DrawLevelsEdits.AddBand(root, tier, distance));

    public bool MoveLodBand(int tier, int band, double distance) =>
        ApplyQualityEdit(root => DrawLevelsEdits.MoveBand(root, tier, band, distance));

    public bool RemoveLodBand(int tier, int band) =>
        ApplyQualityEdit(root => DrawLevelsEdits.RemoveBand(root, tier, band));

    /// <summary>A row's membership at one tier: All LODs, some bands, or never.</summary>
    public bool SetDrawLevel(Guid nodeId, int tier, TierMembership membership) =>
        ApplyQualityEdit(root => DrawLevelsEdits.SetMembership(root, nodeId, tier, membership));

    /// <summary>#391 a row's check at a Feature Level (1..3).</summary>
    public bool SetFeatureLevelOn(Guid nodeId, int level, bool on) =>
        ApplyQualityEdit(root => DrawLevelsEdits.SetFeatureLevelOn(root, nodeId, level, on));

    /// <summary>
    /// #391 the Feature Level columns of the table: the levels of the renderers that the project checks for the effect's engines, with these
    /// renderers. None while all of them have the same level. A level that a row is already off at always has its column.
    /// </summary>
    public IReadOnlyList<(int Level, IReadOnlyList<TargetRendererChoice> Renderers)> FeatureLevelColumns(IReadOnlyList<DrawLevelsRow> rows)
    {
        var used = TargetRenderers.For(EngineTargets.Effective(_document.CreateSnapshot()));
        var levels = used.Select(choice => choice.LiberaFeatureLevel!.Value).Distinct().ToArray();
        var off = DrawLevels.LevelsOf(DrawLevelsTree.Walk(rows).Aggregate(0, (mask, place) => mask | place.Row.OffAt));
        return [.. (levels.Length > 1 ? levels.Union(off) : off).Order().Select(level =>
            (level, (IReadOnlyList<TargetRendererChoice>)[.. used.Where(choice => choice.LiberaFeatureLevel == level)]))];
    }

    /// <summary>#231 a row's When off: Stop (its simulation stops where it is off at the tier) or Hide.</summary>
    public bool SetQualityStop(Guid nodeId, bool stop) =>
        ApplyQualityEdit(root => DrawLevelsEdits.SetStop(root, nodeId, stop));

    /// <summary>The Quality Profiles check of a row at a tier.</summary>
    public bool SetQualityOn(Guid nodeId, int tier, bool on) =>
        ApplyQualityEdit(root => DrawLevelsEdits.SetTierOn(root, nodeId, tier, on));

    /// <summary>A row's check in one LOD of a tier (band = the band count: beyond the last LOD).</summary>
    public bool SetLodOn(Guid nodeId, int tier, int band, bool on) =>
        ApplyQualityEdit(root => DrawLevelsEdits.SetLodOn(root, nodeId, tier, band, on));

    // The table has the rows of every scope, also those of the fluids in its Local Field graph, and a moved LOD distance changes each of them.
    private bool ApplyQualityEdit(Func<GraphSnapshot, GraphSnapshot> edit) =>
        ApplyDrawOrderEdit(edit, "Messages.History.QualityLodEdit", wholeDocument: true);
}
