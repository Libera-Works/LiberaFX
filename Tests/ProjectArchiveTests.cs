using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;

// #117 / #145 Export Archive: custom node files that share a name both survive, and a linked group's older revision
// travels with it so the archive compiles on another machine.
internal static class ProjectArchiveTests
{
    public static void Run()
    {
        var root = Path.Combine(AppDataDirectory.Root, "project-archive-tests", Guid.NewGuid().ToString("N"));
        SameNamedNodeFiles(root);
        OlderGroupRevision(root);
        GodotPackagePreviewTests.RunWithDispatcher(UndoHistory(root), TimeSpan.FromMinutes(1));
        Console.WriteLine("Project archive checks passed.");
    }

    private static void SameNamedNodeFiles(string root)
    {
        var definitions = new List<GraphNodeDefinition>();
        var sources = new List<string>();
        foreach (var folder in new[] { "team-a", "team-b" })
        {
            var directory = Path.Combine(root, folder);
            Directory.CreateDirectory(directory);
            var path = Path.Combine(directory, "glow.json");
            File.WriteAllText(path, Definition(folder).ToJsonString());
            var loaded = GraphNodeDefinition.LoadDirectory(directory, out var warnings);
            Require(warnings.Count == 0 && loaded.Count == 1, "The fixture node definition did not load: " + string.Join("; ", warnings));
            definitions.Add(loaded[0]);
            sources.Add(path);
        }
        var nodes = definitions.Select(item => new GraphNodeSnapshot(Guid.NewGuid(), item.Kind, item.Name, 0, 0,
            item.PortType, item.PortCategory)).ToArray();
        var graph = new GraphSnapshot(nodes, []);
        var dependencies = ProjectDependencyCollector.Collect(graph);
        var archive = Path.Combine(root, "archive-nodes");
        var settings = "{\n  \"version\": 1\n}\n"u8.ToArray();
        var manifest = ProjectArchive.Export(archive, "Glow", [1], dependencies, _ => null, graph: graph, projectSettings: settings);
        Require(File.ReadAllBytes(Path.Combine(archive, "groups", ProjectSettingsFile.FileName)).AsSpan().SequenceEqual(settings) &&
                manifest.Files.Contains("groups/" + ProjectSettingsFile.FileName),
            "#216: the archive carries the project file (slots, shared names) in its group library.");
        var files = Directory.GetFiles(Path.Combine(archive, "nodes"), "*.json");
        Require(files.Length == 2, $"Two definitions named glow.json must both be archived ({files.Length} files).");
        foreach (var source in sources)
            Require(files.Any(file => File.ReadAllBytes(file).AsSpan().SequenceEqual(File.ReadAllBytes(source))),
                "An archived definition file lost its content: " + source);
        Require(manifest.NotCollected.All(item => !item.StartsWith("custom node", StringComparison.Ordinal)),
            "Both custom nodes were collected: " + string.Join("; ", manifest.NotCollected));
        Require(manifest.Files.Count(file => file.StartsWith("nodes/", StringComparison.Ordinal)) == 2,
            "The manifest lists both node files.");
    }

    private static void OlderGroupRevision(string root)
    {
        // A Spawnable group with a boundary input and output, linked at revision 1, then saved again as revision 2.
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var group = workspace.CreateNode(GraphNodeKind.SpawnableGroup);
        Require(workspace.EnterGraph(group), "Cannot enter the group.");
        var input = workspace.CreateNode(new GraphNodeKind("SpawnInputVector3"));
        var output = workspace.CreateNode(new GraphNodeKind("SpawnOutputVector3"));
        workspace.NavigateToGraph(0);
        group = workspace.GetNode(group.Id);
        var source = workspace.CreateNode(GraphNodeKind.FloatX3);
        var target = workspace.CreateNode(GraphNodeKind.FloatX3);
        Require(workspace.TryConnectNodes(source, group, out _, SpawnableGroupSchema.PortId(input.Id)) &&
                workspace.TryConnectNodes(group, target, out _, sourcePortId: SpawnableGroupSchema.OutputPortId(output.Id)),
            "Could not wire the group boundary.");
        var snapshot = workspace.CreateSnapshot();
        var library = new GroupAssetLibrary(Path.Combine(root, "library"));
        var child = snapshot.Nodes.Single(node => node.Id == group.Id).ChildGraph!;
        var asset = library.Create("Archived boundary", child);
        var linked = snapshot with { Nodes = snapshot.Nodes.Select(node => node.Id == group.Id
            ? node with { GroupAsset = new GroupAssetReference(asset.Id, asset.Revision, false) } : node).ToArray() };
        var updated = library.Save(asset.Id, asset.Revision, "Archived boundary v2", child);
        Require(updated.Revision == 2, "The group did not move to revision 2.");
        _ = new GroupCompilationResolver([library]).Resolve(linked); // compiles where it was made

        var dependencies = ProjectDependencyCollector.Collect(linked);
        var archive = Path.Combine(root, "archive-groups");
        var manifest = ProjectArchive.Export(archive, "Linked", [1], dependencies, library.Load, library.LoadRevision, linked);
        Require(manifest.NotCollected.Count == 0, "Everything was collected: " + string.Join("; ", manifest.NotCollected));
        // Another machine: only the archive's groups/ folder as the group library.
        var archived = new GroupAssetLibrary(Path.Combine(archive, "groups"));
        Require(archived.LoadAll(out var warnings).Single().Revision == 2 && warnings.Count == 0,
            "groups/ must be a group library holding the current revision: " + string.Join("; ", warnings));
        Require(archived.LoadRevision(asset.Id, 1).Revision == 1, "groups/ must hold the linked revision 1.");
        var resolved = new GroupCompilationResolver([archived]).Resolve(linked);
        Require(resolved.Nodes.Single(node => node.Id == group.Id).GroupAsset!.Revision == 2,
            "The archived project must compile against the archived group.");
    }

    // #466: the archive has the undo history, or not, as the user chooses; the open project keeps it.
    private static async Task UndoHistory(string root)
    {
        var model = new MainViewModel();
        try
        {
            var graph = model.ActiveDocument!.Workspace;
            for (var index = 0; index < 5; index++) graph.CreateNode(GraphNodeKind.FloatX3, index * 300, 900);
            foreach (var withHistory in new[] { true, false })
            {
                var folder = Path.Combine(root, "archive-history-" + withHistory);
                await model.ExportArchiveAsync(graph, folder, "Steps", withHistory);
                var file = File.ReadAllBytes(Path.Combine(folder, "Steps.lfxproj"));
                using var json = JsonDocument.Parse(file);
                Require((json.RootElement.TryGetProperty("History", out var history) && history.ValueKind == JsonValueKind.Object) == withHistory, $"Archive with history {withHistory}: the file says otherwise.");
                var loaded = await ProjectDocumentReader.LoadAsync(new MemoryStream(file), withHistory: true);
                Require(loaded.Graph.Nodes.Count == graph.CreateSnapshot().Nodes.Count, "The archived effect is complete.");
            }
            Require(graph.History.Undo(), "The open project keeps its undo history.");
        }
        finally { model.DisposeStorageFiles(); }
    }

    private static JsonObject Definition(string space) => new()
    {
        ["schemaVersion"] = 1, ["typeId"] = Guid.NewGuid().ToString("D"),
        ["namespace"] = "ArchiveTests" + space.Replace("-", ""), ["kind"] = "Glow_" + Guid.NewGuid().ToString("N"),
        ["name"] = "Glow " + space, ["group"] = "Archive",
        ["portType"] = "Float", ["portCategory"] = "Parameter",
        ["inputPorts"] = new JsonArray(new JsonObject { ["id"] = "a", ["name"] = "Value", ["portType"] = "Float" }),
        ["outputPorts"] = new JsonArray(new JsonObject { ["id"] = "value", ["name"] = "Value", ["portType"] = "Float" }),
        ["runtime"] = new JsonObject { ["kind"] = "custom", ["abiVersion"] = 1, ["execution"] = "parameter" }
    };

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
