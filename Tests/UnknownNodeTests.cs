using System.Text.Json;
using System.Text.Json.Nodes;
using Avalonia.Controls;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Gpu;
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
        Require(workspace.EnterLocalTopologyGraph([]) && workspace.EnterLayer(GraphLayer.Effect), "The effect has a graph that the canvas does not show.");
        var floatDefinition = GraphNodeDefinition.Find(GraphNodeKind.Float)!;
        using var saved = new MemoryStream();
        new ProjectFileService().SaveAsync(saved, workspace).GetAwaiter().GetResult();
        // Another call in its line, the way a missing custom node would look.
        var line = workspace.Lines!.Names[source.Id];
        var text = System.Text.Encoding.UTF8.GetString(saved.ToArray())
            .Replace($"{line} = scalar()\"", $"{line} = {MissingKind}(value: 0)\"", StringComparison.Ordinal);
        Require(text.Contains(MissingKind, StringComparison.Ordinal), "The line of the Float is not found: " + text);
        var bytes = System.Text.Encoding.UTF8.GetBytes(text);

        var loaded = ProjectDocumentReader.LoadAsync(new MemoryStream(bytes)).GetAwaiter().GetResult();
        var unknown = loaded.Graph.Nodes.Single(node => node.Kind.Value == MissingKind);
        Require(UnknownNodes.IsUnknown(unknown.Kind), "A missing definition opens as an unknown node.");
        Require(unknown.Parameters!.Single() is { Id: "value" } kept && kept.Value.GetDouble() == 0 &&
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
            var unknownPanel = nodeControl.Part<Border>("UnknownNodePanel");
            Require(unknownPanel is { IsVisible: true }, "GraphNodeView must show UnknownNodePanel for an unknown node.");
        }
        finally
        {
            if (host.IsVisible) host.Close();
        }
        using var resaved = new MemoryStream();
        new ProjectFileService().SaveAsync(resaved, reopened).GetAwaiter().GetResult();
        var again = ProjectDocumentReader.LoadAsync(new MemoryStream(resaved.ToArray())).GetAwaiter().GetResult();
        Require(SavedGraph.Same(loaded.Graph, again.Graph), "Saving an unknown node loses nothing.");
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
        Require(GraphLayers.LocalTopology(replaced) is not null, "Replacing a node keeps the Local Topology graph (#603).");
        reopened.History.Undo();
        Require(reopened.Nodes.Single(node => node.Id == unknown.Id).IsUnknownNode, "Replace is one undoable edit.");
        var age = reopened.ReplaceUnknownNode(reopened.Nodes.Single(node => node.Id == unknown.Id), new GraphNodeKind("InstanceAge"));
        Require(age.Count == 1 && age[0].SourceNodeId == unknown.Id && reopened.CreateSnapshot().Connections.Count == 1,
            "A wire that finds no port is reported and removed, not silently rewired.");
        Console.WriteLine("Unknown node load, save, export guard and replace passed.");
        MissingGpuOperator();
        GameCodeMark();
    }

    // #328: the card of a node that runs C++ of the game says so in a line; another node's card does not.
    private static void GameCodeMark()
    {
        var examples = LiberaFx.Tests.CustomNodeCompilationTests.FindExampleDirectory();
        var profiles = new TeamProfilesService(Path.Combine(AppDataDirectory.Root, "game-code-mark-profiles.json"));
        Require(profiles.Save(profiles.Active.Id, "C++ nodes", "", examples), profiles.Status);
        using var catalog = new NodeDefinitionCatalog(profiles);
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager(), nodeDefinitions: catalog);
        var own = workspace.CreateNode(GraphNodeDefinition.All.Single(definition => definition.Name == "Custom Scale").Kind);
        var other = workspace.CreateNode(new GraphNodeKind("Add"));
        var cards = new StackPanel { Spacing = 12, Children = { new GraphNodeView { DataContext = own }, new GraphNodeView { DataContext = other } } };
        var window = new Window { Width = 420, Height = 420, Content = cards };
        try
        {
            window.Show();
            Dispatcher.UIThread.RunJobs();
            var mark = ((GraphNodeView)cards.Children[0]).Part<TextBlock>("GameCodeMark");
            Require(mark is { IsVisible: true, Text.Length: > 0 } && !own.HasDiagnostics, "The card of a C++ node has its line and no red frame.");
            Require(!other.RunsGameCode, "The card of another node has none.");
            using var picture = new Avalonia.Media.Imaging.RenderTargetBitmap(new(420, 420));
            picture.Render(window);
            picture.Save(Path.Combine(AppDataDirectory.Root, "game-code-mark.png"), Avalonia.Media.Imaging.PngBitmapEncoderOptions.Default);
        }
        finally { window.Close(); }
    }

    public const string MissingOperator = "studio.nodes.fx/Pulse";

    /// <summary>An effect whose GPU Particle has a node "pulse" of a node pack that is not installed. Plain: the node as the editor makes it, one wire and no settings.</summary>
    public static GraphSnapshot WithMissingGpuOperator(out Guid particle, bool plain = false)
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var gpu = GpuParticleEditorService.Create(workspace);
        particle = gpu.Id;
        GpuNode Node(string id, GpuOp op, GpuType type, params string[] inputs) => new() { Id = id, Op = op, Type = type, Inputs = [.. inputs] };
        var update = GpuParticleEditorService.ReadProgram(workspace.CreateSnapshot().Nodes.Single(node => node.Id == gpu.Id)).Kernels.Single(kernel => kernel.Id == "update");
        GpuParticleEditorService.Apply(workspace, gpu.Id, [
            .. update.Writes.Select(write => new GpuEdit { Action = "write-remove", KernelId = "update", NodeId = write.Id }),
            .. Enumerable.Reverse(update.Nodes).Select(node => new GpuEdit { Action = "remove", KernelId = "update", NodeId = node.Id }),
            new() { Action = "add", KernelId = "update", Node = Node("age", GpuOp.ReadAttribute, GpuType.Float) with { Attribute = "Age" } },
            new() { Action = "add", KernelId = "update", Node = Node("slower", GpuOp.Frac, GpuType.Float, "age") },
            new() { Action = "add", KernelId = "update", Node = Node("pulse", GpuOp.Sin, GpuType.Float, "slower") },
            new() { Action = "add", KernelId = "update", Node = Node("limit", GpuOp.Saturate, GpuType.Float, "pulse") },
            new() { Action = "write", KernelId = "update", Write = new("turn", "Rotation", "limit") }
        ], requireValid: true);
        var graph = workspace.CreateSnapshot();
        var card = graph.Nodes.Single(node => node.Id == gpu.Id);
        var state = JsonNode.Parse(card.Parameters!.Single(item => item.Id == GpuParticleEditorService.ParameterId).Value.GetRawText())!;
        foreach (var node in Objects(state).Where(item => item["id"] is JsonValue id && id.ToString() == "pulse" && item["op"] is not null).ToArray())
        {
            node["op"] = MissingOperator;
            if (plain) continue;
            // Settings no built-in operator could have: only the pack knows what they mean.
            node["inputs"] = new JsonArray("slower", "", "age", "", "", "slower");
            node["value"] = new JsonArray(0.1, 2, -3.5e-7, 4, 5, 6);
            node["componentIndex"] = 9;
            node["resource"] = "a setting";
        }
        return graph with { Nodes = [.. graph.Nodes.Select(node => node != card ? node : card with
            { Parameters = [.. card.Parameters!.Select(item => item.Id == GpuParticleEditorService.ParameterId ? item with { Value = JsonSerializer.SerializeToElement(state) } : item)] })] };
    }

    /// <summary>The file of an effect with a GPU particle whose Update has the card of a node pack's operator Pulse.</summary>
    public static byte[] WithPackNode()
    {
        var graph = NodePackSampleTests.Load(File.ReadAllBytes(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Samples", "NodePack.Studio", "effects", "Pulse.lfxproj")));
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph with { Nodes = [.. graph.Nodes.Where(node => RunsOnSetting.IsOnGpu(node))] });
        using var saved = new MemoryStream();
        new ProjectFileService().SaveAsync(saved, workspace).GetAwaiter().GetResult();
        return saved.ToArray();
    }

    private static IEnumerable<JsonObject> Objects(JsonNode? node) => node switch
    {
        JsonObject item => item.SelectMany(pair => Objects(pair.Value)).Prepend(item),
        JsonArray items => items.SelectMany(Objects),
        _ => []
    };

    private static void MissingNodeCard()
    {
        // The card in the Update graph of a particle on the GPU, in both languages.
        var levels = new GraphWorkspaceViewModel(new UndoRedoManager());
        levels.InitializeFromSnapshot(NodePackSampleTests.Load(WithPackNode()));
        foreach (var name in new[] { "Pulse (GPU)", "Update" }) Require(levels.EnterGraph(levels.Nodes.Single(node => node.Name == name)), "Open " + name);
        var card = levels.Nodes.Single(node => node.IsUnknownNode);
        var window = new Window { Content = new GraphNodeView { DataContext = card }, Width = 420, Height = 420, ShowActivated = false };
        var texts = LocalizationService.Shared;
        var language = texts.SelectedLanguage;
        try
        {
            window.Show();
            foreach (var (id, missing) in new[] { ("en", "not installed"), ("ja", "入っていません") })
            {
                texts.SelectedLanguage = texts.Languages.Single(item => item.Id == id);
                Dispatcher.UIThread.RunJobs();
                var lines = Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(window).OfType<TextBlock>().Where(item => item.IsEffectivelyVisible).Select(item => item.Text ?? "").ToArray();
                Require(lines.Any(line => line.Contains("studio.nodes.fx") && line.Contains(missing)), $"The card names the missing pack ({id}): " + string.Join(" | ", lines));
            }
            levels.SelectNode(card);
            Require(levels.CreateSelectionSnapshot() is { Nodes: [{ } copy] } && copy.Kind == card.BaseDefinition.Kind && copy.Parameters?.Count == card.Parameters?.Count, "Copy keeps it.");
        }
        finally
        {
            texts.SelectedLanguage = language;
            window.Close();
        }
    }

    // #320: an operator of a node pack that is not installed is kept in the same way.
    private static void MissingGpuOperator()
    {
        static string Saved(GraphSnapshot graph, Guid particle)
        {
            var state = graph.Nodes.Single(node => node.Id == particle).Parameters!.Single(item => item.Id == GpuParticleEditorService.ParameterId).Value;
            var update = state.GetProperty("program").GetProperty("kernels").EnumerateArray().Single(kernel => kernel.GetProperty("id").GetString() == "update");
            return update.GetProperty("nodes").EnumerateArray().Single(node => node.GetProperty("id").GetString() == "pulse").GetRawText() +
                string.Concat(update.GetProperty("nodes").EnumerateArray().Single(node => node.GetProperty("id").GetString() == "limit").GetProperty("inputs").GetRawText());
        }
        static string Compact(string text) => string.Concat(text.Where(c => !char.IsWhiteSpace(c)));
        var graph = WithMissingGpuOperator(out var particle);
        var original = Compact(Saved(graph, particle));
        Require(original.Contains(MissingOperator) && original.Contains("-3.5E-07", StringComparison.OrdinalIgnoreCase), "The missing operator opens: " + original);

        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        GraphSnapshot Reopened()
        {
            var again = new GraphWorkspaceViewModel(new UndoRedoManager());
            again.InitializeFromSnapshot(workspace.CreateSnapshot());
            return again.CreateSnapshot();
        }
        Require(Compact(Saved(Reopened(), particle)) == original, "Saving without an edit keeps the node.");
        GpuParticleEditorService.Apply(workspace, particle, [
            new() { Action = "add", KernelId = "update", Node = new() { Id = "extra", Op = GpuOp.Constant, Type = GpuType.Float, Value = [1] } },
            new() { Action = "move", KernelId = "update", NodeId = "pulse", Position = new(300, 200) }]);
        Require(Compact(Saved(Reopened(), particle)) == original, "Editing other nodes and saving keeps every byte of the node and its wires: " + Compact(Saved(Reopened(), particle)));

        var view = new GpuWorkspaceView();
        var window = new Window { Content = view, Width = 1200, Height = 800, ShowActivated = false };
        try
        {
            view.Open(workspace, particle);
            window.Show();
            Dispatcher.UIThread.RunJobs();
            var vm = view.Workspace!;
            vm.EnterKernel("update");
            Dispatcher.UIThread.RunJobs();
            var panels = Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(view).OfType<Border>().Where(item => item.Name == "MissingOperatorPanel").ToArray();
            Require(panels.Length == 1 && panels[0].Child is TextBlock label && label.Text!.Contains(MissingOperator), "The GPU graph marks the node with its operator.");
            Require(vm.Diagnostics.Any(item => item.Code == "MissingOperator" && item.NodeId == "pulse" && item.Message.Contains("needs node pack 'studio.nodes.fx', which is not installed")),
                "The GPU Particle reports the pack.");
            Require(!vm.TryCompile(out _) && vm.Status.Contains("studio.nodes.fx"), "It does not compile: " + vm.Status);
            var texts = LocalizationService.Shared;
            var language = texts.SelectedLanguage;
            try
            {
                texts.SelectedLanguage = texts.Languages.Single(item => item.Id == "ja");
                view.Open(workspace, particle);
                view.Workspace!.EnterKernel("update");
                Dispatcher.UIThread.RunJobs();
                var lines = Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(view).OfType<TextBlock>().Select(item => item.Text ?? "").Where(line => line.Contains("studio.nodes.fx")).ToArray();
                using var opened = new MemoryStream(WithPackNode());
                var levels = new GraphWorkspaceViewModel(new UndoRedoManager());
                levels.InitializeFromSnapshot(ProjectDocumentReader.LoadAsync(opened).GetAwaiter().GetResult().Graph);
                foreach (var name in new[] { "Pulse (GPU)", "Update" }) Require(levels.EnterGraph(levels.Nodes.Single(node => node.Name == name)), "Open " + name);
                lines = [.. lines, levels.Nodes.Single(node => node.IsUnknownNode).UnknownNodeText];
                Require(lines[^1].Contains("入っていません"), "The card of a graph says it in Japanese too: " + lines[^1]);
                Require(lines.Any(line => line.Contains("入っていません")) && !lines.Any(line => line.Contains("not installed")), "The Japanese editor names the missing pack in Japanese: " + string.Join(" | ", lines));
            }
            finally { texts.SelectedLanguage = language; }
            view.Open(workspace, particle);
            vm = view.Workspace!;
            vm.EnterKernel("update");
            Dispatcher.UIThread.RunJobs();
            var pasted = vm.PasteNodes(vm.CopyNodes(["pulse", "limit"]), new(0, 400));
            var copy = vm.Kernel!.Nodes.Single(node => pasted.Contains(node.Id) && GpuOperatorNames.IsMissing(node.Op));
            Require(GpuOperatorNames.FullName(copy.Op) == MissingOperator && copy.Value.Count == 6 && copy.ComponentIndex == 9, "Copy and paste keep it.");
            workspace.History.Undo();
            vm.ArrangeNodes();
            _ = vm.CompatibleInputs("slower");
            foreach (var text in new[] { vm.Text, "@Rotation = 1;" })
            {
                var state = GpuParticleEditorService.Apply(workspace, particle, [new() { Action = "text", KernelId = "update", Text = text }]);
                Require(state.Drafts["update"].Diagnostics.Any(item => item.NodeId == "pulse" && item.Message.Contains("would delete")) &&
                    state.Drafts["update"].Text == text, "Applying a text keeps the node, and the text as a draft.");
                workspace.History.Undo();
            }
            Dispatcher.UIThread.RunJobs();
            Require(Compact(Saved(Reopened(), particle)) == original, "Undo and Arrange keep it.");
        }
        finally { window.Close(); }

        MissingNodeCard();

        try
        {
            SpawnableGroupPackage.Compile(graph);
            throw new InvalidOperationException("Export must refuse an effect with a missing GPU operator.");
        }
        catch (InvalidDataException ex) when (ex.Message.Contains("node \"pulse\"") && ex.Message.Contains("needs node pack 'studio.nodes.fx', which is not installed")) { }
        GpuParticleEditorService.Apply(workspace, particle, [new() { Action = "update", KernelId = "update",
            Node = new() { Id = "pulse", Op = GpuOp.Cos, Type = GpuType.Float, Inputs = ["slower"] } }], requireValid: true);
        UnknownNodes.RequireNone(workspace.CreateSnapshot());
        Console.WriteLine("Missing GPU operator load, marks, save, export guard and replace passed.");
    }

    /// <summary>The command line stops such an effect too. Called by the project settings suite, which has the converter program.</summary>
    public static void RunCommand(string root)
    {
        Directory.CreateDirectory(root);
        string effect = Path.Combine(root, "pulse.lfxproj"), output = Path.Combine(root, "pulse.lfxp");
        File.WriteAllBytes(effect, WithPackNode());
        var start = new System.Diagnostics.ProcessStartInfo(TestEnvironment.ConverterExecutable(), ["convert", effect, output])
            { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true };
        using var process = System.Diagnostics.Process.Start(start)!;
        var error = process.StandardError.ReadToEnd();
        process.WaitForExit();
        Require(process.ExitCode == 1 && Directory.GetFiles(root, "*.lfxp").Length == 0 && error.Contains("\"Pulse\"") && error.Contains("needs node pack 'studio.nodes.fx', which is not installed"),
            $"The command line must stop and name the node and the pack ({process.ExitCode}): {error}");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
