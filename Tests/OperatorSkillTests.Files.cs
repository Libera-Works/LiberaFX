using System.Reflection;
using System.Text.Json;
using System.Text.RegularExpressions;
using LiberaFx.Services.Extensions;
using LiberaFx.Services.Mcp;
using ModelContextProtocol.Server;

/// <summary>#600: the operator skill is SKILL.md, read for every task, and references/*.md, read when a task needs them.</summary>
internal static partial class OperatorSkillTests
{
    // Characters. An AI client pays for SKILL.md in every task, and for a reference each time it opens one.
    private const int LongestSkill = 12_000, LongestReference = 15_000;

    private static void VerifySkillFiles()
    {
        var root = OperatorSkillPackage.BundledSkillDirectory;
        var files = OperatorSkillPackage.Files(root).ToDictionary(name => name, name => File.ReadAllText(Path.Combine(root, name)).ReplaceLineEndings("\n"));
        var references = files.Keys.Where(name => name != "SKILL.md").ToArray();
        Require(references.Length > 10 && references.All(name => Regex.IsMatch(name, "^references/[a-z-]+\\.md$")), "The references of the skill are missing or misplaced: " + string.Join(", ", references));
        var tools = typeof(LiberaFxMcpTools).Assembly.GetTypes()
            .SelectMany(type => type.GetMethods(BindingFlags.Public | BindingFlags.Static | BindingFlags.Instance))
            .Select(method => method.GetCustomAttribute<McpServerToolAttribute>()?.Name)
            .Where(name => name is not null).ToHashSet(StringComparer.Ordinal);
        var guides = Path.Combine(AppContext.BaseDirectory, "Docs");
        var faults = new List<string>();
        foreach (var (name, text) in files)
        {
            var longest = name == "SKILL.md" ? LongestSkill : LongestReference;
            if (text.Length > longest) faults.Add($"{name} has {text.Length} characters, more than {longest}");
            foreach (Match match in Regex.Matches(text, @"`((?:libera_|gpu_)[a-z0-9_]+)`"))
                if (!tools.Contains(match.Groups[1].Value)) faults.Add($"{name} names a missing MCP tool: {match.Value}");
            foreach (Match match in Regex.Matches(text, @"\]\(([^)\s]+)\)"))
            {
                var link = match.Groups[1].Value;
                if (link.Contains("://", StringComparison.Ordinal) || link.StartsWith("liberafx-node:", StringComparison.Ordinal)) continue;
                var parts = link.Split('#', 2);
                var target = parts[0].Length == 0 ? name : (name.Contains('/') ? "references/" : "") + parts[0];
                if (!files.TryGetValue(target, out var page)) faults.Add($"{name} links to a missing file: {link}");
                else if (parts.Length == 2 && !Anchors(page).Contains(parts[1])) faults.Add($"{name} links to a missing heading: {link}");
            }
            // The user guides that the skill sends the client to, by name: "docs/site/scalability.md", "game-tags.md".
            foreach (Match match in Regex.Matches(text, @"(?<![\w(/-])(?:docs/site/)?([a-z][a-z-]+)\.md\b"))
                if (!File.Exists(Path.Combine(guides, match.Groups[1].Value + ".md"))) faults.Add($"{name} names a missing user guide: {match.Value}");
        }
        var skill = files["SKILL.md"];
        var table = skill[skill.IndexOf("## Which file to read first", StringComparison.Ordinal)..];
        faults.AddRange(references.Where(name => !Regex.IsMatch(table, $@"^\|[^|]+\| \[[a-z-]+\]\({Regex.Escape(name)}\) \|$", RegexOptions.Multiline))
            .Select(name => $"The table of SKILL.md does not name {name}"));
        // A rule stands in one place: else one of the two is forgotten when it changes.
        var seen = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var (name, text) in files)
            foreach (var sentence in Regex.Split(Regex.Replace(text, @"[\s*]+", " "), @"(?<=[.;:]) ").Where(sentence => sentence.Length >= 70))
                if (!seen.TryAdd(sentence, name)) faults.Add($"{name} repeats {seen[sentence]}: {sentence}");
        Require(faults.Count == 0, "Operator skill:\n" + string.Join("\n", faults));
        Console.WriteLine($"Operator skill: SKILL.md {skill.Length} characters, {references.Length} references with {files.Sum(file => file.Value.Length) - skill.Length}.");
        VerifyShippedFiles();
    }

    private static HashSet<string> Anchors(string text) => [.. Regex.Matches(text, "^#+ (.+)$", RegexOptions.Multiline)
        .Select(match => Regex.Replace(match.Groups[1].Value.Trim().ToLowerInvariant(), @"[^\w\- ]", "").Replace(' ', '-'))];

    // The build and the publish output carry every file of Skills/ (the item in LiberaFx.csproj); a test run has the build output.
    private static void VerifyShippedFiles()
    {
        var folder = new DirectoryInfo(AppContext.BaseDirectory);
        while (folder is not null && !File.Exists(Path.Combine(folder.FullName, "Editor", "LiberaFx.csproj"))) folder = folder.Parent;
        if (folder is null) return; // a test program that was copied out of the repository
        Require(SameFiles(Path.Combine(folder.FullName, "Skills", OperatorSkillPackage.SkillName), OperatorSkillPackage.BundledSkillDirectory),
            "The build output does not have the skill of the repository.");
        var item = Regex.Match(File.ReadAllText(Path.Combine(folder.FullName, "Editor", "LiberaFx.csproj")), @"<None Include=""\.\.\\Skills\\\*\*\\\*\.md""[^>]*>").Value;
        Require(item.Contains("CopyToOutputDirectory", StringComparison.Ordinal) && item.Contains("CopyToPublishDirectory", StringComparison.Ordinal),
            "LiberaFx.csproj must copy the whole Skills folder into the build and the publish output.");
    }

    // A client that has only SKILL.md reads the rest through the server, by the name that SKILL.md tells it.
    private static void VerifySkillPages()
    {
        using var list = JsonDocument.Parse(DocumentationMcpTools.List("ja"));
        var pages = list.RootElement.GetProperty("operatorSkill").EnumerateArray().Select(page => page.GetProperty("page").GetString()!).ToArray();
        Require(pages.Length == OperatorSkillPackage.Files(OperatorSkillPackage.BundledSkillDirectory).Length, "libera_docs_list does not name every file of the operator skill.");
        foreach (var page in pages)
            foreach (var name in new[] { page, page + ".md" })
            {
                using var read = JsonDocument.Parse(DocumentationMcpTools.Read(name));
                Require(!read.RootElement.GetProperty("truncated").GetBoolean() && read.RootElement.GetProperty("markdown").GetString() ==
                    File.ReadAllText(Path.Combine(OperatorSkillPackage.BundledSkillDirectory, page["operator-skill/".Length..] + ".md")), $"libera_docs_read did not return {name}.");
            }
        using var section = JsonDocument.Parse(DocumentationMcpTools.Read("operator-skill/references/graph-editing", section: "Blocks"));
        Require(section.RootElement.GetProperty("markdown").GetString()!.StartsWith("## Blocks", StringComparison.Ordinal), "A section of a skill file cannot be read.");
    }

    private static void InstallFolders(string root)
    {
        string Text(string folder, string name) => File.ReadAllText(Path.Combine(folder, name));
        void Put(string folder, string name, string text)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(Path.Combine(folder, name))!);
            File.WriteAllText(Path.Combine(folder, name), text);
        }
        OperatorSkillInstallResult Install(string source, string target, bool replace) =>
            OperatorSkillPackage.InstallAsync(source, target, replace).GetAwaiter().GetResult();
        string Refused(string source, string target)
        {
            var before = Snapshot(target);
            try { Install(source, target, false); }
            catch (IOException error)
            {
                Require(Snapshot(target) == before, "A refused installation changed the folder.");
                return error.Message;
            }
            throw new InvalidOperationException("An installation over other files must ask first.");
        }

        var (first, second, target) = (Path.Combine(root, "first"), Path.Combine(root, "second"), Path.Combine(root, "target"));
        Put(first, "SKILL.md", "one"); Put(first, "references/kept.md", "kept"); Put(first, "references/gone.md", "gone");
        Put(second, "SKILL.md", "two"); Put(second, "references/kept.md", "kept"); Put(second, "references/new.md", "new");

        // From before #600: one SKILL.md and backups beside it, no list. The user has files of their own there.
        Put(target, "SKILL.md", "old single file"); Put(target, "SKILL.md.backup-1", "older"); Put(target, "notes.md", "mine"); Put(target, "references/mine.md", "mine");
        Require(Refused(first, target).Contains("SKILL.md", StringComparison.Ordinal), "The refusal must name the file.");
        var result = Install(first, target, true);
        Require(result is { Changed: true, BackupPath: not null } && Text(target, "references/gone.md") == "gone" && Text(target, "SKILL.md") == "one" &&
            Text(result.BackupPath!, "SKILL.md.backup") == "old single file" && Directory.GetFiles(result.BackupPath!, "*", SearchOption.AllDirectories).Length == 1,
            "An installation of one SKILL.md must become the whole folder, with one backup.");

        // The same again: nothing to do, also when it was copied by hand and has no list.
        var installed = Snapshot(target);
        Require(Install(first, target, true) is { Changed: false, BackupPath: null } && Snapshot(target) == installed, "An identical copy must stay as it is.");
        File.Delete(Path.Combine(target, OperatorSkillPackage.InstalledListName));
        Require(Install(first, target, false) is { Changed: false } && Snapshot(target) == installed, "A copy made by hand must get the list.");

        // A file is missing: it is added without a question, because nothing is lost.
        File.Delete(Path.Combine(target, "references", "kept.md"));
        Require(Install(first, target, false) is { Changed: true, BackupPath: null } && Snapshot(target) == installed, "A missing file must be added.");

        // Only a reference was changed: that is a change too.
        Put(target, "references/gone.md", "changed by the user");
        Require(Refused(first, target).Contains("references/gone.md", StringComparison.Ordinal), "A changed reference must be named.");

        // An update: the file that the new skill no longer has goes into the backup, with the user's changes.
        result = Install(second, target, true);
        Require(!File.Exists(Path.Combine(target, "references", "gone.md")) && Text(result.BackupPath!, "references/gone.md.backup") == "changed by the user" &&
            Text(result.BackupPath!, "SKILL.md.backup") == "one" && !File.Exists(Path.Combine(result.BackupPath!, "references", "kept.md.backup")) &&
            Text(target, "SKILL.md") == "two" && Text(target, "references/new.md") == "new", "An update must take away our old files and keep them in the backup.");

        // A list that names files outside of the skill, or is broken, must not cost the user a file.
        Put(root, "outside.md", "outside");
        foreach (var list in new[] { "[\"../outside.md\", \"/outside.md\", \"references/../../outside.md\", \"notes.txt\", null]", "{ broken" })
        {
            Put(target, OperatorSkillPackage.InstalledListName, list);
            Install(second, target, true);
            Require(Text(root, "outside.md") == "outside", "The list of installed files reached outside of the folder.");
        }

        // Half a skill is worse than the old one: when a file cannot be written, everything is as before.
        Put(target, "references/kept.md", "changed");
        Directory.CreateDirectory(Path.Combine(first, "references", "sub"));
        Put(first, "references/sub/deep.md", "deep");
        Put(target, "references/sub", "a file where a folder must go");
        var whole = Snapshot(target);
        try
        {
            Install(first, target, true);
            throw new InvalidOperationException("The installation should have failed.");
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            Require(Snapshot(target) == whole, "A failed installation must put everything back.");
        }
        Require(Text(target, "notes.md") == "mine" && Text(target, "references/mine.md") == "mine" && Text(target, "SKILL.md.backup-1") == "older",
            "An installation touched files of the user.");
        Require(Directory.GetFileSystemEntries(target, "*.tmp").Length == 0, "Temporary files were left.");
    }

    private static string Snapshot(string folder) => string.Join("\n", Directory.GetFiles(folder, "*", SearchOption.AllDirectories).Order(StringComparer.Ordinal)
        .Select(path => Path.GetRelativePath(folder, path) + "=" + Convert.ToHexString(File.ReadAllBytes(path))));

    private static bool SameFiles(string source, string copy)
    {
        var names = OperatorSkillPackage.Files(source);
        return names.SequenceEqual(OperatorSkillPackage.Files(copy)) &&
            names.All(name => File.ReadAllBytes(Path.Combine(source, name)).SequenceEqual(File.ReadAllBytes(Path.Combine(copy, name))));
    }
}
