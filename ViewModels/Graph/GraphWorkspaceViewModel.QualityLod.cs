using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #146/#185 the Quality and LOD screen (docs/design/quality-lod.md §5). It is a second page of the Draw Stack screen:
// the root overview's Quality and LOD card (under the Draw Order card) opens the Draw Stack on this page. Every edit
// rewrites a scope's LOD settings or a renderer's hidden drawLevels as one undoable document edit.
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

    /// <summary>A scope's LOD settings (the default when nothing is stored).</summary>
    public ScopeLodLevels QualityLodLevels(Guid? scopeId) => DrawLevelsEdits.Levels(_document.CreateSnapshot(), scopeId);

    /// <summary>The project's LOD presets.</summary>
    public IReadOnlyList<LodPreset> LodPresets => QualityLevels.Presets;

    /// <summary>What a compile would note: a preset missing from the project, a membership in a removed band.</summary>
    public IReadOnlyList<string> QualityLodNotes() => DrawLevelsLowering.Notes(_document.CreateSnapshot(), QualityLevels.Presets);

    /// <summary>
    /// The Quality and LOD card's summary: tiers in use, scopes with bands, cards limited somewhere,
    /// e.g. "Tiers: Low, Medium, High · LOD: Effect High 20 / 60 m · 2 limited draws".
    /// </summary>
    public string QualityLodSummary()
    {
        var text = LocalizationService.Shared;
        var tiers = string.Join(", ", QualityLevels.UsedTiers().Select(index => QualityLevels.Tiers[index].Name));
        var root = _document.CreateSnapshot();
        var bands = new List<string>();
        var limited = 0;
        foreach (var scope in DrawOrderScopes())
        {
            var levels = DrawLevelsEdits.Levels(root, scope.GroupId);
            for (var tier = 0; tier < QualityLevels.TierCount; tier++)
                if (levels.Tiers[tier].Bands.Count > 0)
                    bands.Add($"{scope.Name} {QualityLevels.Tiers[tier].Name} {DrawLevels.Describe(levels.Tiers[tier].Bands)}");
            limited += scope.Entries.Count(entry => DrawLevels.Membership(entry.Renderer).Any(item => !item.All));
        }
        return text.Get("QualityLod.Summary", tiers, bands.Count == 0 ? text.Get("QualityLod.NoBands") : string.Join(" · ", bands.Take(4)), limited);
    }

    public bool SetLodHysteresis(Guid? scopeId, double hysteresis) =>
        ApplyDrawOrderEdit(root => DrawLevelsEdits.SetHysteresis(root, scopeId, hysteresis), "Messages.History.QualityLodEdit");

    /// <summary>A tier uses a project preset, or (null) custom bands.</summary>
    public bool SetLodPreset(Guid? scopeId, int tier, Guid? presetId) =>
        ApplyDrawOrderEdit(root => DrawLevelsEdits.SetPreset(root, scopeId, tier, presetId, QualityLevels.Presets), "Messages.History.QualityLodEdit");

    public bool SetLodBands(Guid? scopeId, int tier, IReadOnlyList<double> bands) =>
        ApplyDrawOrderEdit(root => DrawLevelsEdits.SetBands(root, scopeId, tier, bands), "Messages.History.QualityLodEdit");

    public bool AddLodBand(Guid? scopeId, int tier, double distance) =>
        ApplyDrawOrderEdit(root => DrawLevelsEdits.AddBand(root, scopeId, tier, distance), "Messages.History.QualityLodEdit");

    public bool RemoveLodBand(Guid? scopeId, int tier, int band) =>
        ApplyDrawOrderEdit(root => DrawLevelsEdits.RemoveBand(root, scopeId, tier, band), "Messages.History.QualityLodEdit");

    /// <summary>A renderer card's membership at one tier: All LODs, some bands, or never.</summary>
    public bool SetDrawLevel(Guid rendererId, int tier, TierMembership membership) =>
        ApplyDrawOrderEdit(root => DrawLevelsEdits.SetMembership(root, rendererId, tier, membership), "Messages.History.QualityLodEdit");
}
