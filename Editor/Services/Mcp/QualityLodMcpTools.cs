using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #146/#185/#247 quality and LOD for AI clients (docs/design/quality-lod.md §5): read and edit the Quality and LOD page
// of the active effect (one table of rows, one set of LOD bands; one undo step per edit, like the screen) and the
// project's quality tier names and LOD presets.
[McpServerToolType]
public sealed class QualityLodMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_quality_lod", Destructive = false, OpenWorld = false)]
    [Description("Read or edit the active effect's quality and LOD: which draws, particles and Spawnable Groups play at each quality tier (0..4) and camera distance. action: read (default), hysteresis (value), transition (value), preset (tier, presetId), bands (tier, bands \"20, 60\"), membership (nodeId, tier, \"all\", \"never\" or \"0,1\"), whenOff (nodeId, \"stop\" or \"hide\"), featureLevel (nodeId, featureLevel 1..3, membership \"on\" or \"off\"), budget (group, priority, whenOver). Returns the whole table with notes. Read the help before the first edit: parent rule, what stops a simulation, fading, budgets.")]
    [McpToolHelp("Read or edit the active effect's quality and LOD (Draw Order card › Quality and LOD). The game passes the quality tier (0 Low, 1 Medium, 2 High, 3 Ultra, 4 Cinematic; the project may rename them); each camera picks its own LOD from its distance (to the effect's owner for root rows, to each Spawnable instance's Instance Matrix position for rows inside a Spawnable Group; an unconnected Instance Matrix pin is the world origin). Drawing only, except rows set to Stop (whenOff): a Spawnable Group or CPU / GPU Particle row with whenOff 'stop' also stops its simulation at the quality tiers it is off at (its particles and instances end, spawns are dropped, it starts empty when on again); LOD distances never stop a simulation, and Hide (the default) only stops drawing. One table for the whole effect: rows are draws (CPU Particle, GPU Particle, Direct Draw) with their renderer cards, and Spawnable Groups with the rows they hold. Each row has per tier a membership: all (every distance), LOD indices it draws in, or never. A row draws only where every row above it draws (the parent rule): a row whose parent is off at a tier cannot be edited there. The effect has one set of LOD bands per tier (increasing distances in metres; LOD i = nearer than bands[i]; farther than the last, only rows with 'all' draw) from a project preset (presetId) or custom, and one hysteresis (0..0.5, a fraction of the border distance) and one transition (0..10 seconds; unset = the project's value from libera_quality_settings, 0.5 by default: when a camera crosses a border, draws that turn off or on there keep drawing that long so a Procedural Material with the LOD Fade operation, or an engine material that uses the LIBERA LOD Fade helper, can fade them; draws without LOD Fade switch at once; 0 = always at once); each Spawnable Group instance measures from its own position. A tier without bands (the default) draws its rows at every distance. An Effect node row plays its own effect's LOD (all or never only) and its inner rows are read-only. action: read (default), hysteresis (value), transition (value in seconds; negative = use the project's value), preset (tier, presetId; empty presetId = custom, keeping the distances), bands (tier, bands as \"20, 60\"; rows keep their distances, a removed distance drops out, no bands left = every distance), membership (nodeId, tier, membership \"all\", \"never\" or LOD indices \"0,1\"), whenOff (nodeId of a Spawnable Group or CPU / GPU Particle row, membership \"stop\" or \"hide\"), featureLevel (nodeId, featureLevel 1..3, membership \"on\" or \"off\"), budget (group, priority, whenOver). Feature Levels group renderers by how much they can do: 1 minimal, 2 reduced, 3 full (the project's target renderers say which has which). A row that is off at a level is not drawn, and nothing is prepared for it, in the renderers of that level; whenOff holds there too, and so does the parent rule. Such a row no longer counts as not drawn for them. Use it for what a renderer cannot draw, never a tier. Budget (#233) is opt-in: by default every limit is unlimited and nothing is ranked, hidden or stopped (classic behaviour). With limits set, the game's shared effect world counts live instances, CPU particles and GPU slots against limits of the platform profile (.lfxprofile budgetEffects / maxCpuParticles / maxGpuParticles, and per project budget group [budget.<Group>]; each a number or 'unlimited', unset = unlimited); while over, the least significant instances (lower priority, then farther from the nearest camera, then younger, then a stable id: deterministic) are reduced by their whenOver: hide (simulate, draw nothing), stop (like a Stop row: particles and spawns end, comes back empty) or never (always kept, still counted). A reduced instance comes back when it fits under 90% and was reduced at least 0.5 s. group is a project budget group (libera_quality_settings) or empty; priority -1000000..1000000 (higher is kept), the game may override it per instance. Presets are baked when the effect compiles. Returns the tiers, the bands, the budget, the rows (nodeId, kind, membership, whenOff on rows that simulate, children) and notes a compile would print.")]
    public static Task<string> QualityLod(ActiveGraphProvider graphs,
        [Description("read, hysteresis, transition, preset, bands, membership, whenOff, featureLevel or budget.")] string action = "read",
        [Description("Quality tier 0..4 (preset, bands, membership).")] int tier = 2,
        [Description("Hysteresis 0..0.5 (hysteresis), or the transition in seconds 0..10 (transition).")] double value = 0.1,
        [Description("A project LOD preset id (preset); empty for custom bands.")] string? presetId = null,
        [Description("Band distances in metres, comma-separated (bands).")] string? bands = null,
        [Description("Row node GUID (membership): a renderer card, a draw or a Spawnable Group, nodeId from read.")] string? nodeId = null,
        [Description("all, never, or LOD indices such as \"0,1\" (membership); stop or hide (whenOff); on or off (featureLevel).")] string? membership = null,
        [Description("Feature Level 1..3 (featureLevel).")] int featureLevel = 0,
        [Description("Budget group name (budget); empty = none; omit to keep.")] string? group = null,
        [Description("Budget priority -1000000..1000000, higher is kept (budget); omit to keep.")] int? priority = null,
        [Description("hide, stop or never (budget); omit to keep.")] string? whenOver = null) =>
        Execute(() =>
        {
            var graph = graphs.Graph;
            var root = graph.Document.CreateSnapshot();
            switch (action)
            {
                case "read": break;
                case "hysteresis":
                    DrawLevelsEdits.SetHysteresis(root, value);
                    graph.SetLodHysteresis(value);
                    break;
                case "transition":
                    double? seconds = value < 0 ? null : value; // negative = use the project's value
                    DrawLevelsEdits.SetTransition(root, seconds);
                    graph.SetLodTransition(seconds);
                    break;
                case "preset":
                    Guid? preset = presetId is null or "" ? null : Guid.TryParse(presetId, out var id) ? id : throw new ArgumentException("presetId must be a GUID.");
                    DrawLevelsEdits.SetPreset(root, tier, preset, QualityLevels.Presets);
                    graph.SetLodPreset(tier, preset);
                    break;
                case "bands":
                    var list = ParseBands(bands);
                    DrawLevelsEdits.SetBands(root, tier, list);
                    graph.SetLodBands(tier, list);
                    break;
                case "membership":
                    var node = Guid.TryParse(nodeId, out var nodeGuid) ? nodeGuid : throw new ArgumentException("nodeId must be a GUID.");
                    var next = ParseMembership(membership);
                    DrawLevelsEdits.SetMembership(root, node, tier, next);
                    graph.SetDrawLevel(node, tier, next);
                    break;
                case "whenOff":
                    var row = Guid.TryParse(nodeId, out var rowGuid) ? rowGuid : throw new ArgumentException("nodeId must be a GUID.");
                    var stop = membership?.Trim() switch
                    {
                        "stop" => true,
                        "hide" => false,
                        _ => throw new ArgumentException("whenOff takes membership \"stop\" or \"hide\".")
                    };
                    DrawLevelsEdits.SetStop(root, row, stop);
                    graph.SetQualityStop(row, stop);
                    break;
                case "featureLevel":
                    var limited = Guid.TryParse(nodeId, out var limitedGuid) ? limitedGuid : throw new ArgumentException("nodeId must be a GUID.");
                    if (!LiberaFeatureLevels.IsValid(featureLevel)) throw new ArgumentException("featureLevel is 1 (minimal), 2 (reduced) or 3 (full).");
                    var on = membership?.Trim() switch
                    {
                        "on" => true,
                        "off" => false,
                        _ => throw new ArgumentException("featureLevel takes membership \"on\" or \"off\".")
                    };
                    DrawLevelsEdits.SetFeatureLevelOn(root, limited, featureLevel, on);
                    graph.SetFeatureLevelOn(limited, featureLevel, on);
                    break;
                case "budget":
                    var current = DrawLevelsEdits.Budget(root);
                    var budget = current with
                    {
                        Group = group is null ? current.Group : group.Trim(),
                        Priority = priority ?? current.Priority,
                        WhenOver = whenOver?.Trim() ?? current.WhenOver
                    };
                    if (budget.Group is { Length: > 0 } name && !QualityLevels.BudgetGroups.Contains(name))
                        throw new ArgumentException($"'{name}' is not a budget group of the project (libera_quality_settings action budgetGroups).");
                    DrawLevelsEdits.SetBudget(root, budget);
                    graph.SetEffectBudget(budget);
                    break;
                default: throw new ArgumentException("action is read, hysteresis, transition, preset, bands, membership, whenOff, featureLevel or budget.");
            }
            return Describe(graph);
        });

    [McpServerTool(Name = "libera_quality_settings", Destructive = false, OpenWorld = false)]
    [Description("Read or edit the active project's quality tiers, LOD presets and budget groups. action: read (default), tier (index, name, used), default (index), transition (seconds), preset (id to replace or omit to add, name, bands \"20, 60\"), removePreset (id), budgetGroups (names, comma-separated: the whole list). In the help: how effects follow a preset, and where the limits of a budget are.")]
    [McpToolHelp("Read or edit the active project's quality tiers and LOD presets, saved in its Project settings file (project.lfxsettings, libera_project_settings_file). Five fixed tier slots (0..4): each has a name and whether the project uses it; defaultTier is the tier used when the game passes none. LOD presets are named band lists (increasing metres) that effects reference by id; an effect picks up a changed preset on its next compile. lodTransition is the LOD transition window in seconds (0..10, default 0.5) every effect uses unless it sets its own (libera_quality_lod transition). action: read (default), tier (index, name, used), default (index), transition (seconds), preset (id to replace or omit to add, name, bands as \"20, 60\"), removePreset (id), budgetGroups (names, comma-separated: the whole list). Effects keep a copy of a removed preset's bands and say so when they compile. Budget groups (#233) are names effects pick (libera_quality_lod action budget); their limits are per platform and tier in the .lfxprofile ([budget.<Group>] / [tier.<Tier>.budget.<Group>] with effects, cpuParticles, gpuParticles, each a number or 'unlimited'; a group without numbers is unlimited). Budgets are opt-in: without numbers nothing is limited.")]
    public static Task<string> QualitySettings(MainViewModel documents,
        [Description("read, tier, default, transition, preset, removePreset or budgetGroups.")] string action = "read",
        [Description("Tier slot 0..4 (tier, default).")] int index = 2,
        [Description("Tier or preset name.")] string? name = null,
        [Description("Whether the project uses the tier (tier).")] bool used = true,
        [Description("Preset id (preset to replace, removePreset).")] string? id = null,
        [Description("Preset band distances in metres, comma-separated (preset).")] string? bands = null,
        [Description("The project's LOD transition window in seconds 0..10 (transition); omit or negative for the default 0.5.")] double? seconds = null,
        [Description("Budget group names, comma-separated, the whole list (budgetGroups).")] string? names = null) =>
        Execute(() =>
        {
            var profiles = documents.TeamProfiles;
            var settings = profiles.Active.Settings;
            var tiers = settings.EffectiveQualityTiers.ToList();
            var defaultTier = settings.EffectiveDefaultQualityTier;
            var presets = settings.EffectiveLodPresets.ToList();
            var transition = settings.LodTransition;
            if (action == "budgetGroups")
            {
                var list = (names ?? "").Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
                if (!profiles.SaveBudgetGroups(profiles.Active.Id, list)) throw new InvalidOperationException(profiles.Status);
                settings = profiles.Active.Settings;
            }
            else if (action != "read")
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
                    case "transition":
                        transition = seconds is null or < 0 ? null : seconds; // #249; negative or omitted = 0.5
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
                    default: throw new ArgumentException("action is read, tier, default, transition, preset, removePreset or budgetGroups.");
                }
                if (!profiles.SaveQualityLevels(profiles.Active.Id, tiers, defaultTier, presets, transition)) throw new InvalidOperationException(profiles.Status);
                settings = profiles.Active.Settings;
            }
            return new
            {
                tiers = settings.EffectiveQualityTiers.Select((tier, slot) => new { index = slot, tier.Name, tier.Used }),
                defaultTier = settings.EffectiveDefaultQualityTier,
                lodPresets = settings.EffectiveLodPresets,
                lodTransition = settings.EffectiveLodTransition,
                budgetGroups = settings.EffectiveBudgetGroups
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
        var levels = graph.QualityLodLevels();
        object Row(DrawLevelsRow row) => new
        {
            nodeId = row.Node.Id,
            name = row.Node.Name,
            kind = row.Kind switch { DrawLevelsRowKind.Group => row.OwnBands ? "effect" : "spawnableGroup", DrawLevelsRowKind.Draw => "draw", DrawLevelsRowKind.Screen => "screen", DrawLevelsRowKind.Fluid => "fluid", _ => "card" },
            readOnly = row.ReadOnly ? true : (bool?)null,
            membership = row.Membership.Select(item => item.All ? (object)"all" : item.IsNever ? "never" : item.Bands),
            whenOff = DrawLevels.CanStop(row.Node) ? (DrawLevels.Stops(row.Node) ? "stop" : "hide") : null,
            offAtFeatureLevels = row.OffAt == 0 ? null : DrawLevels.LevelsOf(row.OffAt),
            children = row.Children.Count == 0 ? null : row.Children.Select(Row).ToArray()
        };
        var rows = graph.QualityLodRows();
        return new
        {
            tiers = QualityLevels.Tiers.Select((tier, index) => new { index, tier.Name, tier.Used }),
            featureLevels = graph.FeatureLevelColumns(rows).Select(column => new { level = column.Level, renderers = column.Renderers.Select(renderer => renderer.Id) }),
            hysteresis = levels.Hysteresis,
            transition = levels.Transition,
            budget = levels.Budget ?? EffectBudget.Default,
            bands = levels.Tiers.Select((tier, index) => new { tier = index, presetId = tier.Preset, bands = tier.Bands }),
            notes = graph.QualityLodNotes(),
            rows = rows.Select(Row).ToArray()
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
