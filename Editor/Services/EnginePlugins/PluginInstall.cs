using System.Security.Cryptography;
using System.Text.Json;

namespace LiberaFx.Services.EnginePlugins;

/// <summary>#365: what installing would do. Each list has paths in the folder of the plugin.</summary>
/// <param name="Installed">Something is there already.</param>
/// <param name="Version">The release that is there; empty when it does not say.</param>
/// <param name="Link">Where the folder points when it is a link to a checkout.</param>
/// <param name="Yours">What an installation would overwrite or take away although the user may have changed or made it: it did not come from
/// an installation, or it is not any more as that wrote it.</param>
public sealed record PluginPlan(bool Installed, string Version, string? Link, IReadOnlyList<string> New, IReadOnlyList<string> Replaced, IReadOnlyList<string> Removed, IReadOnlyList<string> Yours)
{
    public bool IsUpToDate => Installed && New.Count + Replaced.Count + Removed.Count + Yours.Count == 0;
    internal bool IsSame(PluginPlan other) => Installed == other.Installed && Link == other.Link &&
        New.SequenceEqual(other.New) && Replaced.SequenceEqual(other.Replaced) && Removed.SequenceEqual(other.Removed) && Yours.SequenceEqual(other.Yours);
}

/// <summary>
/// #365: puts a plugin into a project of an engine, the same way for the three. It keeps a manifest of what it wrote, in the form of
/// Plugins/Unreal/Install-LiberaRuntimeForUnreal.py, so the two can follow each other.
/// </summary>
public static class PluginInstall
{
    internal static StringComparer Names { get; } = OperatingSystem.IsLinux() ? StringComparer.Ordinal : StringComparer.OrdinalIgnoreCase;
    private const string CoreMarker = ".libera-core-source-path"; // the build of the Unreal plugin finds Core with it

    private sealed record Recorded(string Path, string Hash);
    private sealed record Record(int Version, string Plugin, IReadOnlyList<Recorded> Files);

    internal static string Hash(Stream stream) => Convert.ToHexString(SHA256.HashData(stream));
    private static string Hash(string file) { using var stream = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete); return Hash(stream); }

    /// <summary>A path that stays in the folder of the plugin, with forward slashes.</summary>
    internal static string Checked(string name)
    {
        name = name.Replace('\\', '/');
        if (name.Length == 0 || name.Contains(':') || name.Split('/').Any(part => part is "" or "." or "..")) throw new PluginProblem("BadPath", name);
        return name;
    }

    /// <summary>What there is, without the files of a new one: the version, and what the user changed.</summary>
    public static PluginPlan Look(EngineProject project) => Plan(project, null);

    /// <summary>What installing <paramref name="files"/> would do now. It writes nothing.</summary>
    public static PluginPlan Plan(EngineProject project, PluginFiles? files)
    {
        var target = project.Target;
        if (LinkOf(target) is { } link) return new(true, "", link, [], [], [], []);
        RefuseLinks(target, project.Folder);
        var coming = files?.Hashes ?? new Dictionary<string, string>();
        var there = Directory.Exists(target) && Directory.EnumerateFileSystemEntries(target).Any();
        if (!there) return new(false, "", null, Sorted(coming.Keys), [], [], []);
        var recorded = ReadRecord(project);
        var found = new Dictionary<string, string>(Names);
        foreach (var file in FilesBelow(target)) found[Path.GetRelativePath(target, file).Replace('\\', '/')] = file;
        found.Remove(PluginFiles.Manifest);
        List<string> added = [], replaced = [], removed = [], yours = [];
        foreach (var (name, hash) in coming)
        {
            if (!found.TryGetValue(name, out var file)) { added.Add(name); continue; }
            var now = Hash(file);
            if (now != hash) (recorded is not null && recorded.TryGetValue(name, out var was) && was == now ? replaced : yours).Add(name);
        }
        foreach (var (name, file) in found)
        {
            if (coming.ContainsKey(name)) continue;
            if (recorded is null) { if (files is not null && !IsMadeByEngine(project.Engine, name)) yours.Add(name); } // from an older version, or the user's
            else if (recorded.TryGetValue(name, out var was))
            {
                if (Hash(file) != was) yours.Add(name);
                else if (files is not null) removed.Add(name);
            }
        }
        return new(true, VersionIn(target), null, Sorted(added), Sorted(replaced), Sorted(removed), Sorted(yours));
    }

    /// <summary>Does what <paramref name="plan"/> says, and nothing else: when the folder has changed since, it stops before the first file.</summary>
    /// <param name="replaceYours">The user agreed that the files of <see cref="PluginPlan.Yours"/> are replaced. They go to the folder that is returned.</param>
    public static string? Install(EngineProject project, PluginFiles files, PluginPlan plan, bool replaceYours)
    {
        if (project.IsOpen()) throw new PluginProblem("IsOpen", project.Name, project.Engine);
        if (plan.Link is not null) throw new PluginProblem("IsLink", project.Target, plan.Link);
        if (plan.Yours.Count > 0 && !replaceYours) throw new PluginProblem("HasYours", plan.Yours.Count);
        var target = project.Target;
        // The same disk as the plugin, and a name that the three engines do not look into.
        var stage = Path.Combine(project.Folder, ".libera-stage-" + Guid.NewGuid().ToString("N"));
        string? backup = null;
        try
        {
            string[] writes = [.. plan.New, .. plan.Replaced, .. plan.Yours.Where(files.Hashes.ContainsKey)];
            foreach (var name in writes)
            {
                var file = Path.Combine(stage, name);
                Directory.CreateDirectory(Path.GetDirectoryName(file)!);
                using (var to = new FileStream(file, FileMode.CreateNew)) using (var from = files.Open(name)) from.CopyTo(to);
                if (Hash(file) != files.Hashes[name]) throw new PluginProblem("SourceChanged", name);
            }
            if (!Plan(project, files).IsSame(plan)) throw new PluginProblem("Changed", target);
            if (plan.Yours.Count > 0)
            {
                backup = Backup(project);
                foreach (var name in plan.Yours) Move(Path.Combine(target, name), Path.Combine(backup, name));
            }
            foreach (var name in writes) Move(Path.Combine(stage, name), Path.Combine(target, name));
            foreach (var name in plan.Removed) File.Delete(Path.Combine(target, name));
            foreach (var folder in plan.Removed.Concat(plan.Yours).Select(Path.GetDirectoryName).Distinct()) RemoveEmpty(Path.Combine(target, folder!), target);
            WholeFile.WriteJson(Path.Combine(target, PluginFiles.Manifest), new Record(1, project.Plugin,
                [.. files.Hashes.OrderBy(file => file.Key, StringComparer.Ordinal).Select(file => new Recorded(file.Key.Replace('/', Path.DirectorySeparatorChar), file.Value))]), new JsonSerializerOptions { WriteIndented = true });
            return backup;
        }
        finally { if (Directory.Exists(stage)) Directory.Delete(stage, true); }
    }

    /// <summary>For an editor that was built from source: the plugin folder becomes a link to the checkout. What was there goes to the folder that is returned.</summary>
    public static string? LinkTo(EngineProject project, string checkout)
    {
        if (project.IsOpen()) throw new PluginProblem("IsOpen", project.Name, project.Engine);
        var (target, source) = (project.Target, Path.Combine(checkout, "Plugins", "Unreal", project.Plugin));
        if (LinkOf(target) is { } link)
        {
            if (!IsLinkTo(link, checkout, project)) throw new PluginProblem("IsLink", target, link);
            return null;
        }
        RefuseLinks(target, project.Folder);
        var (marker, core) = (Path.Combine(source, CoreMarker), Path.Combine(checkout, "Core"));
        if (File.Exists(marker) && !Names.Equals(File.ReadAllText(marker).Trim(), core)) throw new PluginProblem("OtherCore", marker);
        string? backup = null;
        if (Directory.Exists(target)) Move(target, backup = Backup(project));
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.WriteAllText(marker, core);
            FolderLink.Create(target, source);
        }
        catch
        {
            if (backup is not null && !Directory.Exists(target)) Directory.Move(backup, target);
            throw;
        }
        return backup;
    }

    public static bool IsLinkTo(string link, string checkout, EngineProject project) =>
        Names.Equals(Path.TrimEndingDirectorySeparator(Path.GetFullPath(link)), Path.GetFullPath(Path.Combine(checkout, "Plugins", "Unreal", project.Plugin)));

    private static string Backup(EngineProject project)
    {
        var start = Path.Combine(project.Folder, ".libera-plugin-backup-" + DateTime.Now.ToString("yyyyMMdd-HHmmss", System.Globalization.CultureInfo.InvariantCulture));
        var folder = start;
        for (var count = 2; Path.Exists(folder); count++) folder = $"{start}-{count}";
        return folder;
    }

    private static void Move(string from, string to)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(to)!);
        if (Directory.Exists(from)) { Directory.Move(from, to); return; }
        if (File.Exists(to) && (File.GetAttributes(to) & FileAttributes.ReadOnly) != 0) File.SetAttributes(to, FileAttributes.Normal);
        File.Move(from, to, true);
    }

    private static void RemoveEmpty(string folder, string root)
    {
        while (folder.Length > root.Length && Directory.Exists(folder) && !Directory.EnumerateFileSystemEntries(folder).Any())
        {
            Directory.Delete(folder);
            folder = Path.GetDirectoryName(folder)!;
        }
    }

    // Made again by the engine for what it finds: nobody's work, and a scene may point to the numbers in it.
    private static bool IsMadeByEngine(PluginEngine engine, string name) => engine switch
    {
        PluginEngine.Unreal => name.StartsWith("Binaries/", StringComparison.OrdinalIgnoreCase) || name.StartsWith("Intermediate/", StringComparison.OrdinalIgnoreCase),
        PluginEngine.Unity => name.EndsWith(".meta", StringComparison.Ordinal),
        _ => name.EndsWith(".uid", StringComparison.Ordinal) || name.EndsWith(".import", StringComparison.Ordinal)
    };

    private static Dictionary<string, string>? ReadRecord(EngineProject project)
    {
        var file = Path.Combine(project.Target, PluginFiles.Manifest);
        if (!File.Exists(file)) return null;
        try
        {
            if (JsonSerializer.Deserialize<Record>(File.ReadAllText(file)) is not { Version: 1, Files: { } files } record || record.Plugin != project.Plugin) return null;
            var found = new Dictionary<string, string>(Names);
            foreach (var entry in files) found[Checked(entry.Path)] = entry.Hash;
            return found;
        }
        catch (Exception error) when (error is JsonException or NullReferenceException) { return null; } // nothing is known then, so everything counts as the user's
    }

    private static string VersionIn(string target)
    {
        try
        {
            var file = Path.Combine(target, PluginFiles.VersionFile);
            if (!File.Exists(file)) return "";
            using var json = JsonDocument.Parse(File.ReadAllText(file));
            return json.RootElement.TryGetProperty("buildVersion", out var version) ? version.GetString() ?? "" : "";
        }
        catch (Exception error) when (error is JsonException or InvalidOperationException) { return ""; }
    }

    private static IEnumerable<string> FilesBelow(string folder)
    {
        foreach (var entry in new DirectoryInfo(folder).EnumerateFileSystemInfos())
        {
            if (entry.LinkTarget is { } link) throw new PluginProblem("IsLink", entry.FullName, link);
            if (entry is DirectoryInfo) foreach (var file in FilesBelow(entry.FullName)) yield return file;
            else yield return entry.FullName;
        }
    }

    private static string? LinkOf(string folder) => new DirectoryInfo(folder).LinkTarget;

    // Nothing is written through a link: the other end may be somebody's checkout.
    private static void RefuseLinks(string target, string project)
    {
        for (var folder = Path.GetDirectoryName(target)!; folder.Length > project.Length; folder = Path.GetDirectoryName(folder)!)
            if (LinkOf(folder) is { } link) throw new PluginProblem("IsLink", folder, link);
    }

    private static string[] Sorted(IEnumerable<string> names) => [.. names.Order(StringComparer.Ordinal)];
}
