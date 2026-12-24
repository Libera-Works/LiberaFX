using System.Text.Json;
using CommunityToolkit.Mvvm.ComponentModel;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Settings;

/// <summary>
/// A team project on this machine: its name, folders and Project settings file. The lists the team shares (render
/// target slots #112, shared Point Set names #201) are not stored here: they live in the project settings file at
/// <see cref="SettingsFile"/> (#216, <see cref="ProjectSettingsFile"/>; empty: the local default) and are read into
/// <see cref="Settings"/>.
/// </summary>
public sealed record TeamProfile(Guid Id, string Name, string GroupDirectory, string NodeDirectory = "", string SettingsFile = "")
{
    /// <summary>The project file's lists as last read (<see cref="TeamProfilesService.ReloadProjectSettings"/>).</summary>
    [System.Text.Json.Serialization.JsonIgnore] public ProjectSettings Settings { get; init; } = ProjectSettings.Empty;
    [System.Text.Json.Serialization.JsonIgnore] public IReadOnlyList<SharedPointName> EffectiveSharedPointNames => Settings.EffectiveSharedPointNames;
    [System.Text.Json.Serialization.JsonIgnore] public IReadOnlyList<RenderTargetSlot> EffectiveRenderTargetSlots => Settings.EffectiveRenderTargetSlots;
}

public sealed class TeamProfilesService : ObservableObject
{
    private readonly string _path;
    private readonly string _localRoot;
    private IReadOnlyList<TeamProfile> _profiles;
    private TeamProfile _active;
    private string? _statusKey;
    private object?[] _statusArgs = [];
    private bool _loadFailed;

    public IReadOnlyList<TeamProfile> Profiles => _profiles;
    public TeamProfile Active => _active;
    public string Status => _statusKey is null ? string.Empty : LocalizationService.Shared.Get(_statusKey, _statusArgs);
    public event EventHandler? Changed;

    public TeamProfilesService(string? path = null)
    {
        _path = path ?? Path.Combine(AppDataDirectory.Root, "LiberaFx", "team-profiles.json");
        _localRoot = Path.GetDirectoryName(Path.GetFullPath(_path))!;
        MessageLocalization.Observe(this, static service => service.OnPropertyChanged(nameof(Status)));
        var fallback = new TeamProfile(Guid.NewGuid(), LocalizationService.Shared.Get("Messages.DefaultProject"), string.Empty);
        fallback = WithSettings(fallback);
        _profiles = [fallback];
        _active = fallback;
        ApplyRenderTargets();
        try
        {
            if (!File.Exists(_path)) return;
            var file = JsonSerializer.Deserialize<ProfilesFile>(File.ReadAllText(_path));
            if (file is null || file.Version != 1 || file.Profiles is not { Count: > 0 } ||
                file.Profiles.Any(profile => !IsValid(profile)) ||
                file.Profiles.Select(profile => profile.Id).Distinct().Count() != file.Profiles.Count ||
                file.Profiles.Select(profile => profile.Name).Distinct(StringComparer.OrdinalIgnoreCase).Count() != file.Profiles.Count ||
                file.Profiles.FirstOrDefault(profile => profile.Id == file.ActiveId) is not { } active)
                throw new InvalidDataException("Invalid team profiles.");
            _profiles = file.Profiles.Select(WithSettings).ToArray();
            _active = _profiles.First(profile => profile.Id == active.Id);
            ApplyRenderTargets();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException or ArgumentException)
        {
            _loadFailed = true;
            SetStatus("Messages.LoadProfilesFailed", ex.Message);
        }
    }

    public bool Select(Guid id)
    {
        var selected = Profiles.FirstOrDefault(profile => profile.Id == id);
        if (selected is null) return false;
        if (selected.Id == Active.Id)
        {
            ReloadProjectSettings();
            return true;
        }
        selected = WithSettings(selected);
        return Commit(Profiles.Select(item => item.Id == id ? selected : item).ToArray(), selected, "Messages.ActiveProject", selected.Name);
    }

    public bool Save(Guid? id, string name, string directory, string? nodeDirectory = null)
    {
        name = (name ?? string.Empty).Trim();
        directory = (directory ?? string.Empty).Trim();
        nodeDirectory = (nodeDirectory ?? Profiles.FirstOrDefault(profile => profile.Id == id)?.NodeDirectory ?? string.Empty).Trim();
        if (name.Length is 0 or > 100 || directory.Length > 4096 ||
            (directory.Length != 0 && !Path.IsPathFullyQualified(directory)) ||
            !IsValidDirectory(nodeDirectory))
        {
            SetStatus("Messages.EnterProjectDetails");
            return false;
        }
        if (id is not null && Profiles.All(profile => profile.Id != id))
        {
            SetStatus("Messages.ProjectMissing");
            return false;
        }
        if (Profiles.Any(profile => profile.Id != id && string.Equals(profile.Name, name, StringComparison.OrdinalIgnoreCase)))
        {
            SetStatus("Messages.UniqueProjectNames");
            return false;
        }
        // The Project settings file stays (#216: SetProjectSettingsFile changes it).
        var settingsFile = Profiles.FirstOrDefault(item => item.Id == id)?.SettingsFile ?? string.Empty;
        var profile = WithSettings(new TeamProfile(id ?? Guid.NewGuid(), name, directory, nodeDirectory, settingsFile));
        var profiles = id is null
            ? Profiles.Append(profile).ToArray()
            : Profiles.Select(item => item.Id == id ? profile : item).ToArray();
        return Commit(profiles, profile, "Messages.TeamProjectSaved", profile.Name);
    }

    /// <summary>
    /// Replaces a project's render target slot list (at most 8 slots; see RenderTargets.Validate) in its project file
    /// (#216). The file is read again first, so a list another person committed is kept.
    /// </summary>
    public bool SaveRenderTargets(Guid id, IReadOnlyList<RenderTargetSlot> slots)
    {
        try { RenderTargets.Validate(slots); }
        catch (InvalidDataException ex)
        {
            SetStatus("Messages.RenderTargetsInvalid", ex.Message);
            return false;
        }
        return SaveProjectSettings(id, settings => settings with { RenderTargetSlots = slots.ToArray() }, "Messages.RenderTargetsSaved");
    }

    /// <summary>
    /// #201: replaces a project's shared name registry (SharedPointNames.Validate). Callers check readers before they
    /// remove a name (the MCP tool and the editor list them and need a confirmation).
    /// </summary>
    public bool SaveSharedPointNames(Guid id, IReadOnlyList<SharedPointName> names)
    {
        try { SharedPointNames.Validate(names); }
        catch (InvalidDataException ex)
        {
            SetStatus("Messages.SharedPointNamesInvalid", ex.Message);
            return false;
        }
        return SaveProjectSettings(id, settings => settings with { SharedPointNames = names.ToArray() }, "Messages.SharedPointNamesSaved");
    }

    /// <summary>#218: changes a project's shared names. The file is read again first, so what another person added meanwhile stays.</summary>
    public bool SaveSharedPointNames(Guid id, Func<IReadOnlyList<SharedPointName>, IReadOnlyList<SharedPointName>> change) =>
        SaveProjectSettings(id, settings => settings with { SharedPointNames = change(settings.EffectiveSharedPointNames).ToArray() }, "Messages.SharedPointNamesSaved");

    /// <summary>
    /// #300: saves a project's material parameters. The file is read again first: entries another person appended since stay,
    /// and a list that would renumber, rename or delete one is refused (MaterialParameterList.RequireAppendOnly).
    /// </summary>
    public bool SaveMaterialParameters(Guid id, MaterialParameterList list) => SaveProjectSettings(id, settings =>
    {
        MaterialParameterList.Validate(list);
        MaterialParameterList.RequireAppendOnly(settings.EffectiveMaterialParameters, list);
        return settings with { Owner = list.Owner, MaterialParameters = list.Parameters };
    }, "Messages.MaterialParametersSaved");

    /// <summary>
    /// #290: changes the project's globals and the folders of their generated files. The file is read again first, so what
    /// another person added meanwhile stays. New entries get their ids here, and the generated files follow.
    /// </summary>
    public bool SaveGlobalGameIo(Guid id, Func<ProjectSettings, ProjectSettings> change)
    {
        if (!SaveProjectSettings(id, settings =>
            {
                settings = change(settings);
                return settings with { GlobalGameIo = GlobalGameIo.WithIds(settings.EffectiveGlobalGameIo) };
            }, "Messages.GlobalGameIoSaved")) return false;
        var profile = Profiles.First(item => item.Id == id);
        try { Globals.GlobalGameIoFiles.WriteOutputs(profile.Settings, ProjectSettingsPath(profile)); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or ArgumentException or NotSupportedException)
        {
            // The list is saved; the files are what the status speaks of.
            SetStatus("Messages.GlobalGameIoFilesFailed", ex.Message);
        }
        return true;
    }

    /// <summary>Sets the project's owner name (<see cref="ProjectOwner"/>); refused while something uses the present one.</summary>
    public bool SaveOwner(Guid id, string owner) =>
        SaveProjectSettings(id, settings => settings with { Owner = owner }, "Messages.ProjectOwnerSaved");

    /// <summary>#324: uses a node pack of the project's node folder or not. The file is read again first, so another person's choice of other packs stays.</summary>
    public bool SaveNodePack(Guid id, string pack, bool used) => SaveProjectSettings(id, settings => settings with
    {
        NodePacksOff = [.. (settings.NodePacksOff ?? []).Where(item => item != pack).Concat(used ? [] : [pack]).Order(StringComparer.Ordinal)]
    }, used ? "Messages.NodePackOn" : "Messages.NodePackOff", pack);

    /// <summary>
    /// #146/#185: replaces a project's quality tier slots (names, used), default tier and LOD presets
    /// (QualityLevels.ValidateTiers / ValidatePresets). Effects referencing a preset pick up its bands on their next compile.
    /// </summary>
    public bool SaveQualityLevels(Guid id, IReadOnlyList<QualityTierSlot> tiers, int defaultTier, IReadOnlyList<LodPreset> presets,
        double? lodTransition)
    {
        try
        {
            QualityLevels.ValidateTiers(tiers, defaultTier);
            QualityLevels.ValidatePresets(presets);
            DrawLevels.ValidateTransition(lodTransition);
        }
        catch (InvalidDataException ex)
        {
            SetStatus("Messages.QualityLevelsInvalid", ex.Message);
            return false;
        }
        return SaveProjectSettings(id, settings => settings with
        {
            QualityTiers = tiers.ToArray(), DefaultQualityTier = defaultTier, LodPresets = presets.ToArray(),
            LodTransition = lodTransition
        }, "Messages.QualityLevelsSaved");
    }

    /// <summary>#233: replaces a project's budget group names (QualityLevels.ValidateBudgetGroups).</summary>
    public bool SaveBudgetGroups(Guid id, IReadOnlyList<string> groups)
    {
        try { QualityLevels.ValidateBudgetGroups(groups); }
        catch (InvalidDataException ex)
        {
            SetStatus("Messages.QualityLevelsInvalid", ex.Message);
            return false;
        }
        return SaveProjectSettings(id, settings => settings with { BudgetGroups = groups.ToArray() }, "Messages.QualityLevelsSaved");
    }

    /// <summary>#417: what saved effects of a project keep of their undo history; null leaves it to each person.</summary>
    public bool SaveUndoHistory(Guid id, SavedUndoHistory? choice) =>
        SaveProjectSettings(id, settings => settings with { UndoHistory = choice }, "Messages.ProjectHistorySaved");

    /// <summary>#361: the formula that Sin, Pow and the like use in a project's effects.</summary>
    public bool SaveMathPrecision(Guid id, string precision) =>
        SaveProjectSettings(id, settings => settings with { MathPrecision = precision }, "Messages.MathPrecisionSaved");

    /// <summary>#391: changes the renderers the project is made for. The file is read again first, so another person's choice of other renderers stays.</summary>
    public bool SaveTargetRenderers(Guid id, Func<IReadOnlyList<TargetRenderer>, IReadOnlyList<TargetRenderer>> change) => SaveProjectSettings(id, settings =>
    {
        var renderers = change(settings.EffectiveTargetRenderers);
        TargetRenderers.Validate(renderers);
        return settings with { TargetRenderers = TargetRenderers.Sorted(renderers) };
    }, "Messages.TargetRenderersSaved");

    /// <summary>The project settings file a profile reads (#216): its Project settings file, else the local default.</summary>
    public string ProjectSettingsPath(TeamProfile profile) => ProjectSettingsFile.PathOf(profile, _localRoot);

    /// <summary>The local default file, used while a project has no Project settings file (not shared).</summary>
    public string DefaultProjectSettingsPath => ProjectSettingsFile.DefaultPath(_localRoot);

    /// <summary>
    /// #216: points a project at its project settings file (a full path; empty for the local default) and reads the
    /// lists from it. A file that does not exist yet starts with the default lists and is written on the first save.
    /// </summary>
    public bool SetProjectSettingsFile(Guid id, string? path)
    {
        path = (path ?? string.Empty).Trim();
        if (!ProjectSettingsFile.IsValidPath(path))
        {
            SetStatus("Messages.ProjectSettingsPathInvalid");
            return false;
        }
        var existing = Profiles.FirstOrDefault(profile => profile.Id == id);
        if (existing is null)
        {
            SetStatus("Messages.ProjectMissing");
            return false;
        }
        var profile = WithSettings(existing with { SettingsFile = path });
        return Commit(Profiles.Select(item => item.Id == id ? profile : item).ToArray(), Active.Id == id ? profile : Active,
            "Messages.ProjectSettingsFileSet", ProjectSettingsPath(profile));
    }

    /// <summary>
    /// Reads the active project's file again (someone may have changed it through the repository). True when it read;
    /// a bad file keeps the previous lists and reports the error.
    /// </summary>
    public bool ReloadProjectSettings()
    {
        ProjectSettings settings;
        try { settings = Read(Active); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or ArgumentException)
        {
            SetStatus("Messages.LoadProjectSettingsFailed", ex.Message);
            return false;
        }
        if (settings == Active.Settings) return true;
        var profile = Active with { Settings = settings };
        _profiles = Profiles.Select(item => item.Id == profile.Id ? profile : item).ToArray();
        _active = profile;
        ApplyRenderTargets();
        OnPropertyChanged(nameof(Profiles));
        OnPropertyChanged(nameof(Active));
        Changed?.Invoke(this, EventArgs.Empty);
        return true;
    }

    private bool SaveProjectSettings(Guid id, Func<ProjectSettings, ProjectSettings> change, string statusKey, string? name = null)
    {
        var existing = Profiles.FirstOrDefault(profile => profile.Id == id);
        if (existing is null)
        {
            SetStatus("Messages.ProjectMissing");
            return false;
        }
        var path = ProjectSettingsPath(existing);
        ProjectSettings settings;
        try
        {
            var before = Read(existing);
            settings = change(before);
            ProjectOwner.RequireUnchanged(before.Owner, settings.Owner, OwnerUsers(existing, before));
            ProjectSettingsFile.Save(path, settings);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or ArgumentException or NotSupportedException)
        {
            SetStatus("Messages.SaveProjectSettingsFailed", ex.Message);
            return false;
        }
        // The profile is saved too, so a first-run project keeps its id (and with it a local project file's folder).
        var profile = existing with { Settings = settings };
        return Commit(Profiles.Select(item => item.Id == id ? profile : item).ToArray(), Active.Id == id ? profile : Active,
            statusKey, name ?? profile.Name);
    }

    /// <summary>What keeps the owner's name as it is: also the node packs and the renderers (#302) of the project, whose names start with it.</summary>
    public static IReadOnlyList<string> OwnerUsers(TeamProfile profile, ProjectSettings settings) =>
        [.. settings.OwnerUsers, .. settings.Owner is null || !Directory.Exists(profile.NodeDirectory) ? []
            : Converter.Gpu.ProjectNodePacks.Read([profile.NodeDirectory], settings.Owner).Select(item => item.Pack?.Id).OfType<string>()
                .Concat(ProjectRenderers.Names(profile.NodeDirectory, settings.Owner))];

    // #391: a project that names a file which does not exist yet is a new one. The local default file is not: without a
    // file it belongs to a user who never saved a project setting, and nothing may change for them.
    private ProjectSettings Read(TeamProfile profile)
    {
        var path = ProjectSettingsPath(profile);
        return profile.SettingsFile.Length > 0 && !File.Exists(path) ? ProjectSettings.NewProject : ProjectSettingsFile.Load(path);
    }

    // A bad project file leaves the defaults and reports it; the profile itself still loads.
    private TeamProfile WithSettings(TeamProfile profile)
    {
        try { return profile with { Settings = Read(profile) }; }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or ArgumentException)
        {
            SetStatus("Messages.LoadProjectSettingsFailed", ex.Message);
            return profile with { Settings = ProjectSettings.Empty };
        }
    }

    public bool Remove(Guid id)
    {
        if (Profiles.Count <= 1)
        {
            SetStatus("Messages.ProjectRequired");
            return false;
        }
        if (Profiles.All(profile => profile.Id != id)) return false;
        var profiles = Profiles.Where(profile => profile.Id != id).ToArray();
        var active = Active.Id == id ? profiles[0] : Active;
        return Commit(profiles, active, "Messages.ActiveProject", active.Name);
    }

    private bool Commit(IReadOnlyList<TeamProfile> profiles, TeamProfile active, string statusKey, params object?[] statusArgs)
    {
        if (_loadFailed)
        {
            SetStatus("Messages.ProfilesNeedRepair");
            return false;
        }
        string? temporary = null;
        try
        {
            var directory = Path.GetDirectoryName(Path.GetFullPath(_path))!;
            Directory.CreateDirectory(directory);
            temporary = Path.Combine(directory, $".team-profiles-{Guid.NewGuid():N}.tmp");
            File.WriteAllText(temporary, JsonSerializer.Serialize(new ProfilesFile(1, active.Id, profiles.ToList()),
                new JsonSerializerOptions { WriteIndented = true }));
            File.Move(temporary, _path, true);
            temporary = null;
            _profiles = Array.AsReadOnly(profiles.ToArray());
            _active = active;
            ApplyRenderTargets();
            OnPropertyChanged(nameof(Profiles));
            OnPropertyChanged(nameof(Active));
            SetStatus(statusKey, statusArgs);
            Changed?.Invoke(this, EventArgs.Empty);
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException)
        {
            SetStatus("Messages.SaveProfilesFailed", ex.Message);
            return false;
        }
        finally
        {
            if (temporary is not null)
            {
                try { File.Delete(temporary); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { } // best-effort cleanup of the temporary file; the write itself reports its result
            }
        }
    }

    // The compiler and the Target cards read the active project's slot list.
    private void ApplyRenderTargets()
    {
        RenderTargets.Current = Active.EffectiveRenderTargetSlots;
        SharedPointNames.Current = Active.EffectiveSharedPointNames;
        GlobalGameIo.Current = Active.Settings.EffectiveGlobalGameIo;
        MaterialParameterList.Current = Active.Settings.EffectiveMaterialParameters;
        QualityLevels.Tiers = Active.Settings.EffectiveQualityTiers;
        QualityLevels.CurrentDefaultTier = Active.Settings.EffectiveDefaultQualityTier;
        QualityLevels.CurrentTransition = Active.Settings.EffectiveLodTransition;
        QualityLevels.Presets = Active.Settings.EffectiveLodPresets;
        QualityLevels.BudgetGroups = Active.Settings.EffectiveBudgetGroups;
        Models.Commands.UndoHistoryPreferences.ProjectMaximumSavedEntries = Active.Settings.UndoHistory?.MaximumSavedEntries;
        MathPrecision.Current = Active.Settings.EffectiveMathPrecision;
        TargetRenderers.Current = Active.Settings.EffectiveTargetRenderers;
    }

    private void SetStatus(string key, params object?[] args)
    {
        _statusKey = key;
        _statusArgs = args;
        OnPropertyChanged(nameof(Status));
    }

    private static bool IsValid(TeamProfile? profile) =>
        profile is not null && profile.Id != Guid.Empty && !string.IsNullOrWhiteSpace(profile.Name) &&
        profile.Name.Length <= 100 && profile.GroupDirectory is { Length: <= 4096 } directory &&
        (directory.Length == 0 || Path.IsPathFullyQualified(directory)) && IsValidDirectory(profile.NodeDirectory) &&
        ProjectSettingsFile.IsValidPath(profile.SettingsFile ?? string.Empty);

    private static bool IsValidDirectory(string? directory) =>
        directory is { Length: <= 4096 } && (directory.Length == 0 || Path.IsPathFullyQualified(directory));

    private sealed record ProfilesFile(int Version, Guid ActiveId, List<TeamProfile>? Profiles);
}
