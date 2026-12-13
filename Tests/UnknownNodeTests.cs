using System.Text.Json;
using System.Text.Json.Nodes;
using Avalonia.Controls;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

// #117: a node whose definition is missing opens as an unknown node, is kept whole on save, blocks only export,
// and can be replaced by an installed type (ports by id or name, unmatched wires reported).
internal static class UnknownNodeTests
{
    private const string MissingKind = "Acme.GlowBoost";

    public static void Run()
    {
        // Author Float → Add(a) → Output Property, save, then turn the Float into a type nobody has installed.
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var source = workspace.CreateNode(GraphNodeKind.Float);
        var add = workspace.CreateNode(new GraphNodeKind("Add"));
        var output = workspace.CreateNode(GraphNodeKind.OutputProperty);
        Require(workspace.TryConnectNodes(source, add, out _, "a") &&
                workspace.TryConnectNodes(add, output, out _, "value"), "Authoring the source graph connects.");
        var floatDefinition = GraphNodeDefinition.Find(GraphNodeKind.Float)!;
        var savedParameters = workspace.CreateSnapshot().Nodes.Single(node => node.Id == source.Id).Parameters;
        using var saved = new MemoryStream();
        new ProjectFileService().SaveAsync(saved, workspace).GetAwaiter().GetResult();
        // Rename the type everywhere (graph and history) the way a missing custom node would look.
        var text = System.Text.Encoding.UTF8.GetString(saved.ToArray())
            .Replace($"\"Kind\": \"{floatDefinition.Kind.Value}\"", $"\"Kind\": \"{MissingKind}\"")
            .Replace($"\"Kind\":\"{floatDefinition.Kind.Value}\"", $"\"Kind\":\"{MissingKind}\"");
        var bytes = System.Text.Encoding.UTF8.GetBytes(text);

        var loaded = ProjectDocumentReader.LoadAsync(new MemoryStream(bytes)).GetAwaiter().GetResult();
        var unknown = loaded.Graph.Nodes.Single(node => node.Kind.Value == MissingKind);
        Require(UnknownNodes.IsUnknown(unknown.Kind), "A missing definition opens as an unknown node.");
        Require(JsonSerializer.Serialize(unknown.Parameters) == JsonSerializer.Serialize(savedParameters) &&
                loaded.Graph.Connections.Count == 2, "The unknown node keeps its parameters and wiring.");
        var definition = GraphNodeDefinition.Find(unknown.Kind)!;
        Require(definition.OutputPorts is null && definition.PortType == "Float",
            "Unknown node ports are rebuilt from the wiring and typed from the known end.");

        var reopened = new GraphWorkspaceViewModel(new UndoRedoManager());
        reopened.InitializeFromSnapshot(loaded.Graph);
        var view = reopened.Nodes.Single(node => node.Id == unknown.Id);
        Require(view.IsUnknownNode && view.UnknownNodeText.Contains(MissingKind), "The editor marks the node with its original type.");
        var nodeControl = new GraphNodeView { DataContext = view };
        var host = new Window { Width = 420, Height = 320, Content = nodeControl };
        try
        {
            host.Show();
            Dispatcher.UIThread.RunJobs();
            var unknownPanel = nodeControl.FindControl<Border>("UnknownNodePanel");
            Require(unknownPanel is { IsVisible: true }, "GraphNodeView must show UnknownNodePanel for an unknown node.");
        }
        finally
        {
            if (host.IsVisible) host.Close();
        }
        using var resaved = new MemoryStream();
        new ProjectFileService().SaveAsync(resaved, reopened).GetAwaiter().GetResult();
        var again = ProjectDocumentReader.LoadAsync(new MemoryStream(resaved.ToArray())).GetAwaiter().GetResult();
        Require(GraphSnapshot.ContentEquals(loaded.Graph, again.Graph), "Saving an unknown node loses nothing.");
        // #117 dependencies: the save records the missing custom node; opening reports it; an archive lists it.
        Require(again.Dependencies is { } deps && deps.CustomNodes.Any(item => item.Kind == MissingKind) &&
                deps.ProjectFormatVersion == ProjectDocumentReader.CurrentFormatVersion && deps.ToolVersion.Length > 0,
            "The project records its custom node dependencies.");
        var issues = ProjectDependencyCollector.Check(again.Dependencies, _ => null);
        Require(issues.Any(issue => issue.Contains(MissingKind)), "Opening reports the missing custom node: " + string.Join(" | ", issues));
        var archive = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!, "archive-" + Guid.NewGuid().ToString("N"));
        var manifest = ProjectArchive.Export(archive, "Glow", resaved.ToArray(), again.Dependencies!, _ => null);
        Require(File.Exists(Path.Combine(archive, "Glow.lfxproj")) && File.Exists(Path.Combine(archive, ProjectArchive.ManifestName)) &&
                manifest.NotCollected.Any(item => item.Contains(MissingKind)) && ProjectArchive.Read(archive)?.Project == "Glow.lfxproj",
            "The archive holds the project and its manifest and lists what it could not collect.");
        try { ProjectArchive.Export(archive, "Glow", resaved.ToArray(), again.Dependencies!, _ => null); throw new InvalidOperationException("An archive must go to an empty folder."); }
        catch (IOException) { }

        try
        {
            SpawnableGroupPackage.Compile(loaded.Graph);
            throw new InvalidOperationException("Export must refuse an effect with unknown nodes.");
        }
        catch (InvalidDataException ex) when (ex.Message.Contains("unknown node", StringComparison.OrdinalIgnoreCase) &&
                                              ex.Message.Contains(MissingKind))
        {
        }

        var dropped = reopened.ReplaceUnknownNode(view, GraphNodeKind.Float);
        var replaced = reopened.CreateSnapshot();
        var node2 = replaced.Nodes.Single(node => node.Id == unknown.Id);
        Require(node2.Kind == floatDefinition.Kind && dropped.Count == 0 && replaced.Connections.Count == 2 &&
                node2.Parameters?.Select(parameter => parameter.Id).SequenceEqual(floatDefinition.Parameters.Select(item => item.Id)) == true,
            "Replacing maps the wires and gives the new type its parameters.");
        UnknownNodes.RequireNone(replaced);
        reopened.History.Undo();
        Require(reopened.Nodes.Single(node => node.Id == unknown.Id).IsUnknownNode, "Replace is one undoable edit.");
        var age = reopened.ReplaceUnknownNode(reopened.Nodes.Single(node => node.Id == unknown.Id), new GraphNodeKind("InstanceAge"));
        Require(age.Count == 1 && age[0].SourceNodeId == unknown.Id && reopened.CreateSnapshot().Connections.Count == 1,
            "A wire that finds no port is reported and removed, not silently rewired.");
        Console.WriteLine("Unknown node load, save, export guard and replace passed.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
