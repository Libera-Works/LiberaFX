using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Tests;

// #216: the render target slots and the shared Point Set names live in the project file in the Group library
// directory (Services/Settings/ProjectSettingsFile.cs), so two people who open the same project folder (each with
// their own team profiles on their own machine) see the same lists. Nothing is read from the old profile fields.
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
            LocalProject(root);
            OldProfileFieldsIgnored(root);
            BadFile(root);
        }
        finally
        {
            RenderTargets.ResetCurrent();
            SharedPointNames.ResetCurrent();
            if (Directory.Exists(root)) Directory.Delete(root, true);
        }
        Console.WriteLine("Project settings tests passed.");
    }

    private static readonly RenderTargetSlot Glow = new("Glow",
        [new("Glow R"), new("Glow G"), new("Glow B"), new("Weight")], RenderTargetSlot.BlendAdd, [0, 0, 0, 0], true, null);

    private static void TwoUsers(string root)
    {
        var repository = Path.Combine(root, "repository", "Effects");
        // Each person has their own team profiles (their own machine); both point at their clone of the same folder.
        var alice = new TeamProfilesService(Path.Combine(root, "alice", "team-profiles.json"));
        Require(alice.Save(alice.Active.Id, "Castle", repository), alice.Status);
        var bob = new TeamProfilesService(Path.Combine(root, "bob", "team-profiles.json"));
        Require(bob.Save(bob.Active.Id, "Castle (Bob)", repository), bob.Status);
        Require(bob.Active.EffectiveRenderTargetSlots.SequenceEqual(RenderTargets.DefaultSlots) &&
                bob.Active.EffectiveSharedPointNames.Count == 0, "a new project starts with the default slots and no shared names.");

        var candles = new SharedPointName(Guid.NewGuid(), "SM_Chandelier_A/Candles", [new SharedPointAttribute("Heat")]);
        var torches = new SharedPointName(Guid.NewGuid(), "SM_Torch/Flames", [new SharedPointAttribute("Heat")]);
        var group = new SharedPointName(Guid.NewGuid(), "Castle/Fires", [new SharedPointAttribute("Heat")], [candles.Id, torches.Id]);
        Require(alice.SaveSharedPointNames(alice.Active.Id, [candles, torches, group]), alice.Status);
        Require(alice.SaveRenderTargets(alice.Active.Id, [.. RenderTargets.DefaultSlots, Glow]), alice.Status);
        var path = Path.Combine(repository, ProjectSettingsFile.FileName);
        Require(File.Exists(path) && alice.ProjectSettingsPath(alice.Active) == path, "the lists are written into the Group library directory.");
        Require(!File.ReadAllText(Path.Combine(root, "alice", "team-profiles.json")).Contains("Candles", StringComparison.Ordinal) &&
                !File.ReadAllText(Path.Combine(root, "alice", "team-profiles.json")).Contains("Glow", StringComparison.Ordinal),
            "the per-user team profiles keep no list.");

        // Bob's editor reads the file again on its next trigger (a document opens, is saved or becomes active).
        Require(bob.ReloadProjectSettings(), bob.Status);
        Same(alice.Active, bob.Active, "after Bob reloads");
        Require(RenderTargets.Current.Any(slot => slot.Name == "Glow") && SharedPointNames.Find(group.Id) is { } found &&
                SharedPointNames.Expand(found).SequenceEqual(["SM_Chandelier_A/Candles", "SM_Torch/Flames"]),
            "the active project's lists drive the compiler's current lists.");
        // A third editor that starts later sees them at once.
        var carol = new TeamProfilesService(Path.Combine(root, "carol", "team-profiles.json"));
        Require(carol.Save(carol.Active.Id, "Castle", repository), carol.Status);
        Same(alice.Active, carol.Active, "for a new profile on the same folder");

        // Bob renames a name: the id stays, so Alice's readers keep it; his save keeps Alice's slots (read before write).
        var renamed = candles with { Name = "SM_Chandelier_B/Candles" };
        Require(bob.SaveSharedPointNames(bob.Active.Id, [renamed, torches, group]), bob.Status);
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
                document.RootElement.GetProperty("sharedPointNames").GetArrayLength() == 3 &&
                document.RootElement.GetProperty("renderTargetSlots").GetArrayLength() == 2, "the file holds version 1 and both lists.");
    }

    private static void Same(TeamProfile left, TeamProfile right, string label)
    {
        Require(RenderTargets.SerializeSlots(left.EffectiveRenderTargetSlots) == RenderTargets.SerializeSlots(right.EffectiveRenderTargetSlots),
            label + ": both see the same render target slots.");
        Require(SharedPointNames.Serialize(left.EffectiveSharedPointNames) == SharedPointNames.Serialize(right.EffectiveSharedPointNames),
            label + ": both see the same shared names.");
    }

    // A project without a Group library directory keeps its file next to the editor's settings (this machine only).
    private static void LocalProject(string root)
    {
        var profiles = new TeamProfilesService(Path.Combine(root, "local", "team-profiles.json"));
        Require(profiles.SaveRenderTargets(profiles.Active.Id, [Glow]), profiles.Status);
        var path = profiles.ProjectSettingsPath(profiles.Active);
        Require(File.Exists(path) && path.StartsWith(Path.Combine(root, "local", "projects"), StringComparison.OrdinalIgnoreCase),
            "a project without a library folder stores its file under the local settings folder.");
        var again = new TeamProfilesService(Path.Combine(root, "local", "team-profiles.json"));
        Require(again.Active.EffectiveRenderTargetSlots.Single().Name == "Glow", "the local project file is read on the next start.");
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
                new { Id = id, Name = "Old", GroupDirectory = library, NodeDirectory = "",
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
        var library = Path.Combine(root, "bad");
        Directory.CreateDirectory(library);
        var path = Path.Combine(library, ProjectSettingsFile.FileName);
        File.WriteAllText(path, "{ \"version\": 2 }");
        var profiles = new TeamProfilesService(Path.Combine(root, "bad-profiles", "team-profiles.json"));
        profiles.Save(profiles.Active.Id, "Bad", library);
        Require(profiles.Active.EffectiveRenderTargetSlots.SequenceEqual(RenderTargets.DefaultSlots), "a bad file falls back to the defaults.");
        Require(!profiles.SaveRenderTargets(profiles.Active.Id, [Glow]) && File.ReadAllText(path) == "{ \"version\": 2 }",
            "a save does not overwrite a file it could not read.");
    }
}
