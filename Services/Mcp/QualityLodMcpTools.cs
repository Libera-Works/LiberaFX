using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #146/#185 quality and LOD for AI clients (docs/design/quality-lod.md §5): read and edit the Quality and LOD page of
// the active effect (one undo step per edit, like the screen) and the project's quality tier names and LOD presets.
[McpServerToolType]
public sealed class QualityLodMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_quality_lod", Destructive = false, OpenWorld = false)]
    [Description("Read or edit the active effect's quality and LOD (Draw Order card › Quality and LOD). The game passes the quality tier (0 Low, 1 Medium, 2 High, 3 Ultra, 4 Cinematic; the project may rename them); each camera picks its own LOD band from its distance to the scope owner, and the simulation is never changed. Scopes: the effect root (scopeId omitted) and each Spawnable Group (its node GUID), each with hysteresis (0..0.5, a fraction of the border distance) and per tier its bands (increasing distances in metres; band i = nearer than bands[i]) from a project preset (presetId) or custom. Each renderer card has per tier a membership: all (every distance), bands (indices it draws in) or never. action: read (default), hysteresis (scopeId, value), preset (scopeId, tier, presetId; empty presetId = custom, keeping the distances), bands (scopeId, tier, bands as \"20, 60\"; memberships keep their distances, a removed distance drops out), membership (rendererId, tier, membership \"all\", \"never\" or band indices \"0,1\"). Presets are baked when the effect compiles. Returns the scopes, notes a compile would print, and the tiers.")]
    public static Task<string> QualityLod(ActiveGraphProvider graphs,
        [Description("read, hysteresis, preset, bands or membership.")] string action = "read",
        [Description("Spawnable Group node GUID; omit for the effect root.")] string? scopeId = null,
        [Description("Quality tier 0..4 (preset, bands, membership).")] int tier = 2,
        [Description("Hysteresis 0..0.5 (hysteresis).")] double value = 0.1,
        [Description("A project LOD preset id (preset); empty for custom bands.")] string? presetId = null,
        [Description("Band distances in metres, comma-separated (bands).")] string? bands = null,
        [Description("Renderer node GUID (membership), rendererId from read.")] string? rendererId = null,
        [Description("all, never, or band indices such as \"0,1\" (membership).")] string? membership = null) =>
        Execute(() =>
        {
            var graph = graphs.Graph;
            Guid? scope = scopeId is null or "" ? null : Guid.TryParse(scopeId, out var parsed) ? parsed : throw new ArgumentException("scopeId must be a GUID.");
            var root = graph.Document.CreateSnapshot();
            switch (action)
            {
                case "read": break;
                case "hysteresis":
                    DrawLevelsEdits.SetHysteresis(root, scope, value);
                    graph.SetLodHysteresis(scope, value);
                    break;
                case "preset":
                    Guid? preset = presetId is null or "" ? null : Guid.TryParse(presetId, out var id) ? id : throw new ArgumentException("presetId must be a GUID.");
                    DrawLevelsEdits.SetPreset(root, scope, tier, preset, QualityLevels.Presets);
                    graph.SetLodPreset(scope, tier, preset);
                    break;
                case "bands":
                    var list = ParseBands(bands);
                    DrawLevelsEdits.SetBands(root, scope, tier, list);
                    graph.SetLodBands(scope, tier, list);
                    break;
                case "membership":
                    var renderer = Guid.TryParse(rendererId, out var rendererGuid) ? rendererGuid : throw new ArgumentException("rendererId must be a GUID.");
                    var next = ParseMembership(membership);
                    DrawLevelsEdits.SetMembership(root, renderer, tier, next);
                    graph.SetDrawLevel(renderer, tier, next);
                    break;
                default: throw new ArgumentException("action is read, hysteresis, preset, bands or membership.");
            }
            return Describe(graph);
        });

    [McpServerTool(Name = "libera_quality_settings", Destructive = false, OpenWorld = false)]
    [Description("Read or edit the active project's quality tiers and LOD presets, saved in its Project settings file (project.lfxsettings, libera_project_settings_file). Five fixed tier slots (0..4): each has a name and whether the project uses it; defaultTier is the tier used when the game passes none. LOD presets are named band lists (increasing metres) that effects reference by id; an effect picks up a changed preset on its next compile. action: read (default), tier (index, name, used), default (index), preset (id to replace or omit to add, name, bands as \"20, 60\"), removePreset (id). Effects keep a copy of a removed preset's bands and say so when they compile.")]
    public static Task<string> QualitySettings(MainViewModel documents,
        [Description("read, tier, default, preset or removePreset.")] string action = "read",
        [Description("Tier slot 0..4 (tier, default).")] int index = 2,
        [Description("Tier or preset name.")] string? name = null,
        [Description("Whether the project uses the tier (tier).")] bool used = true,
        [Description("Preset id (preset to replace, removePreset).")] string? id = null,
        [Description("Preset band distances in metres, comma-separated (preset).")] string? bands = null) =>
        Execute(() =>
        {
            var profiles = documents.TeamProfiles;
            var settings = profiles.Active.Settings;
            var tiers = settings.EffectiveQualityTiers.ToList();
            var defaultTier = settings.EffectiveDefaultQualityTier;
            var presets = settings.EffectiveLodPresets.ToList();
            if (action != "read")
            {
                switch (action)
                {
                    case "tier":
                        if (index is < 0 or >= QualityLevels.TierCount) throw new ArgumentException("index is 0..4.");
                        tiers[index] = new QualityTierSlot((name ?? tiers[index].Name).Trim(), used);
                        break;
                    case "default":
                        defaultTier = index;
                        break;
                    case "preset":
                        Guid? key = id is null or "" ? null : Guid.TryParse(id, out var parsed) ? parsed : throw new ArgumentException("id must be a GUID.");
                        var existing = key is null ? -1 : presets.FindIndex(item => item.Id == key);
                        if (key is not null && existing < 0) throw new ArgumentException($"No LOD preset has id '{id}'. Omit id to add one.");
                        var entry = new LodPreset(key ?? Guid.NewGuid(), (name ?? (existing >= 0 ? presets[existing].Name : "")).Trim(),
                            bands is null && existing >= 0 ? presets[existing].Bands : ParseBands(bands));
                        if (existing >= 0) presets[existing] = entry;
                        else presets.Add(entry);
                        break;
                    case "removePreset":
                        var removed = Guid.TryParse(id, out var removeId) ? presets.RemoveAll(item => item.Id == removeId) : 0;
                        if (removed == 0) throw new ArgumentException($"No LOD preset has id '{id}'.");
                        break;
                    default: throw new ArgumentException("action is read, tier, default, preset or removePreset.");
                }
                if (!profiles.SaveQualityLevels(profiles.Active.Id, tiers, defaultTier, presets)) throw new InvalidOperationException(profiles.Status);
                settings = profiles.Active.Settings;
            }
            return new
            {
                tiers = settings.EffectiveQualityTiers.Select((tier, slot) => new { index = slot, tier.Name, tier.Used }),
                defaultTier = settings.EffectiveDefaultQualityTier,
                lodPresets = settings.EffectiveLodPresets
            };
        });

    private static IReadOnlyList<double> ParseBands(string? text)
    {
        var parts = (text ?? "").Split([',', ' ', ';'], StringSplitOptions.RemoveEmptyEntries);
        var list = parts.Select(part => double.TryParse(part, System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out var distance)
            ? distance : throw new ArgumentException($"'{part}' is not a distance in metres.")).ToArray();
        QualityLevels.ValidateBands(list);
        return list;
    }

    private static TierMembership ParseMembership(string? text) => text?.Trim() switch
    {
        "all" => TierMembership.Always,
        "never" or "" or null => TierMembership.Never,
        var list => new TierMembership(false, list.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
            .Select(part => int.TryParse(part, out var band) && band is >= 0 and < QualityLevels.MaximumBands ? band
                : throw new ArgumentException($"'{part}' is not a band index.")).ToArray())
    };

    private static object Describe(GraphWorkspaceViewModel graph)
    {
        var root = graph.Document.CreateSnapshot();
        return new
        {
            tiers = QualityLevels.Tiers.Select((tier, index) => new { index, tier.Name, tier.Used }),
            notes = graph.QualityLodNotes(),
            scopes = graph.DrawOrderScopes().Select(scope =>
            {
                var levels = DrawLevelsEdits.Levels(root, scope.GroupId);
                return new
                {
                    scopeId = scope.GroupId,
                    name = scope.Name,
                    hysteresis = levels.Hysteresis,
                    tiers = levels.Tiers.Select((tier, index) => new { tier = index, presetId = tier.Preset, bands = tier.Bands }),
                    renderers = scope.Entries.Select(entry => new
                    {
                        rendererId = entry.Renderer.Id,
                        renderer = entry.Renderer.Name,
                        owner = entry.Owner?.Name,
                        membership = DrawLevels.Membership(entry.Renderer).Select(item => item.All ? (object)"all" : item.IsNever ? "never" : item.Bands)
                    })
                };
            })
        };
    }

    private static async Task<string> Execute(Func<object> action) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            try { return JsonSerializer.Serialize(action(), JsonOptions); }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException)
            { throw new McpException(ex.Message); }
        });
}
