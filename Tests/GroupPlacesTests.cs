using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Threading;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.Tests;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Panels;
using static ValueLogicTests;

/// <summary>#360 (docs/design/graph-group-inputs.md, part B): the nodes inside a Graph Group decide where it works, and its author can only narrow that.</summary>
internal static class GroupPlacesTests
{
    public static void Run()
    {
        VerifyWorkedOut();
        VerifyAuthor();
        VerifyNodeList();
        VerifyCompile();
        Console.WriteLine("Group places: worked out from the nodes, narrowed by the author, Node List, Inspector, MCP and compile errors passed.");
    }

    private static GraphSnapshot Of(params string[] kinds) => new([.. kinds.Select(kind => Node(kind))], []);

    private static void VerifyWorkedOut()
    {
        string Places(GraphSnapshot graph) => string.Join(" ", Enum.GetValues<NodePlace>().Where(place => GroupPlaces.IsUsable(graph, place)).Select(NodePlaces.Id));
        Require(Places(Of("GroupInputFloat", "Sin", "GroupOutputFloat")) == "effect spawnable emission cpuSpawn cpuUpdate gpuSpawn gpuUpdate cpuRender gpuRender customTopology pointAttributes field localField previewMotion", "Maths works in every graph of numbers: " + Places(Of("Sin")));
        Require(Places(Of("CpuParticleAge")) == "cpuSpawn cpuUpdate gpuSpawn gpuUpdate", "A particle's Age keeps a group in the stages.");
        Require(Places(Of("Variable")) == "effect spawnable emission cpuUpdate gpuUpdate", "A Variable keeps a group out of Spawn: " + Places(Of("Variable")));
        Require(Places(Of("RenderParticle")) == "cpuRender gpuRender", "Render Particle keeps a group in Render Graphs: " + Places(Of("RenderParticle")));
        Require(Places(Of("CpuParticleAge", "RenderParticle")) == "", "Two nodes without a place in common work nowhere.");
        // A group inside counts too, and a Signal keeps a group out of a graph that has none.
        var inner = Node("GraphGroup") with { ChildGraph = Of("CpuParticleAge") };
        Require(Places(new([inner, Node("Sin")], [])) == "cpuSpawn cpuUpdate gpuSpawn gpuUpdate", "The nodes of a group inside a group count.");
        Require(!GroupPlaces.IsUsable(Of("GroupInputSignal"), NodePlace.CpuRender) && GroupPlaces.IsUsable(Of("GroupInputSignal"), NodePlace.CpuUpdate), "A Signal pin keeps a group out of Render Graphs.");
        Require(GroupPlaces.Problem(Of("Sin", "CpuParticleAge"), NodePlace.Effect)!.Node.Kind.Value == "CpuParticleAge", "The node that does not fit is named.");
    }

    private static GraphWorkspaceViewModel WithGroup(out GraphNodeViewModel group, params string[] kinds)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(new([Node("GraphGroup") with { ChildGraph = Of(kinds) }], []));
        group = graph.Nodes.Single();
        graph.SelectNode(group);
        return graph;
    }

    private static void VerifyAuthor()
    {
        var graph = WithGroup(out var group, "Sin");
        var id = group.Id;
        IReadOnlyList<string>? Stored() => graph.GetNode(id).ChildGraph!.GroupPlaces;
        graph.SetGroupPlaces(group, [NodePlace.Effect, NodePlace.CpuUpdate, NodePlace.Topology]);
        Require(Stored()!.SequenceEqual(["effect", "cpuUpdate"]), "Only places where the group works can be chosen.");
        Require(graph.History.Undo() && Stored() is null && graph.History.Redo() && Stored()!.Count == 2, "Undo and redo of the choice.");
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            stream.Position = 0;
            var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
            Require(SavedGraph.Same(graph.CreateSnapshot(), loaded) && loaded.Nodes.Single().ChildGraph!.GroupPlaces!.Count == 2, "The choice survives save and load.");
        }
        // Editing inside keeps the choice.
        Require(graph.EnterGraph(graph.GetNode(id)), "The group opens.");
        graph.CreateNode(Kind("Cos"));
        graph.NavigateToGraph(0);
        Require(Stored()!.Count == 2, "An edit inside the group keeps the choice.");
        var refused = false;
        try { graph.SetGroupPlaces(graph.GetNode(id), [NodePlace.Topology]); } catch (ArgumentException) { refused = true; }
        Require(refused, "A group that is usable nowhere is refused.");
        graph.SetGroupPlaces(graph.GetNode(id), Enum.GetValues<NodePlace>());
        Require(Stored() is null, "Every place chosen is no choice: what is added inside later decides again.");

        // The Inspector: a place where the group does not work cannot be chosen and says why.
        graph = WithGroup(out group, "CpuParticleAge");
        id = group.Id;
        var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
        var window = new Window { Width = 500, Height = 700, Content = new NodePropertiesView { DataContext = pane }, ShowActivated = false };
        window.Show();
        try
        {
            Dispatcher.UIThread.RunJobs();
            GroupPlaceItem Item(NodePlace place) => pane.GroupPlaceItems.Single(item => item.Place == place);
            Require(pane.HasGroupPlaces && Item(NodePlace.CpuSpawn) is { IsChosen: true, CanChoose: true, Reason: null } &&
                Item(NodePlace.Effect) is { IsChosen: false, CanChoose: false } effect && effect.Reason!.Contains(graph.GetNode(id).ChildGraph!.Nodes.Single().Name), "The Inspector shows the places and the node that decides.");
            Item(NodePlace.CpuSpawn).IsChosen = false;
            Require(Stored()!.SequenceEqual(["cpuUpdate", "gpuSpawn", "gpuUpdate"]) && !Item(NodePlace.CpuSpawn).IsChosen, "Unchecking a place narrows the group.");
            foreach (var place in new[] { NodePlace.GpuSpawn, NodePlace.GpuUpdate, NodePlace.CpuUpdate }) Item(place).IsChosen = false;
            Require(Stored()!.SequenceEqual(["cpuUpdate"]), "The last place stays.");
        }
        finally { window.Close(); }

        // MCP reads and sets the same.
        using var read = JsonDocument.Parse(Wait(LiberaFxMcpTools.SetGroupPlaces(new ActiveGraphProvider(graph), id.ToString())));
        var row = read.RootElement.EnumerateArray().Single(item => item.GetProperty("place").GetString() == "cpuSpawn");
        Require(row.GetProperty("works").GetBoolean() && !row.GetProperty("allowed").GetBoolean(), "MCP says where a group works and what its author allows.");
        Wait(LiberaFxMcpTools.SetGroupPlaces(new ActiveGraphProvider(graph), id.ToString(), []));
        Require(Stored() is null, "MCP allows every place again.");
        foreach (var bad in new string[][] { [], ["nowhere"], ["effect", "effect"] })
        {
            refused = false;
            try { GraphValidator.Validate(new([Node("GraphGroup") with { ChildGraph = Of("Sin") with { GroupPlaces = bad } }], [])); } catch (InvalidDataException) { refused = true; }
            Require(refused, "A file with the places [" + string.Join(", ", bad) + "] is refused.");
        }
    }

    private static string Wait(Task<string> task)
    {
        while (!task.IsCompleted) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(1); }
        return task.GetAwaiter().GetResult();
    }

    private static void VerifyNodeList()
    {
        using var catalog = new GroupAssetCatalog(new TeamProfilesService(Path.Combine(Path.GetTempPath(), $"lfx-group-places-{Guid.NewGuid():N}.json")));
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager(), catalog);
        var particle = graph.CreateNode(Kind("CpuParticle"));
        GroupAsset Module(Func<GraphSnapshot, bool> match) => catalog.Assets.First(asset => match(asset.Graph));
        var update = Module(content => GroupPlaces.IsUsable(content, NodePlace.CpuUpdate) && !GroupPlaces.IsUsable(content, NodePlace.Effect));
        bool Offered() => NodeCatalogViewModel.BuildEntries(graph, catalog, null).Single(entry => entry.GroupAssetId == update.Id).CanCreate;
        Require(!Offered(), $"The Effect Graph does not offer {update.Name}.");
        var reason = "";
        try { graph.CreateGroupAssetNode(update.Id, 0, 0); } catch (InvalidOperationException error) { reason = error.Message; }
        Require(reason.Contains(GroupPlaces.Problem(update.Graph, NodePlace.Effect)!.Node.Name), "Placing it there names the node inside: " + reason);
        graph.EnterGraph(particle);
        graph.EnterGraph(graph.Nodes.Single(node => node.Definition.TypeName == "CpuParticleUpdate"));
        Require(Offered(), $"The Update stage offers {update.Name}.");
        graph.CreateGroupAssetNode(update.Id, 0, 0);
        // No module that ships is without a place.
        foreach (var asset in catalog.Assets)
            Require(Enum.GetValues<NodePlace>().Any(place => GroupPlaces.IsUsable(asset.Graph, place)), $"{asset.Name} is usable nowhere.");
    }

    private static void VerifyCompile()
    {
        var group = Node("GraphGroup") with { ChildGraph = Of("Sin") with { GroupPlaces = ["cpuUpdate"] } };
        var message = "";
        try { SpawnableGroupPackage.Compile(new([group], [])); } catch (InvalidDataException error) { message = error.Message; }
        Require(message.Contains("Update stage of a CPU particle", StringComparison.Ordinal) && message.Contains(group.Id.ToString("D")), "The compile error says where the group may be used: " + message);
        SpawnableGroupPackage.Compile(new([group with { ChildGraph = Of("Sin") with { GroupPlaces = ["effect"] } }], []));
    }
}
