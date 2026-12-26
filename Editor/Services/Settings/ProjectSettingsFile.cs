using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Globals;

namespace LiberaFx.Services.Settings;

/// <summary>
/// #216: the project-wide lists a team shares: the render target slots (#112, post-process.md §1.3) and the shared
/// Point Set names (#201, shared-point-sets.md §3). They live in the project settings file whose full path the user
/// sets on the team project ("Project settings file", <see cref="TeamProfile.SettingsFile"/>): a team share, a
/// repository, anywhere; the tool only needs the path. Unset, one default file in the editor's local settings folder
/// is used (<see cref="DefaultFileName"/>), which nobody else sees until the user points at a shared path. Ids are path
/// independent; nothing is read from the old per-user team profile fields.
/// </summary>
public sealed record ProjectSettings(IReadOnlyList<RenderTargetSlot>? RenderTargetSlots = null,
    IReadOnlyList<SharedPointName>? SharedPointNames = null,
    // #146/#185: the five quality tier slots as the project names them (null = Low … Cinematic, all used), the default
    // tier (null = High) and the LOD band presets.
    IReadOnlyList<QualityTierSlot>? QualityTiers = null, int? DefaultQualityTier = null,
    IReadOnlyList<LodPreset>? LodPresets = null,
    // #249: the LOD transition window in seconds every effect uses unless it overrides it (null = 0.5).
    double? LodTransition = null,
    // #233: the budget group names effects pick (their limits are per platform and tier in the .lfxprofile).
    IReadOnlyList<string>? BudgetGroups = null,
    // #300: the parameters the project passes to its materials per particle (append-only, at most 32).
    IReadOnlyList<MaterialParameter>? MaterialParameters = null,
    // The project's one name in full names: <owner>.params/… (#300), <owner>.nodes.… (#294). See ProjectOwner.
    string? Owner = null,
    // #324: the node packs in the node folder that the project does not use; the editor and the command line follow the same list.
    IReadOnlyList<string>? NodePacksOff = null,
    // #290: the inputs and outputs all effects share, and the folders their generated files go to.
    IReadOnlyList<GlobalGameIoEntry>? GlobalGameIo = null, IReadOnlyList<GlobalGameIoOutput>? GlobalGameIoFiles = null,
    // #417: what a saved effect keeps of its undo history, for everyone in the project (null = each person decides).
    SavedUndoHistory? UndoHistory = null,
    // #391: the renderers the game can run with (null or empty = nothing is checked). See TargetRenderers.
    IReadOnlyList<TargetRenderer>? TargetRenderers = null,
    // #361: the formula of Sin, Pow and the like: "fast" (also null) or "exact". A node can say otherwise.
    string? MathPrecision = null)
{
    public static readonly ProjectSettings Empty = new();

    /// <summary>What the compiler and the cards read from now on. The editor and the command line call the same method, so an
    /// effect gives the same package in both: a new setting that changes one belongs here.</summary>
    public void MakeCurrent()
    {
        RenderTargets.Current = EffectiveRenderTargetSlots;
        Models.Graph.SharedPointNames.Current = EffectiveSharedPointNames;
        Models.Graph.GlobalGameIo.Current = EffectiveGlobalGameIo;
        MaterialParameterList.Current = EffectiveMaterialParameters;
        QualityLevels.Tiers = EffectiveQualityTiers;
        QualityLevels.CurrentDefaultTier = EffectiveDefaultQualityTier;
        QualityLevels.CurrentTransition = EffectiveLodTransition;
        QualityLevels.Presets = EffectiveLodPresets;
        QualityLevels.BudgetGroups = EffectiveBudgetGroups;
        Models.Graph.MathPrecision.Current = EffectiveMathPrecision;
        Models.Graph.TargetRenderers.Current = EffectiveTargetRenderers;
    }

    /// <summary>What a Project settings file that does not exist yet starts with.</summary>
    public static ProjectSettings NewProject => new(TargetRenderers: Models.Graph.TargetRenderers.NewProject);
    /// <summary>null means the shipped default list (Distortion).</summary>
    public IReadOnlyList<RenderTargetSlot> EffectiveRenderTargetSlots => RenderTargetSlots ?? RenderTargets.DefaultSlots;
    public IReadOnlyList<SharedPointName> EffectiveSharedPointNames => SharedPointNames ?? [];
    public IReadOnlyList<QualityTierSlot> EffectiveQualityTiers => QualityLevels.Effective(QualityTiers);
    public int EffectiveDefaultQualityTier => DefaultQualityTier ?? QualityLevels.DefaultTier;
    public IReadOnlyList<LodPreset> EffectiveLodPresets => LodPresets ?? [];
    public double EffectiveLodTransition => LodTransition ?? DrawLevels.DefaultTransition;
    public IReadOnlyList<string> EffectiveBudgetGroups => BudgetGroups ?? [];
    public IReadOnlyList<TargetRenderer> EffectiveTargetRenderers => TargetRenderers ?? [];
    public string EffectiveMathPrecision => MathPrecision ?? Models.Graph.MathPrecision.Fast;
    public IReadOnlyList<GlobalGameIoEntry> EffectiveGlobalGameIo => GlobalGameIo ?? [];
    /// <summary>The material parameters with the owner their full names start with.</summary>
    public MaterialParameterList EffectiveMaterialParameters => new(Owner ?? "", MaterialParameters ?? []);
    /// <summary>What uses the owner, so it stays: a feature that stores names starting with it adds its own here.</summary>
    public IReadOnlyList<string> OwnerUsers =>
        [.. (MaterialParameters ?? []).Select(EffectiveMaterialParameters.FullName)];

    internal void ValidateOwner()
    {
        if (Owner is not null) ProjectOwner.Validate(Owner);
        NodePackFile.ValidateOff(NodePacksOff);
        if (GlobalGameIo is not null) Models.Graph.GlobalGameIo.Validate(GlobalGameIo);
        Globals.GlobalGameIoFiles.ValidateOutputs(GlobalGameIoFiles);
        if (MaterialParameters is { Count: > 0 }) MaterialParameterList.Validate(EffectiveMaterialParameters);
    }
}

/// <summary>#417: "all", "last" with the number of entries, or "none".</summary>
public sealed record SavedUndoHistory(string Save, int? Entries = null)
{
    /// <summary>As <see cref="UndoHistoryPreferences.MaximumSavedEntries"/> has it.</summary>
    [JsonIgnore] public int MaximumSavedEntries => Save switch { "all" => 0, "none" => UndoHistoryPreferences.SaveNone, _ => Entries!.Value };

    public static SavedUndoHistory Of(int maximumSavedEntries) => maximumSavedEntries switch
    {
        0 => new("all"),
        UndoHistoryPreferences.SaveNone => new("none"),
        _ => new("last", maximumSavedEntries)
    };

    internal static void Validate(SavedUndoHistory? value)
    {
        if (value is null) return;
        if (value.Save is not ("all" or "last" or "none") || (value.Save == "last") != value.Entries is >= 1 and <= UndoHistoryPreferences.MostSavedEntries)
            throw new InvalidDataException("undoHistory: \"save\" is \"all\", \"none\", or \"last\" with \"entries\" from 1 to 1000000.");
    }
}

public static class ProjectSettingsFile
{
    /// <summary>The usual file name (the default file's, and what archives carry).</summary>
    public const string FileName = "project.lfxsettings";
    public const string DefaultFileName = FileName;
    public const int Version = 1;
    private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web)
    {
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
        WriteIndented = true
    };

#if !LIBERAFX_CONVERTER
    /// <summary>The file a project uses: its Project settings file, else the local default in <paramref name="localRoot"/>.</summary>
    public static string PathOf(TeamProfile profile, string localRoot) =>
        profile.SettingsFile is { Length: > 0 } path ? path : DefaultPath(localRoot);
#endif

    /// <summary>The one local default file (used while no Project settings file is set; not shared).</summary>
    public static string DefaultPath(string localRoot) => Path.Combine(localRoot, DefaultFileName);

    /// <summary>A Project settings file path: empty (the local default) or a full path to a file.</summary>
    public static bool IsValidPath(string? path) =>
        path is { Length: <= 4096 } && (path.Length == 0 ||
            Path.IsPathFullyQualified(path) && !Path.EndsInDirectorySeparator(path) && Path.GetFileName(path).Length > 0);

    /// <summary>Reads a project file; a missing file is the empty settings. Throws InvalidDataException on a bad file.</summary>
    public static ProjectSettings Load(string path)
    {
        if (!File.Exists(path)) return ProjectSettings.Empty;
        Stored? stored;
        try { stored = JsonSerializer.Deserialize<Stored>(File.ReadAllText(path), Options); }
        catch (JsonException ex) { throw new InvalidDataException($"{path}: {ex.Message}", ex); }
        if (stored is null || stored.Version != Version)
            throw new InvalidDataException($"{path}: not a version {Version} LIBERA FX project file.");
        if (stored.NodePacks is not null)
            throw new InvalidDataException($"{path}: 'nodePacks' is not a setting. Every pack in the node folder is used; name the ones that are switched off in \"nodePacksOff\": [\"studio.nodes.sky\"].");
        if (stored.RenderTargetSlots is not null) RenderTargets.Validate(stored.RenderTargetSlots);
        if (stored.SharedPointNames is not null) Models.Graph.SharedPointNames.Validate(stored.SharedPointNames);
        QualityLevels.ValidateTiers(stored.QualityTiers, stored.DefaultQualityTier);
        QualityLevels.ValidatePresets(stored.LodPresets);
        DrawLevels.ValidateTransition(stored.LodTransition);
        QualityLevels.ValidateBudgetGroups(stored.BudgetGroups);
        TargetRenderers.Validate(stored.TargetRenderers);
        MathPrecision.Validate(stored.MathPrecision);
        SavedUndoHistory.Validate(stored.UndoHistory);
        var settings = new ProjectSettings(stored.RenderTargetSlots?.AsReadOnly(), stored.SharedPointNames?.AsReadOnly(),
            stored.QualityTiers?.AsReadOnly(), stored.DefaultQualityTier, stored.LodPresets?.AsReadOnly(), stored.LodTransition,
            stored.BudgetGroups?.AsReadOnly(), stored.MaterialParameters?.AsReadOnly(), stored.Owner, stored.NodePacksOff?.AsReadOnly(),
            stored.GlobalGameIo?.AsReadOnly(), stored.GlobalGameIoFiles?.AsReadOnly(), stored.UndoHistory, stored.TargetRenderers?.AsReadOnly(), stored.MathPrecision);
        try { settings.ValidateOwner(); }
        catch (InvalidDataException ex) { throw new InvalidDataException($"{path}: {ex.Message}", ex); }
        return settings;
    }

    /// <summary>Writes the whole file atomically (temporary file, then move), indented for readable diffs.</summary>
    public static void Save(string path, ProjectSettings settings)
    {
        if (settings.RenderTargetSlots is not null) RenderTargets.Validate(settings.RenderTargetSlots);
        if (settings.SharedPointNames is not null) Models.Graph.SharedPointNames.Validate(settings.SharedPointNames);
        QualityLevels.ValidateTiers(settings.QualityTiers, settings.DefaultQualityTier);
        QualityLevels.ValidatePresets(settings.LodPresets);
        DrawLevels.ValidateTransition(settings.LodTransition);
        QualityLevels.ValidateBudgetGroups(settings.BudgetGroups);
        SavedUndoHistory.Validate(settings.UndoHistory);
        TargetRenderers.Validate(settings.TargetRenderers);
        MathPrecision.Validate(settings.MathPrecision);
        settings.ValidateOwner();
        if (settings.GlobalGameIo is not null) settings = settings with { GlobalGameIo = Models.Graph.GlobalGameIo.WithIds(settings.GlobalGameIo) };
        var directory = Path.GetDirectoryName(Path.GetFullPath(path))!;
        Directory.CreateDirectory(directory);
        var temporary = Path.Combine(directory, $".libera-project-{Guid.NewGuid():N}.tmp");
        try
        {
            File.WriteAllText(temporary, JsonSerializer.Serialize(new Stored(Version, settings.RenderTargetSlots?.ToList(),
                settings.SharedPointNames?.ToList(), settings.QualityTiers?.ToList(), settings.DefaultQualityTier,
                settings.LodPresets?.ToList(), settings.LodTransition, settings.BudgetGroups?.ToList(),
                settings.MaterialParameters?.ToList(), settings.Owner, settings.NodePacksOff is { Count: > 0 } off ? off.ToList() : null,
                settings.GlobalGameIo is { Count: > 0 } globals ? globals.ToList() : null,
                settings.GlobalGameIoFiles is { Count: > 0 } outputs ? outputs.ToList() : null, settings.UndoHistory,
                settings.TargetRenderers is { Count: > 0 } renderers ? renderers.ToList() : null, settings.MathPrecision), Options) + "\n");
            File.Move(temporary, path, true);
            temporary = null;
        }
        finally
        {
            if (temporary is not null)
            {
                try { File.Delete(temporary); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { } // best-effort cleanup; the write reports its own result
            }
        }
    }

    private sealed record Stored(int Version, List<RenderTargetSlot>? RenderTargetSlots, List<SharedPointName>? SharedPointNames,
        List<QualityTierSlot>? QualityTiers = null, int? DefaultQualityTier = null, List<LodPreset>? LodPresets = null,
        double? LodTransition = null,
        List<string>? BudgetGroups = null, List<MaterialParameter>? MaterialParameters = null, string? Owner = null,
        List<string>? NodePacksOff = null, List<GlobalGameIoEntry>? GlobalGameIo = null, List<GlobalGameIoOutput>? GlobalGameIoFiles = null,
        SavedUndoHistory? UndoHistory = null, List<TargetRenderer>? TargetRenderers = null, string? MathPrecision = null, JsonElement? NodePacks = null); // only to refuse it: never written
}
