using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Tests;

// #216: the render target slots and the shared Point Set names live in the project settings file whose full path each
// user sets on the team project ("Project settings file", Editor/Services/Settings/ProjectSettingsFile.cs). Two people who
// point at the same file (each with their own team profiles on their own machine) see the same lists; the file can be
// anywhere (a share, a repository), not in the Group library directory; unset, one local default file is used.
// Nothing is read from the old profile fields.
internal static class ProjectSettingsTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Project settings: " + message);
    }

    public static void Run()
    {
        var root = Path.Combine(AppDataDirectory.Root, "project-settings-tests");
        if (Directory.Exists(root)) Directory.Delete(root, true);
        try
        {
            TwoUsers(root);
            LocalDefault(root);
            ChangePath(root);
            OldProfileFieldsIgnored(root);
            BadFile(root);
            QualityAndLod(root);
            NodePacks(root);
            MaterialParameterTests.Run(root);
            MaterialParameterTests.RunCommand(root);
            UnknownNodeTests.RunCommand(Path.Combine(root, "unknown"));
            NotDrawnEverywhereTests.CommandLine(); // #391: --target-renderers
        }
        finally
        {
            RenderTargets.ResetCurrent();
            SharedPointNames.ResetCurrent();
            QualityLevels.Tiers = QualityLevels.DefaultTiers;
            QualityLevels.CurrentDefaultTier = QualityLevels.DefaultTier;
            QualityLevels.Presets = [];
            if (Directory.Exists(root)) Directory.Delete(root, true);
        }
        Console.WriteLine("Project settings tests passed.");
    }

    // #324: the packs a project does not use are in the shared file, so the editor, the command line and the team agree.
    private static void NodePacks(string root)
    {
        Directory.CreateDirectory(root);
        var path = Path.Combine(root, "packs.lfxsettings");
        var settings = ProjectSettings.Empty with { Owner = "studio", NodePacksOff = ["other.nodes.old", "studio.nodes.fx"] };
        ProjectSettingsFile.Save(path, settings);
        Require(ProjectSettingsFile.Load(path).NodePacksOff!.SequenceEqual(settings.NodePacksOff), "node packs must round-trip");
        foreach (var none in new[] { null, Array.Empty<string>() })
        {
            ProjectSettingsFile.Save(path, settings with { NodePacksOff = none });
            Require(!File.ReadAllText(path).Contains("nodePacks", StringComparison.Ordinal), "a project that uses every pack has no new field");
        }
        foreach (var (bad, word) in new (ProjectSettings, string)[]
        {
            (settings with { NodePacksOff = ["fx"] }, "fx"), (settings with { NodePacksOff = [null!] }, "empty"),
            (settings with { NodePacksOff = ["studio.nodes.fx", "studio.nodes.fx"] }, "twice")
        })
        {
            var message = "";
            try { ProjectSettingsFile.Save(Path.Combine(root, "bad.lfxsettings"), bad); }
            catch (InvalidDataException ex) { message = ex.Message; }
            Require(message.Contains(word, StringComparison.Ordinal), $"must reject packs and name '{word}': {message}");
        }
        // The list of the packs in use, as it was before #324, would otherwise be ignored without a word.
        var old = Path.Combine(root, "old.lfxsettings");
        File.WriteAllText(old, """{ "version": 1, "owner": "studio", "nodePacks": [{ "id": "studio.nodes.fx", "version": "1.2.0" }] }""");
        var told = "";
        try { ProjectSettingsFile.Load(old); }
        catch (InvalidDataException ex) { told = ex.Message; }
        Require(told.Contains(old, StringComparison.Ordinal) && told.Contains("nodePacksOff", StringComparison.Ordinal), "the old field must be refused: " + told);
        CommandLine(root, path, settings);
    }

    // #320/#323: the command line stops an effect with an operator of a pack, and says what is wrong with the pack.
    private static void CommandLine(string root, string path, ProjectSettings settings)
    {
        var effect = Path.Combine(root, "pulse.lfxproj");
        var output = Path.Combine(root, "pulse.lfxp");
        // One package for each engine: pulse.<engine>.lfxp.
        string[] Packages() => [.. Directory.GetFiles(root, "pulse*.lfxp").Order(StringComparer.Ordinal)];
        var graph = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(new());
        graph.InitializeFromSnapshot(UnknownNodeTests.WithMissingGpuOperator(out _));
        // Into memory first: waiting here for a real file's writes would block the UI thread they continue on.
        using var saved = new MemoryStream();
        new LiberaFx.Services.Project.ProjectFileService().SaveAsync(saved, graph).GetAwaiter().GetResult();
        File.WriteAllBytes(effect, saved.ToArray());
        var nodes = Path.Combine(root, "nodes");
        var pack = Path.Combine(Directory.CreateDirectory(Path.Combine(nodes, "fx")).FullName, "liberafx-node-pack.json");
        var ran = Path.Combine(root, "ran.txt"); // the test DLL writes it when its code runs
        void Says(string[] options, params string[] parts)
        {
            var start = new System.Diagnostics.ProcessStartInfo(TestEnvironment.ConverterExecutable())
                { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true };
            start.Environment["LIBERAFX_TEST_PACK"] = "pulse"; // the test DLL then makes the operator Pulse
            start.Environment["LIBERAFX_TEST_PACK_RAN"] = ran;
            foreach (var argument in (string[])["convert", effect, output, .. options]) start.ArgumentList.Add(argument);
            using var process = System.Diagnostics.Process.Start(start)!;
            var reading = process.StandardError.ReadToEndAsync();
            _ = process.StandardOutput.ReadToEnd();
            process.WaitForExit();
            var error = reading.Result;
            Require(process.ExitCode == (parts.Length == 0 ? 0 : 1) && Packages().Length > 0 == (parts.Length == 0), $"convert {string.Join(" ", options)}: exit code {process.ExitCode}: {error}");
            foreach (var part in parts) Require(error.Contains(part, StringComparison.Ordinal), $"'{part}' is not in: {error}");
        }
        void Pack(string id, string formula = "0.5 + 0.5 * sin(time)") => File.WriteAllText(pack, $$"""
            { "schemaVersion": 1, "id": "studio.nodes.fx", "version": "1.2.0", "operators": [
              { "id": "{{id}}", "typePolicy": "FloatUnary", "inputs": [{ "id": "time", "type": "Float" }], "graph": "{{formula}}" }] }
            """);
        Says([], "node \"pulse\"", "needs node pack 'studio.nodes.fx', which is not installed");
        Pack("Pulse");
        Says(["--nodes", nodes], "--project");
        ProjectSettingsFile.Save(path, settings);
        Says(["--nodes", nodes, "--project", path], "switched off in the project settings");
        // #324: a pack in the folder is used without being listed.
        ProjectSettingsFile.Save(path, settings with { NodePacksOff = null });
        // The effect's node has more wires than the operator has inputs; then the same effect with a node as the editor makes it.
        Says(["--nodes", nodes, "--project", path], "pulse");
        File.WriteAllText(effect, UnknownNodeTests.WithPlainPulse(File.ReadAllText(effect)));
        byte[] Converted()
        {
            Says(["--nodes", nodes, "--project", path]);
            var packages = Packages();
            var bytes = packages.SelectMany(File.ReadAllBytes).ToArray();
            foreach (var package in packages) File.Delete(package);
            return bytes;
        }
        var first = Converted();
        Require(first.SequenceEqual(Converted()), "the same pack gives the same package");
        // U4 (user, 2026-12-20): a changed operator keeps its name, and reaches the effects at their next conversion.
        Pack("Pulse", "0.5 + 0.5 * sin(time * 3)");
        Require(!first.SequenceEqual(Converted()), "a changed formula changes the package");
        Pack("Pulse");
        Require(first.SequenceEqual(Converted()), "the first formula gives the first package again");

        // #325: the operator is made by the pack's DLL. Only an argument with the hash of exactly this file lets it run.
        string[] project = ["--nodes", nodes, "--project", path];
        var dll = Path.Combine(Path.GetDirectoryName(pack)!, "StudioTestNodes.dll");
        File.Copy(Path.Combine(AppContext.BaseDirectory, "TestPack", "StudioTestNodes.dll"), dll);
        File.WriteAllText(pack, """
            { "schemaVersion": 1, "id": "studio.nodes.fx", "version": "1.2.0", "assembly": "StudioTestNodes.dll", "operators": [
              { "id": "Pulse", "typePolicy": "FloatUnary", "inputs": [{ "id": "time", "type": "Float" }], "handler": true }] }
            """);
        string Trust() => "--trust-pack studio.nodes.fx=" + Convert.ToHexStringLower(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(dll)));
        var allowed = Trust();
        Says(project, "is not trusted", allowed);
        Require(!File.Exists(ran), "no code of the DLL has run");
        Says([.. project, .. allowed.Split(' ')]);
        Require(File.Exists(ran), "the allowed DLL has run");
        File.Delete(ran);
        foreach (var package in Packages()) File.Delete(package);
        File.AppendAllText(dll, " ");
        Says([.. project, .. allowed.Split(' ')], "is not the file that was allowed", Trust().Split('=')[1]);
        Says([.. project, "--trust-pack", "studio.nodes.fx"], "<pack id>=<SHA-256 of its DLL>");
        Says([.. project, "--trust-pack", "studio.nodes.sky=" + new string('0', 64)], "no usable pack 'studio.nodes.sky'");
        // What a user allowed in the editor does not count here: the same command must give the same result for everyone.
        if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT"))) return; // never touch the user's own list
        var trust = new LiberaFx.Services.Extensions.NodePackTrustStore();
        trust.Set("studio.nodes.fx", Trust().Split('=')[1], true);
        try { Says(project, "is not trusted"); }
        finally { trust.Set("studio.nodes.fx", Trust().Split('=')[1], false); }
        Require(!File.Exists(ran), "a refused command has run nothing");
        Pack("Other");
        Says(["--nodes", nodes, "--project", path], "is not an operator of pack 'studio.nodes.fx' 1.2.0");
        File.WriteAllText(pack, "{}");
        Says(["--nodes", nodes, "--project", path], "A pack was refused", pack, "schemaVersion");
        Says(["--project", path + ".none"], "does not exist");
    }

    // #146/#185: tier names, used tiers, the default tier and LOD presets round-trip and are validated.
    private static void QualityAndLod(string root)
    {
        Directory.CreateDirectory(root);
        var path = Path.Combine(root, "quality.lfxsettings");
        var hit = new LodPreset(Guid.NewGuid(), "Small hit FX", [10, 30, 60]);
        var many = new LodPreset(Guid.NewGuid(), "Many bands", Enumerable.Range(1, 20).Select(index => index * 5.0).ToArray());
        var settings = ProjectSettings.Empty with
        {
            QualityTiers = [new("Low"), new("Medium"), new("High"), new("Epic"), new("Cinematic", false)],
            DefaultQualityTier = 3,
            LodPresets = [hit, many]
        };
        ProjectSettingsFile.Save(path, settings);
        var loaded = ProjectSettingsFile.Load(path);
        Require(loaded.EffectiveQualityTiers[3].Name == "Epic" && !loaded.EffectiveQualityTiers[4].Used,
            "tier names and use must round-trip");
        Require(loaded.EffectiveDefaultQualityTier == 3, "the default tier must round-trip");
        Require(loaded.EffectiveLodPresets.Count == 2 && loaded.EffectiveLodPresets[0].Bands.SequenceEqual([10.0, 30, 60]) &&
            loaded.EffectiveLodPresets[1].Bands.Count == 20, "LOD presets (many bands) must round-trip");
        Require(QualityLevels.UsedTiers(loaded.EffectiveQualityTiers).SequenceEqual([0, 1, 2, 3]), "used tiers");
        Require(ProjectSettings.Empty.EffectiveQualityTiers.Count == 5 && ProjectSettings.Empty.EffectiveDefaultQualityTier == 2,
            "no settings = Low … Cinematic, default High");
        foreach (var (bad, label) in new (ProjectSettings, string)[]
        {
            (ProjectSettings.Empty with { QualityTiers = [new("Low")] }, "a tier list that is not five slots"),
            (ProjectSettings.Empty with { DefaultQualityTier = 5 }, "a default tier out of range"),
            (ProjectSettings.Empty with { QualityTiers = QualityLevels.DefaultTiers.Select(tier => tier with { Used = false }).ToArray() }, "no used tier"),
            (ProjectSettings.Empty with { LodPresets = [hit with { Bands = [30, 10] }] }, "decreasing bands"),
            (ProjectSettings.Empty with { LodPresets = [hit, hit] }, "a duplicated preset"),
            (ProjectSettings.Empty with { LodPresets = [hit with { Bands = Enumerable.Range(1, 65).Select(index => (double)index).ToArray() }] }, "65 bands")
        })
        {
            var rejected = false;
            try { ProjectSettingsFile.Save(Path.Combine(root, "bad.lfxsettings"), bad); }
            catch (InvalidDataException) { rejected = true; }
            Require(rejected, "must reject " + label);
        }
    }

    private static readonly RenderTargetSlot Glow = new("Glow",
        [new("Glow R"), new("Glow G"), new("Glow B"), new("Weight")], RenderTargetSlot.BlendAdd, [0, 0, 0, 0], true, null);

    private static void TwoUsers(string root)
    {
        // The file lives on a share, in a directory of its own: not the Group library directory, not the profiles' folder.
        var path = Path.Combine(root, "share", "castle", "settings", "castle.lfxsettings");
        // Each person has their own team profiles (their own machine) and their own Group library folder.
        var alice = new TeamProfilesService(Path.Combine(root, "alice", "team-profiles.json"));
        Require(alice.Save(alice.Active.Id, "Castle", Path.Combine(root, "alice", "groups")), alice.Status);
        Require(alice.SetProjectSettingsFile(alice.Active.Id, path), alice.Status);
        var bob = new TeamProfilesService(Path.Combine(root, "bob", "team-profiles.json"));
        Require(bob.Save(bob.Active.Id, "Castle (Bob)", Path.Combine(root, "bob", "groups")), bob.Status);
        Require(bob.SetProjectSettingsFile(bob.Active.Id, path), bob.Status);
        Require(bob.Active.EffectiveRenderTargetSlots.SequenceEqual(RenderTargets.DefaultSlots) &&
                bob.Active.EffectiveSharedPointNames.Count == 0, "a new project starts with the default slots and no shared names.");

        var candles = new SharedPointName(Guid.NewGuid(), "SM_Chandelier_A/Candles", [new SharedPointAttribute("Heat")]);
        var torches = new SharedPointName(Guid.NewGuid(), "SM_Torch/Flames", [new SharedPointAttribute("Heat")]);
        var arrows = new SharedPointName(Guid.NewGuid(), "Hero/Arrows", [new SharedPointAttribute("Normal", "Float3"), new SharedPointAttribute("Tint", "Float3")]); // #367
        var group = new SharedPointName(Guid.NewGuid(), "Castle/Fires", [new SharedPointAttribute("Heat")], [candles.Id, torches.Id]);
        Require(alice.SaveSharedPointNames(alice.Active.Id, [candles, torches, group, arrows]), alice.Status);
        Require(alice.SaveRenderTargets(alice.Active.Id, [.. RenderTargets.DefaultSlots, Glow]), alice.Status);
        Require(File.Exists(path) && alice.ProjectSettingsPath(alice.Active) == path && !File.Exists(Path.Combine(root, "alice", "groups", ProjectSettingsFile.FileName)),
            "the lists are written into the Project settings file, wherever it is.");
        Require(!File.ReadAllText(Path.Combine(root, "alice", "team-profiles.json")).Contains("Candles", StringComparison.Ordinal) &&
                !File.ReadAllText(Path.Combine(root, "alice", "team-profiles.json")).Contains("Glow", StringComparison.Ordinal),
            "the per-user team profiles keep no list.");

        // Bob's editor reads the file again on its next trigger (a document opens, is saved or becomes active).
        Require(bob.ReloadProjectSettings(), bob.Status);
        Same(alice.Active, bob.Active, "after Bob reloads");
        Require(RenderTargets.Current.Any(slot => slot.Name == "Glow") && SharedPointNames.Find(group.Id) is { } found &&
                SharedPointNames.Expand(found).SequenceEqual(["SM_Chandelier_A/Candles", "SM_Torch/Flames"]),
            "the active project's lists drive the compiler's current lists.");
        Require(SharedPointNames.Find(arrows.Id)!.Attributes.SequenceEqual(arrows.Attributes), "the file keeps the attributes, a Normal too.");
        // A third editor that points at the file later sees them at once, and keeps the path across restarts.
        var carol = new TeamProfilesService(Path.Combine(root, "carol", "team-profiles.json"));
        Require(carol.SetProjectSettingsFile(carol.Active.Id, path), carol.Status);
        Same(alice.Active, carol.Active, "for a new profile on the same file");
        var restarted = new TeamProfilesService(Path.Combine(root, "carol", "team-profiles.json"));
        Require(restarted.Active.SettingsFile == path, "the Project settings file is kept in the user's team profiles.");
        Same(alice.Active, restarted.Active, "after a restart");

        // Bob renames a name: the id stays, so Alice's readers keep it; his save keeps Alice's slots (read before write).
        var renamed = candles with { Name = "SM_Chandelier_B/Candles" };
        Require(bob.SaveSharedPointNames(bob.Active.Id, [renamed, torches, group, arrows]), bob.Status);
        Require(alice.ReloadProjectSettings(), alice.Status);
        Same(alice.Active, bob.Active, "after Bob renames a name");
        Require(alice.Active.EffectiveSharedPointNames.Single(item => item.Id == candles.Id).Name == "SM_Chandelier_B/Candles" &&
                alice.Active.EffectiveRenderTargetSlots.Any(slot => slot.Name == "Glow"),
            "a rename keeps the id and the other list survives the save.");

        // The file is deterministic, indented JSON (readable diffs): saving the same lists writes the same bytes.
        var before = File.ReadAllBytes(path);
        Require(bob.SaveSharedPointNames(bob.Active.Id, bob.Active.EffectiveSharedPointNames), bob.Status);
        Require(before.SequenceEqual(File.ReadAllBytes(path)), "saving unchanged lists rewrites the same bytes.");
        using var document = JsonDocument.Parse(before);
        Require(document.RootElement.GetProperty("version").GetInt32() == 1 &&
                document.RootElement.GetProperty("sharedPointNames").GetArrayLength() == 4 &&
                document.RootElement.GetProperty("renderTargetSlots").GetArrayLength() == 2, "the file holds version 1 and both lists.");
    }

    private static void Same(TeamProfile left, TeamProfile right, string label)
    {
        Require(RenderTargets.SerializeSlots(left.EffectiveRenderTargetSlots) == RenderTargets.SerializeSlots(right.EffectiveRenderTargetSlots),
            label + ": both see the same render target slots.");
        Require(SharedPointNames.Serialize(left.EffectiveSharedPointNames) == SharedPointNames.Serialize(right.EffectiveSharedPointNames),
            label + ": both see the same shared names.");
    }

    // Unset: one default file in the local settings folder (this computer only), the same for every project.
    private static void LocalDefault(string root)
    {
        var profiles = new TeamProfilesService(Path.Combine(root, "local", "team-profiles.json"));
        Require(profiles.Save(profiles.Active.Id, "Local", Path.Combine(root, "local", "groups")), profiles.Status);
        Require(profiles.Active.SettingsFile.Length == 0 && profiles.ProjectSettingsPath(profiles.Active) == profiles.DefaultProjectSettingsPath &&
                profiles.DefaultProjectSettingsPath == Path.Combine(root, "local", ProjectSettingsFile.DefaultFileName),
            "an unset Project settings file uses the local default.");
        Require(profiles.SaveRenderTargets(profiles.Active.Id, [Glow]), profiles.Status);
        Require(File.Exists(profiles.DefaultProjectSettingsPath), "the local default file is written.");
        var again = new TeamProfilesService(Path.Combine(root, "local", "team-profiles.json"));
        Require(again.Active.EffectiveRenderTargetSlots.Single().Name == "Glow", "the local default file is read on the next start.");
        Require(!again.SetProjectSettingsFile(again.Active.Id, "relative/project.lfxsettings") &&
                !again.SetProjectSettingsFile(again.Active.Id, Path.Combine(root, "dir") + Path.DirectorySeparatorChar),
            "a relative path or a directory is refused.");
    }

    // Changing the path reads the lists from the new file; empty goes back to the local default.
    private static void ChangePath(string root)
    {
        var profiles = new TeamProfilesService(Path.Combine(root, "change", "team-profiles.json"));
        Require(profiles.SaveRenderTargets(profiles.Active.Id, [Glow]), profiles.Status);
        var other = Path.Combine(root, "elsewhere", "other.lfxsettings");
        Require(profiles.SetProjectSettingsFile(profiles.Active.Id, other), profiles.Status);
        Require(profiles.Active.EffectiveRenderTargetSlots.SequenceEqual(RenderTargets.DefaultSlots) && !File.Exists(other) &&
                RenderTargets.Current.SequenceEqual(RenderTargets.DefaultSlots),
            "a file that does not exist yet starts with the default lists (and is not written until a save).");
        Require(profiles.SetProjectSettingsFile(profiles.Active.Id, ""), profiles.Status);
        Require(profiles.Active.EffectiveRenderTargetSlots.Single().Name == "Glow" && RenderTargets.Current.Single().Name == "Glow",
            "going back to the local default reads its lists again.");
    }

    // Prerelease (#216): the old per-profile lists are not read; the project file is the only source.
    private static void OldProfileFieldsIgnored(string root)
    {
        var directory = Path.Combine(root, "old");
        Directory.CreateDirectory(directory);
        var id = Guid.NewGuid();
        var library = Path.Combine(directory, "library");
        File.WriteAllText(Path.Combine(directory, "team-profiles.json"), JsonSerializer.Serialize(new
        {
            Version = 1, ActiveId = id,
            Profiles = new object[]
            {
                new { Id = id, Name = "Old", GroupDirectory = library, NodeDirectory = "", SettingsFile = "",
                      RenderTargetSlots = new[] { Glow }, SharedPointNames = new[] { new SharedPointName(Guid.NewGuid(), "Old/Name", []) } }
            }
        }));
        var profiles = new TeamProfilesService(Path.Combine(directory, "team-profiles.json"));
        Require(profiles.Active.Id == id && profiles.Active.EffectiveRenderTargetSlots.SequenceEqual(RenderTargets.DefaultSlots) &&
                profiles.Active.EffectiveSharedPointNames.Count == 0, "the old profile fields are ignored.");
    }

    // A broken project file keeps the defaults, reports it, and is not overwritten by a save.
    private static void BadFile(string root)
    {
        var path = Path.Combine(root, "bad", "bad.lfxsettings");
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, "{ \"version\": 2 }");
        var profiles = new TeamProfilesService(Path.Combine(root, "bad-profiles", "team-profiles.json"));
        profiles.SetProjectSettingsFile(profiles.Active.Id, path);
        Require(profiles.Active.EffectiveRenderTargetSlots.SequenceEqual(RenderTargets.DefaultSlots), "a bad file falls back to the defaults.");
        Require(!profiles.SaveRenderTargets(profiles.Active.Id, [Glow]) && File.ReadAllText(path) == "{ \"version\": 2 }",
            "a save does not overwrite a file it could not read.");
    }
}
