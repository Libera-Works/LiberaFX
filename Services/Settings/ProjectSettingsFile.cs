using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Settings;

/// <summary>
/// #216: the project-wide lists a team shares through its repository: the render target slots (#112,
/// post-process.md §1.3) and the shared Point Set names (#201, shared-point-sets.md §3). They live in
/// <see cref="FileName"/> in the team project's Group library directory, so everyone who opens that folder sees the
/// same lists and the file travels with the repository. A project without a Group library directory keeps the file
/// next to the editor's own settings (this machine only). Ids are path independent; nothing is read from the old
/// per-user team profile.
/// </summary>
public sealed record ProjectSettings(IReadOnlyList<RenderTargetSlot>? RenderTargetSlots = null,
    IReadOnlyList<SharedPointName>? SharedPointNames = null)
{
    public static readonly ProjectSettings Empty = new();
    /// <summary>null means the shipped default list (Distortion).</summary>
    public IReadOnlyList<RenderTargetSlot> EffectiveRenderTargetSlots => RenderTargetSlots ?? RenderTargets.DefaultSlots;
    public IReadOnlyList<SharedPointName> EffectiveSharedPointNames => SharedPointNames ?? [];
}

public static class ProjectSettingsFile
{
    public const string FileName = "project.lfxsettings";
    public const int Version = 1;
    private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web)
    {
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
        WriteIndented = true
    };

    /// <summary>The file of a project: in its Group library directory, else under <paramref name="localRoot"/>/projects/&lt;id&gt;.</summary>
    public static string PathOf(TeamProfile profile, string localRoot) =>
        profile.GroupDirectory is { Length: > 0 } directory
            ? Path.Combine(directory, FileName)
            : Path.Combine(localRoot, "projects", profile.Id.ToString("N"), FileName);

    /// <summary>Reads a project file; a missing file is the empty settings. Throws InvalidDataException on a bad file.</summary>
    public static ProjectSettings Load(string path)
    {
        if (!File.Exists(path)) return ProjectSettings.Empty;
        Stored? stored;
        try { stored = JsonSerializer.Deserialize<Stored>(File.ReadAllText(path), Options); }
        catch (JsonException ex) { throw new InvalidDataException($"{path}: {ex.Message}", ex); }
        if (stored is null || stored.Version != Version)
            throw new InvalidDataException($"{path}: not a version {Version} LIBERA FX project file.");
        if (stored.RenderTargetSlots is not null) RenderTargets.Validate(stored.RenderTargetSlots);
        if (stored.SharedPointNames is not null) Models.Graph.SharedPointNames.Validate(stored.SharedPointNames);
        return new ProjectSettings(stored.RenderTargetSlots?.AsReadOnly(), stored.SharedPointNames?.AsReadOnly());
    }

    /// <summary>Writes the whole file atomically (temporary file, then move), indented for readable diffs.</summary>
    public static void Save(string path, ProjectSettings settings)
    {
        if (settings.RenderTargetSlots is not null) RenderTargets.Validate(settings.RenderTargetSlots);
        if (settings.SharedPointNames is not null) Models.Graph.SharedPointNames.Validate(settings.SharedPointNames);
        var directory = Path.GetDirectoryName(Path.GetFullPath(path))!;
        Directory.CreateDirectory(directory);
        var temporary = Path.Combine(directory, $".libera-project-{Guid.NewGuid():N}.tmp");
        try
        {
            File.WriteAllText(temporary, JsonSerializer.Serialize(new Stored(Version, settings.RenderTargetSlots?.ToList(),
                settings.SharedPointNames?.ToList()), Options) + "\n");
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

    private sealed record Stored(int Version, List<RenderTargetSlot>? RenderTargetSlots, List<SharedPointName>? SharedPointNames);
}
