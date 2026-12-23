using System.Text;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;

namespace LiberaFx.Tests;

// Tag lists (world-layers.md §3.1): format checks with file and line, merge,
// implied parents, redirects, hierarchical matching and the project catalog.
internal static class LiberaTagTests
{
    public static void Run()
    {
        Require(LiberaTag.IsValid("Ki.Blue") && LiberaTag.IsValid("Team_1.Ally"), "Valid tags pass.");
        foreach (var bad in new[] { "", "Ki..Blue", ".Ki", "Ki.", "Ki Blue", "Ki.Blue ", "Ki-Blue", "気" })
            Require(!LiberaTag.IsValid(bad), "Invalid tag accepted: '" + bad + "'");
        Require(LiberaTag.Error("Ki Blue")!.Contains("space", StringComparison.Ordinal), "A stray space is named in the message.");
        Require(LiberaTag.Matches("Ki.Blue", "Ki") && LiberaTag.Matches("Ki", "Ki") && !LiberaTag.Matches("Kitsune", "Ki") &&
            !LiberaTag.Matches("Ki", "Ki.Blue"), "A parent matches its descendants only.");
        Require(LiberaTag.SelfAndParents("A.B.C").SequenceEqual(["A.B.C", "A.B", "A"]), "Parents are listed nearest first.");

        var tags = new[] { "Ki.Blue", "Team.Ally" };
        Require(new LiberaTagQuery(LiberaTagQueryMode.Any, ["Ki", "Element"]).Matches(tags) &&
            new LiberaTagQuery(LiberaTagQueryMode.All, ["Ki", "Team"]).Matches(tags) &&
            !new LiberaTagQuery(LiberaTagQueryMode.All, ["Ki", "Element"]).Matches(tags) &&
            new LiberaTagQuery(LiberaTagQueryMode.None, ["Element"]).Matches(tags) &&
            !new LiberaTagQuery(LiberaTagQueryMode.None, ["Ki"]).Matches(tags), "Any / All / None queries.");

        var broken = LiberaTagList.Parse("Project.tags.json", Encoding.UTF8.GetBytes(
            "{\n  \"schemaVersion\": 1,\n  \"tags\": [\n    { \"tag\": \"Ki.Blue\" },\n    { \"tag\": \"Ki.Gre en\" }\n  ]\n}\n"));
        Require(broken.Tags.Count == 1 && broken.Diagnostics.Single().StartsWith("Project.tags.json:5:", StringComparison.Ordinal),
            "An invalid tag is reported with its file and line: " + string.Join(" | ", broken.Diagnostics));
        Require(LiberaTagList.Parse("x", "{ \"tags\": [] }"u8).Diagnostics.Single().Contains("schemaVersion", StringComparison.Ordinal),
            "A missing schema version is reported.");
        Require(LiberaTagList.Parse("x", "{ \"schemaVersion\": 1, \"tags\": [ "u8).Diagnostics.Count == 1, "Truncated JSON is reported, not thrown.");

        var core = LiberaTagList.Parse("Core", "{\"schemaVersion\":1,\"tags\":[{\"tag\":\"Libera.Wind\",\"description\":\"core\"}]}"u8);
        var project = LiberaTagList.Parse("Project", """
            {"schemaVersion":1,"tags":[{"tag":"Libera.Wind","description":"project"},{"tag":"Ki.Blue"},{"tag":"Ki.Green"}],
             "redirects":[{"from":"Chi.Blue","to":"Old.Blue"},{"from":"Old.Blue","to":"Ki.Blue"},{"from":"Loop.A","to":"Loop.B"},{"from":"Loop.B","to":"Loop.A"}]}
            """u8);
        var registry = LiberaTagRegistry.Merge([core, project]);
        Require(registry.Find("Libera.Wind")!.Description == "project", "The project description wins.");
        Require(registry.Contains("Ki") && registry.Contains("Libera") && registry.Children("Ki").SequenceEqual(["Ki.Blue", "Ki.Green"]),
            "Parents are implied and children are sorted.");
        Require(registry.Resolve("Chi.Blue") == "Ki.Blue" && registry.Resolve("Ki.Blue") == "Ki.Blue", "Redirect chains resolve.");
        Require(registry.Diagnostics.Any(item => item.Contains("cycle", StringComparison.Ordinal)), "Redirect cycles are reported.");
        Require(registry.Normalize(["Ki.Blue", "Chi.Blue", "Ki.Green"]).SequenceEqual(["Ki.Blue", "Ki.Green"]), "Normalize applies redirects and dedupes.");
        Require(registry.Unknown(["Ki.Blue", "Ki.Red"]).SequenceEqual(["Ki.Red"]), "Unknown tags are listed, not dropped.");
        var serialized = LiberaTagList.Parse("round", Encoding.UTF8.GetBytes(LiberaTagList.Serialize(project.Tags, project.Redirects)));
        Require(serialized.Diagnostics.Count == 0 && serialized.Tags.Count == 3 && serialized.Redirects.Count == 4, "Serialization round-trips.");

        VerifyPicker(registry);
        VerifyCatalog();
        Console.WriteLine("Tags: format checks with lines, merge, implied parents, redirects, queries and the project catalog passed.");
    }

    private static void VerifyPicker(LiberaTagRegistry registry)
    {
        IReadOnlyList<string> applied = [];
        string? added = null;
        var picker = new LiberaFx.ViewModels.Graph.TagPickerViewModel(registry, ["Chi.Blue", "Ki.Red"], tags => applied = tags,
            tag => { added = tag; return null; });
        Require(picker.Selected.SequenceEqual(["Ki.Blue", "Ki.Red"]), "The picker applies redirects to the stored tags.");
        Require(picker.Unknown.Select(item => item.Tag).SequenceEqual(["Ki.Red"]), "Unknown tags are listed in red, not dropped.");
        var ki = picker.Roots.Single(item => item.Tag == "Ki");
        Require(ki.Children.Single(item => item.Tag == "Ki.Blue").IsChecked && !ki.IsChecked, "The tree shows checked tags.");
        ki.Children.Single(item => item.Tag == "Ki.Green").IsChecked = true;
        Require(applied.SequenceEqual(["Ki.Blue", "Ki.Green", "Ki.Red"]), "Checking a tag applies it.");
        picker.Search = "gree";
        Require(picker.IsSearching && picker.Matches.Single().Tag == "Ki.Green" && picker.Matches.Single().IsChecked, "Search lists matching tags flat.");
        picker.NewTag = "Bad Tag";
        Require(picker.HasError, "The new-tag box checks the format as you type.");
        picker.Unknown.Single().RemoveCommand.Execute(null);
        Require(applied.SequenceEqual(["Ki.Blue", "Ki.Green"]) && !picker.HasUnknown, "An unknown tag can be removed.");
        _ = added;
    }

    private static void VerifyCatalog()
    {
        var root = Path.Combine(Path.GetTempPath(), "libera-tags-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        try
        {
            var profiles = new TeamProfilesService(Path.Combine(root, "profiles.json"));
            var library = Path.Combine(root, "library");
            Directory.CreateDirectory(library);
            Require(profiles.Save(profiles.Active.Id, profiles.Active.Name, library), "The test profile is saved.");
            using var catalog = new TagCatalog(profiles);
            Require(catalog.Registry.Contains("Libera.Wind") && catalog.Registry.Diagnostics.Count == 0, "The Core list loads cleanly: " + catalog.Warnings);
            try { catalog.AddProjectTag("Ki Blue"); throw new InvalidOperationException("A tag with a space was written."); }
            catch (ArgumentException) { }
            Require(!File.Exists(catalog.ProjectFile), "Nothing is written for a rejected tag.");
            catalog.AddProjectTag("Ki.Blue", "The blue aura");
            Require(catalog.Registry.Find("Ki.Blue")?.Description == "The blue aura" && TagCatalog.Current.Contains("Ki.Blue"),
                "An added project tag is merged immediately.");
            catalog.AddProjectTag("Ki.Green");
            var reread = LiberaTagList.Parse("p", File.ReadAllBytes(catalog.ProjectFile!));
            Require(reread.Diagnostics.Count == 0 && reread.Tags.Select(tag => tag.Tag).SequenceEqual(["Ki.Blue", "Ki.Green"]),
                "The project file keeps every added tag.");
        }
        finally { Directory.Delete(root, true); }
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
}
