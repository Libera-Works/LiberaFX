using System.Text.Json;

namespace LiberaFx.Services.Extensions;

public sealed record OperatorSkillInstallResult(string SkillPath, string? BackupPath, bool Changed);

/// <summary>#600: the operator skill is a folder: SKILL.md, which an AI client always reads, and references/*.md, which it reads
/// when a task needs them. It is installed, compared, backed up and replaced as a whole.</summary>
public static class OperatorSkillPackage
{
    public const string SkillName = "liberafx-operator";
    /// <summary>Names the files that we installed, so that an update can take away the ones that a newer skill no longer has.</summary>
    public const string InstalledListName = ".installed-files.json";
    private const string SkillFile = "SKILL.md";
    public static string BundledSkillDirectory => Path.Combine(AppContext.BaseDirectory, "Skills", SkillName);
    public static string BundledSkillPath => Path.Combine(BundledSkillDirectory, SkillFile);

    public static async Task<OperatorSkillInstallResult> InstallAsync(string skillsDirectory, bool replace = false)
    {
        if (string.IsNullOrWhiteSpace(skillsDirectory) || !Path.IsPathFullyQualified(skillsDirectory))
            throw new ArgumentException("Enter an absolute skills directory.");
        return await InstallAsync(BundledSkillDirectory, Path.Combine(Path.GetFullPath(skillsDirectory), SkillName), replace).ConfigureAwait(false);
    }

    /// <summary>The names of the files of the skill in a folder, with '/': SKILL.md last, so that its table never names a file that is
    /// not there yet.</summary>
    internal static string[] Files(string directory) =>
        [.. Directory.EnumerateFiles(directory, "*.md", SearchOption.AllDirectories)
            .Select(path => Path.GetRelativePath(directory, path).Replace('\\', '/'))
            .OrderBy(name => name == SkillFile).ThenBy(name => name, StringComparer.Ordinal)];

    internal static async Task<OperatorSkillInstallResult> InstallAsync(string source, string directory, bool replace)
    {
        var skill = Path.Combine(directory, SkillFile);
        var names = Files(source);
        var contents = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (var name in names) contents[name] = await File.ReadAllBytesAsync(Path.Combine(source, name)).ConfigureAwait(false);

        var installed = InstalledFiles(directory);
        // Only what we once installed ourselves goes away; any other file in the folder is the user's.
        var gone = installed.Where(name => !contents.ContainsKey(name) && File.Exists(Path.Combine(directory, name))).ToArray();
        var write = new List<string>();
        var different = new List<string>();
        foreach (var name in names)
        {
            var path = Path.Combine(directory, name);
            if (!File.Exists(path)) write.Add(name);
            else if (!(await File.ReadAllBytesAsync(path).ConfigureAwait(false)).AsSpan().SequenceEqual(contents[name]))
            {
                write.Add(name);
                different.Add(name);
            }
        }
        string[] old = [.. different, .. gone];
        if (old.Length > 0 && !replace)
            throw new IOException($"{old.Length} file(s) in {directory} differ from the skill of this editor ({string.Join(", ", old.Take(3))}" +
                $"{(old.Length > 3 ? ", ..." : "")}). Enable replacement to update them with a backup.");
        if (write.Count == 0 && old.Length == 0)
        {
            if (!installed.ToHashSet(StringComparer.OrdinalIgnoreCase).SetEquals(names)) WriteInstalledFiles(directory, names); // copied by hand
            return new(skill, null, false);
        }

        Directory.CreateDirectory(directory);
        var id = $"{DateTime.UtcNow:yyyyMMddTHHmmss}-{Guid.NewGuid():N}";
        var temporary = Path.Combine(directory, $".skill-{id}.tmp");
        var backup = old.Length > 0 ? Path.Combine(directory, $"backup-{id}") : null;
        var saved = new List<string>();
        var placed = new List<string>();
        try
        {
            foreach (var name in write) await WriteAsync(Path.Combine(temporary, name), contents[name]).ConfigureAwait(false);
            try
            {
                foreach (var name in old)
                {
                    // Another ending: a client that searches folders for skills must not find the old one.
                    Move(Path.Combine(directory, name), Path.Combine(backup!, name + ".backup"));
                    saved.Add(name);
                }
                foreach (var name in write)
                {
                    Move(Path.Combine(temporary, name), Path.Combine(directory, name));
                    placed.Add(name);
                }
                WriteInstalledFiles(directory, names);
            }
            catch
            {
                // All or nothing: half of a new skill beside half of an old one would mislead the client.
                foreach (var name in placed) File.Delete(Path.Combine(directory, name));
                foreach (var name in saved) File.Move(Path.Combine(backup!, name + ".backup"), Path.Combine(directory, name));
                if (backup is not null && Directory.Exists(backup)) Directory.Delete(backup, recursive: true);
                throw;
            }
        }
        finally
        {
            if (Directory.Exists(temporary)) Directory.Delete(temporary, recursive: true);
        }
        return new(skill, backup, true);
    }

    private static async Task WriteAsync(string path, byte[] bytes)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        await File.WriteAllBytesAsync(path, bytes).ConfigureAwait(false);
    }

    private static void Move(string from, string to)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(to)!);
        File.Move(from, to);
    }

    private static void WriteInstalledFiles(string directory, string[] names) =>
        File.WriteAllText(Path.Combine(directory, InstalledListName), JsonSerializer.Serialize(names, new JsonSerializerOptions { WriteIndented = true }));

    // The list lies in the user's folder: it may be missing (an installation from before #600 has none), broken, or name anything.
    private static string[] InstalledFiles(string directory)
    {
        var path = Path.Combine(directory, InstalledListName);
        if (!File.Exists(path)) return [];
        try
        {
            return [.. (JsonSerializer.Deserialize<string?[]>(File.ReadAllText(path)) ?? []).OfType<string>().Where(IsOurs)];
        }
        catch (JsonException)
        {
            return [];
        }
    }

    private static bool IsOurs(string name) => name == SkillFile ||
        name.EndsWith(".md", StringComparison.Ordinal) && !name.Contains('\\') && !name.Contains(':') && !Path.IsPathRooted(name) &&
        name.Split('/').All(part => part.Length > 0 && !part.StartsWith('.'));
}
