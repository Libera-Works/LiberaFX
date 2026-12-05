using System.Text;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;

namespace LiberaFx.Tests;

// Tag lists (world-layers.md §3.1): format checks with file and line, merge,
// implied parents, redirects, hierarchical matching and the project catalog.
internal static class LibraTagTests
{
    public static void Run()
    {
        Require(LibraTag.IsValid("Ki.Goku") && LibraTag.IsValid("Team_1.Ally"), "Valid tags pass.");
        foreach (var bad in new[] { "", "Ki..Goku", ".Ki", "Ki.", "Ki Goku", "Ki.Goku ", "Ki-Goku", "気" })
            Require(!LibraTag.IsValid(bad), "Invalid tag accepted: '" + bad + "'");
        Require(LibraTag.Error("Ki Goku")!.Contains("space", StringComparison.Ordinal), "A stray space is named in the message.");
        Require(LibraTag.Matches("Ki.Goku", "Ki") && LibraTag.Matches("Ki", "Ki") && !LibraTag.Matches("Kitsune", "Ki") &&
            !LibraTag.Matches("Ki", "Ki.Goku"), "A parent matches its descendants only.");
        Require(LibraTag.SelfAndParents("A.B.C").SequenceEqual(["A.B.C", "A.B", "A"]), "Parents are listed nearest first.");

        var tags = new[] { "Ki.Goku", "Team.Ally" };
        Require(new LibraTagQuery(LibraTagQueryMode.Any, ["Ki", "Element"]).Matches(tags) &&
            new LibraTagQuery(LibraTagQueryMode.All, ["Ki", "Team"]).Matches(tags) &&
            !new LibraTagQuery(LibraTagQueryMode.All, ["Ki", "Element"]).Matches(tags) &&
            new LibraTagQuery(LibraTagQueryMode.None, ["Element"]).Matches(tags) &&
            !new LibraTagQuery(LibraTagQueryMode.None, ["Ki"]).Matches(tags), "Any / All / None queries.");

        var broken = LibraTagList.Parse("Project.tags.json", Encoding.UTF8.GetBytes(
            "{\n  \"schemaVersion\": 1,\n  \"tags\": [\n    { \"tag\": \"Ki.Goku\" },\n    { \"tag\": \"Ki.Kuri lin\" }\n  ]\n}\n"));
        Require(broken.Tags.Count == 1 && broken.Diagnostics.Single().StartsWith("Project.tags.json:5:", StringComparison.Ordinal),
            "An invalid tag is reported with its file and line: " + string.Join(" | ", broken.Diagnostics));
        Require(LibraTagList.Parse("x", "{ \"tags\": [] }"u8).Diagnostics.Single().Contains("schemaVersion", StringComparison.Ordinal),
            "A missing schema version is reported.");
        Require(LibraTagList.Parse("x", "{ \"schemaVersion\": 1, \"tags\": [ "u8).Diagnostics.Count == 1, "Truncated JSON is reported, not thrown.");

        var core = LibraTagList.Parse("Core", "{\"schemaVersion\":1,\"tags\":[{\"tag\":\"Libra.Wind\",\"description\":\"core\"}]}"u8);
        var project = LibraTagList.Parse("Project", """
            {"schemaVersion":1,"tags":[{"tag":"Libra.Wind","description":"project"},{"tag":"Ki.Goku"},{"tag":"Ki.Krillin"}],
             "redirects":[{"from":"Chi.Goku","to":"Old.Goku"},{"from":"Old.Goku","to":"Ki.Goku"},{"from":"Loop.A","to":"Loop.B"},{"from":"Loop.B","to":"Loop.A"}]}
            """u8);
        var registry = LibraTagRegistry.Merge([core, project]);
        Require(registry.Find("Libra.Wind")!.Description == "project", "The project description wins.");
        Require(registry.Contains("Ki") && registry.Contains("Libra") && registry.Children("Ki").SequenceEqual(["Ki.Goku", "Ki.Krillin"]),
            "Parents are implied and children are sorted.");
        Require(registry.Resolve("Chi.Goku") == "Ki.Goku" && registry.Resolve("Ki.Goku") == "Ki.Goku", "Redirect chains resolve.");
        Require(registry.Diagnostics.Any(item => item.Contains("cycle", StringComparison.Ordinal)), "Redirect cycles are reported.");
        Require(registry.Normalize(["Ki.Goku", "Chi.Goku", "Ki.Krillin"]).SequenceEqual(["Ki.Goku", "Ki.Krillin"]), "Normalize applies redirects and dedupes.");
        Require(registry.Unknown(["Ki.Goku", "Ki.Vegeta"]).SequenceEqual(["Ki.Vegeta"]), "Unknown tags are listed, not dropped.");
        var serialized = LibraTagList.Parse("round", Encoding.UTF8.GetBytes(LibraTagList.Serialize(project.Tags, project.Redirects)));
        Require(serialized.Diagnostics.Count == 0 && serialized.Tags.Count == 3 && serialized.Redirects.Count == 4, "Serialization round-trips.");

        VerifyPicker(registry);
        VerifyCatalog();
        Console.WriteLine("Tags: format checks with lines, merge, implied parents, redirects, queries and the project catalog passed.");
    }

    private static void VerifyPicker(LibraTagRegistry registry)
    {
        IReadOnlyList<string> applied = [];
        string? added = null;
        var picker = new LiberaFx.ViewModels.Graph.TagPickerViewModel(registry, ["Chi.Goku", "Ki.Vegeta"], tags => applied = tags,
            tag => { added = tag; return null; });
        Require(picker.Selected.SequenceEqual(["Ki.Goku", "Ki.Vegeta"]), "The picker applies redirects to the stored tags.");
        Require(picker.Unknown.Select(item => item.Tag).SequenceEqual(["Ki.Vegeta"]), "Unknown tags are listed in red, not dropped.");
        var ki = picker.Roots.Single(item => item.Tag == "Ki");
        Require(ki.Children.Single(item => item.Tag == "Ki.Goku").IsChecked && !ki.IsChecked, "The tree shows checked tags.");
        ki.Children.Single(item => item.Tag == "Ki.Krillin").IsChecked = true;
        Require(applied.SequenceEqual(["Ki.Goku", "Ki.Krillin", "Ki.Vegeta"]), "Checking a tag applies it.");
        picker.Search = "krill";
        Require(picker.IsSearching && picker.Matches.Single().Tag == "Ki.Krillin" && picker.Matches.Single().IsChecked, "Search lists matching tags flat.");
        picker.NewTag = "Bad Tag";
        Require(picker.HasError, "The new-tag box checks the format as you type.");
        picker.Unknown.Single().RemoveCommand.Execute(null);
        Require(applied.SequenceEqual(["Ki.Goku", "Ki.Krillin"]) && !picker.HasUnknown, "An unknown tag can be removed.");
        _ = added;
    }

    private static void VerifyCatalog()
    {
        var root = Path.Combine(Path.GetTempPath(), "libra-tags-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        try
        {
            var profiles = new TeamProfilesService(Path.Combine(root, "profiles.json"));
            var library = Path.Combine(root, "library");
            Directory.CreateDirectory(library);
            Require(profiles.Save(profiles.Active.Id, profiles.Active.Name, library), "The test profile is saved.");
            using var catalog = new TagCatalog(profiles);
            Require(catalog.Registry.Contains("Libra.Wind") && catalog.Registry.Diagnostics.Count == 0, "The Core list loads cleanly: " + catalog.Warnings);
            try { catalog.AddProjectTag("Ki Goku"); throw new InvalidOperationException("A tag with a space was written."); }
            catch (ArgumentException) { }
            Require(!File.Exists(catalog.ProjectFile), "Nothing is written for a rejected tag.");
            catalog.AddProjectTag("Ki.Goku", "Goku's aura");
            Require(catalog.Registry.Find("Ki.Goku")?.Description == "Goku's aura" && TagCatalog.Current.Contains("Ki.Goku"),
                "An added project tag is merged immediately.");
            catalog.AddProjectTag("Ki.Krillin");
            var reread = LibraTagList.Parse("p", File.ReadAllBytes(catalog.ProjectFile!));
            Require(reread.Diagnostics.Count == 0 && reread.Tags.Select(tag => tag.Tag).SequenceEqual(["Ki.Goku", "Ki.Krillin"]),
                "The project file keeps every added tag.");
        }
        finally { Directory.Delete(root, true); }
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
}
