using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;

// #117 (docs/design/missing-assets.md): a missing asset keeps its reference through load, edit and save; the editor
// lists it (Inspector, Problems, MCP); it can be reassigned in one place or for every use, each one undo step.
internal static class MissingAssetTests
{
    private const string Gone = "/Game/Meshes/Gone.Gone";
    private const string Replacement = "/Game/Meshes/New.New";

    private static EngineAsset Model(string path) => new(path, Path.GetFileName(path), "model", "Unreal",
        Materials: [new(0, "/Game/Materials/M.M", "M", [new("Albedo", "texture", JsonSerializer.SerializeToElement("/Game/Textures/T.T"))])]);

    public static void Run()
    {
        VerifyPresence();
        EngineAssetPresence.Shared.Forget();
        EngineAssetPresence.Shared.Record(Gone, false); // what a connected engine answers for a path it does not have
        var main = new MainViewModel();
        try { VerifyDocument(main); }
        finally { EngineAssetPresence.Shared.Forget(); }
        Console.WriteLine("Missing assets: presence, round trip, Inspector and Problems, reassign one place and all uses (one undo step each), engine records and MCP passed.");
    }

    private static void VerifyPresence()
    {
        var file = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!, "present-" + Guid.NewGuid().ToString("N") + ".png");
        File.WriteAllBytes(file, [0]);
        Require(MissingAssets.Presence(file) == AssetPresence.Present &&
                MissingAssets.Presence(file + ".gone") == AssetPresence.Missing &&
                MissingAssets.Presence("builtin:white") == AssetPresence.Present &&
                MissingAssets.Presence("addressable:future/asset") == AssetPresence.Unverified &&
                MissingAssets.Presence("/Game/Unasked.Unasked", _ => null) == AssetPresence.Unverified &&
                MissingAssets.Presence("/Game/Here.Here", _ => true) == AssetPresence.Present,
            "Local files are checked on disk, engine paths by the engine's answer, unknown schemes stay unverified.");
        var unreal = EngineTargets.Require("Unreal");
        var unity = EngineTargets.Require("Unity");
        var godot = EngineTargets.Require("Godot");
        Require(EngineAssetPresence.MayHold(unreal, "/Game/A.A") && !EngineAssetPresence.MayHold(unity, "/Game/A.A") &&
                EngineAssetPresence.MayHold(unity, "Assets/A.png") && EngineAssetPresence.MayHold(godot, "res://a.png") &&
                !EngineAssetPresence.MayHold(unreal, "res://a.png"),
            "Only an engine that could hold a path is asked about it.");
    }

    private static void VerifyDocument(MainViewModel main)
    {
        // The same missing model at the root, in a Group and in a Spawnable Group.
        var graph = main.RequireGraph();
        var root = RenderNodeAuthoring.CreateModel(graph, Model(Gone));
        var group = graph.CreateNode(GraphNodeKind.GraphGroup);
        Require(graph.EnterGraph(group), "Enter the Group.");
        var nested = RenderNodeAuthoring.CreateModel(graph, Model(Gone), 4800, 3200);
        graph.NavigateToGraph(0);
        var spawn = graph.CreateNode(GraphNodeKind.SpawnableGroup);
        Require(graph.EnterGraph(spawn), "Enter the Spawnable Group.");
        RenderNodeAuthoring.CreateModel(graph, Model(Gone));
        graph.NavigateToGraph(0);
        // Recorded per engine (#97): Unreal records the path, Unity its own reference.
        var target = ResourceAssignment.TargetForParameter(root, "assetPath")!;
        ResourceAssignment.Assign(graph, root, Model(Gone), target, new EngineProjectIdentity("Unreal", Guid.NewGuid()));
        var unity = new OpaqueBinding("unity.asset-guid-local-id.v1", "0123456789abcdef0123456789abcdef:1");
        graph.EditResourceIdentityDocument(document => EngineResourceBindings.Record(document, root.Id, [], "assetPath", "model",
            "Gone", new EngineProjectIdentity("Unity", Guid.NewGuid()), unity), "Record Unity");

        var missing = MissingAssets.Missing(graph.CreateSnapshot());
        var uses = missing.Single(item => item.Path == Gone).Uses;
        Require(missing.Count == 1 && uses.Count == 3 && uses.Any(use => use.Scope.Count == 0 && use.NodeId == root.Id) &&
                uses.Any(use => use.Scope.SequenceEqual([group.Id]) && use.NodeId == nested.Id) &&
                uses.Any(use => use.Scope.SequenceEqual([spawn.Id])) && uses.All(use => use.Slot == "assetPath"),
            "The missing model is listed once with its uses at the root, in the Group and in the Spawnable Group.");
        Require(MissingAssets.List(graph.CreateSnapshot()).Any(item => item.Path == "/Game/Materials/M.M" && item.Presence == AssetPresence.Unverified),
            "An engine path nobody answered for is unverified, not missing.");

        // The editor shows it: Problems (node and owners) and the Inspector row with its path.
        Require(graph.TypeProblems.Any(problem => problem.Node.Id == root.Id && problem.Message.Contains(Gone)) &&
                graph.TypeProblems.Any(problem => problem.Node.Id == group.Id) &&
                graph.TypeProblems.Any(problem => problem.Node.Id == spawn.Id),
            "Problems lists the node and the groups that hold a missing asset: " +
            string.Join(" | ", graph.TypeProblems.Select(problem => problem.Message)));
        var current = graph.Nodes.Single(node => node.Id == root.Id);
        var editor = new NodeParameterEditorViewModel(graph, current, current.Definition.Parameters.Single(item => item.Id == "assetPath"),
            assetBrowser: main.AssetBrowser);
        Require(editor.IsMissingAsset && editor.MissingAssetText.Contains(Gone), "The Inspector shows the missing path.");
        editor.Dispose();

        // Load → save keeps the reference exactly as authored.
        var saved = Save(graph);
        var loaded = ProjectDocumentReader.LoadAsync(new MemoryStream(saved)).GetAwaiter().GetResult();
        var reopened = new GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager());
        reopened.InitializeFromSnapshot(loaded.Graph);
        var again = ProjectDocumentReader.LoadAsync(new MemoryStream(Save(reopened))).GetAwaiter().GetResult();
        Require(GraphSnapshot.ContentEquals(loaded.Graph, again.Graph) &&
                MissingAssets.Missing(again.Graph).Single().Uses.Count == 3,
            "Opening and saving keep a missing reference exactly as authored.");

        // One place: only the nested node, one undo step.
        Require(graph.ReassignAsset(Gone, Replacement, nested.Id, [group.Id]) == 1 &&
                MissingAssets.Missing(graph.CreateSnapshot()).Single().Uses.Count == 2, "Reassign changes one place.");
        graph.History.Undo();
        Require(MissingAssets.Missing(graph.CreateSnapshot()).Single().Uses.Count == 3, "Reassigning one place is one undo step.");

        // All uses through MCP: the whole document, Group and Spawnable included; Unreal's record follows, Unity's stays.
        var graphs = new ActiveGraphProvider(graph);
        var listed = JsonDocument.Parse(Run(MissingAssetMcpTools.List(graphs, main.PreviewAssets))).RootElement;
        Require(listed.GetProperty("references").EnumerateArray().Single().GetProperty("path").GetString() == Gone,
            "libera_missing_assets lists the missing path.");
        var result = JsonDocument.Parse(Run(MissingAssetMcpTools.Reassign(graphs, Gone, Replacement))).RootElement;
        var after = graph.CreateSnapshot();
        Require(result.GetProperty("replaced").GetInt32() >= 3 && MissingAssets.Missing(after).Count == 0 &&
                !JsonSerializer.Serialize(after).Contains(Gone, StringComparison.Ordinal) &&
                MissingAssets.List(after, _ => null).Single(item => item.Path == Replacement).Uses.Count == 3,
            "Reassign all replaces every use in the document.");
        var bindings = graph.ResourceIdentities!.ResourceBindings;
        Require(bindings.Single(item => item.Project.Engine == "Unreal").Binding.Value == Replacement &&
                bindings.Single(item => item.Project.Engine == "Unity").Binding == unity,
            "A recorded path follows the reassign; an engine's own reference stays.");
        graph.History.Undo();
        var undone = graph.CreateSnapshot();
        Require(MissingAssets.Missing(undone).Single().Uses.Count == 3 &&
                graph.ResourceIdentities!.ResourceBindings.Single(item => item.Project.Engine == "Unreal").Binding.Value == Gone,
            "Reassigning all uses is one undo step.");

        // A pick from an engine that records its own reference replaces that record too.
        var picked = new OpaqueBinding("unity.asset-guid-local-id.v1", "fedcba9876543210fedcba9876543210:1");
        graph.ReassignAsset(Gone, Replacement, picked: ("Unity", picked));
        Require(graph.ResourceIdentities!.ResourceBindings.Single(item => item.Project.Engine == "Unity").Binding == picked,
            "The picked engine reference is recorded for the reassigned slots.");
        try { graph.ReassignAsset(Gone, Replacement); throw new InvalidOperationException("A path nobody uses must be refused."); }
        catch (InvalidOperationException ex) when (ex.Message.Contains(Gone)) { }
        try { graph.ReassignAsset(Replacement, "not a path"); throw new InvalidOperationException("Only an engine path can be assigned."); }
        catch (ArgumentException) { }
    }

    private static byte[] Save(GraphWorkspaceViewModel graph)
    {
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        return stream.ToArray();
    }

    private static string Run(Task<string> task)
    {
        Dispatcher.UIThread.RunJobs();
        return task.GetAwaiter().GetResult();
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
