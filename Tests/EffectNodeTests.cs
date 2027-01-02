using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Serialization;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

// #180/#184 Effect node (docs/design/effect-node.md): another effect file played inside this one as a Spawnable Group.
// Covers the expansion (Game I/O pins, Matrix, end when idle), the reference (saved as the interface only, follows the
// file, remap, moved file found by asset id, missing file stops the build, nested files, Make Unique, Save As), cycle
// refusal, the package (one template per Effect node, header flags 4 and 8) and, natively, that a played effect ends.
internal static class EffectNodeTests
{
    private static readonly JsonSerializerOptions Options = new() { Converters = { new JsonStringEnumConverter() } };

    public static void Run()
    {
        var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!;
        var folder = Path.Combine(root, "effect-node-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(folder);
        try
        {
            Copy(folder);
            Link(folder);
            SaveAndReopen(folder);
            UnreadableLink(folder);
            UndoWithFields();
            OwnerMatrixInGroups();
            Nested(folder);
            RandomNodes(folder);
            Cycles(folder);
            Package(folder);
            Playback(folder);
            SharedPlayback(folder);
        }
        finally { Directory.Delete(folder, true); }
        Console.WriteLine("Effect node passed.");
    }

    // A child effect with Game I/O: Size (Float in), Go (Signal in), Done (Signal out), Heat (Float out).
    private static GraphSnapshot Child(Guid assetId, bool withHeat = true)
    {
        var size = Node("InputProperty", "Size", new("e0000000-0000-0000-0000-000000000001"),
            ("name", "string", "Size"));
        var go = Node("InputSignal", "Go", new("e0000000-0000-0000-0000-000000000002"), ("name", "string", "Go"));
        var done = Node("OutputSignal", "Done", new("e0000000-0000-0000-0000-000000000003"), ("name", "string", "Done"));
        var heat = Node("OutputProperty", "Heat", new("e0000000-0000-0000-0000-000000000004"), ("name", "string", "Heat"));
        var nodes = new List<GraphNodeSnapshot> { size, go, done };
        var edges = new List<GraphConnectionSnapshot> { new(go.Id, done.Id, "signal", "then") };
        if (withHeat) { nodes.Add(heat); edges.Add(new(size.Id, heat.Id, "value", "value")); }
        return new GraphSnapshot(nodes, edges) { AssetId = assetId };
    }

    private static void Copy(string folder)
    {
        var path = Write(folder, "child.lfxproj", Child(Guid.NewGuid()));
        var effect = EffectNodeAssets.Load(path);
        var node = EffectNodeAssets.CreateNode(effect, Path.Combine(folder, "parent.lfxproj"), Guid.NewGuid(), 0, 0);
        var link = EffectNodeSchema.Read(node) ?? throw Fail("The node carries its link.");
        Require(link.Path == "child.lfxproj" && link.Revision == effect.Revision, "The link is relative and expanded.");
        var child = node.ChildGraph!;
        Require(child.EndWhenIdle && child.Nodes.All(item => !GameIoSchema.IsNode(item.Kind) || GameIoSchema.IsInstanceNode(item.Kind)),
            "Game I/O became Spawn I/O and the copy ends when idle.");
        var definition = SpawnableGroupSchema.Effective(GraphNodeDefinition.Find(GraphNodeKind.SpawnableGroup)!, child);
        var inputs = definition.InputPorts!.Select(port => port.Name).ToArray();
        var outputs = definition.OutputPorts!.Select(port => port.Name).ToArray();
        Require(inputs.Contains("Matrix") && inputs.Contains("Size") && inputs.Contains("Go") && inputs.Contains("Spawn"),
            "Game inputs, Matrix and Spawn are pins: " + string.Join(", ", inputs));
        Require(outputs.Contains("Done") && outputs.Contains("Heat") && outputs.Any(name => name.StartsWith("Destroy", StringComparison.Ordinal)),
            "Game outputs and Destroy are pins: " + string.Join(", ", outputs));
        Require(child.Nodes.Single(item => item.Name == "Size").Kind.Value == "SpawnInputFloat" &&
                SpawnableGroupSchema.IsLive(child.Nodes.Single(item => item.Name == "Size")), "A Float input is a Live Spawn Input.");
        var again = EffectNodeAssets.CreateNode(effect, null, null, 0, 0, node.Id);
        Require(GraphSnapshot.ContentEquals(again.ChildGraph!, child), "The same file gives the same copy for the same node.");
        var layered = Child(Guid.NewGuid()) with
        {
            Nodes = [.. Child(Guid.NewGuid()).Nodes, new GraphNodeSnapshot(Guid.NewGuid(), GraphLayers.FieldKind, "Field", 0, 0,
                GraphNodeDefinition.Find(GraphLayers.FieldKind)!.PortType, GraphNodeDefinition.Find(GraphLayers.FieldKind)!.PortCategory, ChildGraph: new GraphSnapshot([Node("Float", "x", Guid.NewGuid())], []))]
        };
        Require(EffectNodeAssets.ToTemplate(layered, Guid.NewGuid(), "layered").Nodes.Any(item => item.Kind == GraphLayers.FieldKind), "A Field graph stays in the copy (#377).");
        // Also with GPU particles, and when a Field reads them back: the engine tells Core whose they are.
        var dust = Node("GpuParticle", "Dust", Guid.NewGuid());
        Require(EffectNodeAssets.ToTemplate(layered with { Nodes = [.. layered.Nodes, dust] }, Guid.NewGuid(), "layered").Nodes.Any(item => item.Name == "Dust"), "GPU particles that no Field reads are no reason.");
        var writes = dust with { Parameters = [new(LiberaFx.Converter.Cpu.WorldFieldTable.WriteParameter, "bool", JsonSerializer.SerializeToElement(true))] };
        var follows = Node("WorldFieldDerived", "Trail", Guid.NewGuid(), ("system", "string", "Dust"));
        var gathers = Node(LiberaFx.Converter.Cpu.WorldFieldTable.GatherKind, "Wind", Guid.NewGuid(), ("system", "string", "Dust"));
        GraphSnapshot Reading(GraphNodeSnapshot source, GraphNodeSnapshot? field) => layered with
        {
            Nodes = [.. layered.Nodes.Select(item => field is null || item.Kind != GraphLayers.FieldKind ? item : item with { ChildGraph = new GraphSnapshot([field], []) }), source]
        };
        foreach (var graph in new[] { Reading(writes, null), Reading(dust, follows), Reading(dust, gathers) })
            Require(EffectNodeAssets.ToTemplate(graph, Guid.NewGuid(), "layered").Nodes.Any(item => item.Kind == GraphLayers.FieldKind), "A Field graph with a GPU source can be placed (#377).");
    }

    private static void Link(string folder)
    {
        var path = Write(folder, "linked.lfxproj", Child(Guid.NewGuid()));
        var parentPath = Path.Combine(folder, "parent.lfxproj");
        var node = EffectNodeAssets.CreateNode(EffectNodeAssets.Load(path), parentPath, Guid.NewGuid(), 0, 0);
        var source = Node("Float", "One", Guid.NewGuid());
        var size = SpawnableGroupSchema.PortId(node.ChildGraph!.Nodes.Single(item => item.Name == "Size").Id);
        var heat = SpawnableGroupSchema.OutputPortId(node.ChildGraph!.Nodes.Single(item => item.Name == "Heat").Id);
        var sink = Node("OutputProperty", "Out", Guid.NewGuid(), ("name", "string", "Out"));
        var parent = new GraphSnapshot([source, node, sink],
            [new(source.Id, node.Id, size, null), new(node.Id, sink.Id, "value", heat)]);
        Require(EffectNodeAssets.Statuses(parent, parentPath).Single() is { UpdateAvailable: false, Missing: false }, "A fresh node is current.");

        // #184: the project saves the reference and the pins only; expanding the saved form gives the same graph.
        var saved = EffectNodeAssets.StripCopies(parent);
        var savedNode = saved.Nodes.Single(item => item.Id == node.Id);
        Require(EffectNodeSchema.Read(savedNode) is { IsExpanded: false, Path: "linked.lfxproj" } &&
                savedNode.ChildGraph!.Connections.Count == 0 &&
                savedNode.ChildGraph.Nodes.All(item => SpawnableGroupSchema.IsInput(item.Kind) || SpawnableGroupSchema.IsSignalInput(item.Kind) ||
                    SpawnableGroupSchema.IsOutput(item.Kind) || SpawnableGroupSchema.IsSignalOutput(item.Kind)),
            "The saved node holds only its interface and the reference.");
        GraphValidator.ValidateDocument(saved);
        var opened = EffectNodeAssets.Expand(saved, parentPath, null, new EffectNodeAssets.EffectFiles(), out var openNotes);
        Require(openNotes.Count == 0 && GraphSnapshot.ContentEquals(opened, parent), "Opening the saved form expands the same content and wires.");
        Require(Throws(() => EffectNodeAssets.RequireExpanded(saved), "linked.lfxproj"), "The saved form alone cannot be built.");

        // The file changes (a new input): the node follows and keeps its wires.
        var changed = Child(Guid.NewGuid()) with { Nodes = [.. Child(Guid.NewGuid()).Nodes, Node("InputProperty", "Speed", Guid.NewGuid(), ("name", "string", "Speed"))] };
        Write(folder, "linked.lfxproj", changed);
        Require(EffectNodeAssets.Statuses(parent, parentPath).Single().UpdateAvailable, "A changed file is reported.");
        var refreshed = EffectNodeAssets.Expand(parent, parentPath, null, new EffectNodeAssets.EffectFiles(), out var notes);
        var updated = refreshed.Nodes.Single(item => item.Id == node.Id);
        Require(notes.Count == 0 && updated.ChildGraph!.Nodes.Any(item => item.Name == "Speed"), "The node plays the file as it is now.");
        Require(refreshed.Connections.Count(edge => edge.TargetPortId == size || edge.SourcePortId == heat) == 2,
            "Wires keep their pins across the change (ids derive from the node).");
        // The saved form of the old project opens with the new content too (nothing of the old content was saved).
        Require(GraphSnapshot.ContentEquals(EffectNodeAssets.Expand(saved, parentPath, null, new EffectNodeAssets.EffectFiles(), out _), refreshed),
            "An old save opens with the file's current content.");

        // A pin the file no longer has drops its wires, with a note.
        Write(folder, "linked.lfxproj", Child(Guid.NewGuid(), withHeat: false));
        var taken = EffectNodeAssets.Expand(refreshed, parentPath, null, new EffectNodeAssets.EffectFiles(), out var dropped);
        Require(dropped.Single().Contains("'Heat'", StringComparison.Ordinal) && taken.Connections.Count == 1,
            "A pin the file no longer has drops its wires with a note.");

        // A moved file is found again by its asset id (the path follows).
        var assetId = Guid.NewGuid();
        Write(folder, "linked.lfxproj", Child(assetId));
        taken = EffectNodeAssets.Expand(taken, parentPath, null, new EffectNodeAssets.EffectFiles(), out _);
        Directory.CreateDirectory(Path.Combine(folder, "moved"));
        File.Move(path, Path.Combine(folder, "moved", "renamed.lfxproj"));
        var found = EffectNodeAssets.Expand(EffectNodeAssets.StripCopies(taken), parentPath, null, new EffectNodeAssets.EffectFiles(), out var movedNotes);
        Require(EffectNodeSchema.Read(found.Nodes.Single(item => item.Id == node.Id)) is { IsExpanded: true, Path: "moved/renamed.lfxproj" } &&
                movedNotes.Single().Contains("moved", StringComparison.Ordinal), "A moved file is found by its asset id: " + string.Join(" ", movedNotes));

        // A missing file keeps the pins and wires, says so, and stops the build.
        File.Delete(Path.Combine(folder, "moved", "renamed.lfxproj"));
        Require(EffectNodeAssets.Statuses(found, parentPath).Single().Missing, "A missing file is reported.");
        var missing = EffectNodeAssets.Expand(found, parentPath, null, new EffectNodeAssets.EffectFiles(), out var missingNotes);
        var missingNode = missing.Nodes.Single(item => item.Id == node.Id);
        Require(missingNotes.Count == 1 && EffectNodeSchema.Read(missingNode) is { IsExpanded: false } &&
                missing.Connections.Count == found.Connections.Count, "A missing file leaves the interface and the wires.");
        Require(Throws(() => new GroupCompilationResolver([]).Resolve(missing, parentPath), "was not found"),
            "The converter's resolver refuses a missing file.");
        Require(Throws(() => SpawnableGroupPackage.Compile(missing), "was not found"), "Compiling a missing Effect node is refused.");

        // Make Unique: the content is copied into the project; it is saved with it and no longer references a file.
        var unique = EffectNodeSchema.WithLink(updated, null);
        var uniqueSaved = EffectNodeAssets.StripCopies(new GraphSnapshot([unique], []));
        Require(uniqueSaved.Nodes.Single().Kind == GraphNodeKind.SpawnableGroup &&
                GraphSnapshot.ContentEquals(uniqueSaved.Nodes.Single().ChildGraph!, updated.ChildGraph!),
            "Make Unique keeps the content in the project as an ordinary Spawnable Group.");

        // Saving to another folder keeps the paths relative to the new folder.
        var rebased = EffectNodeAssets.RebaseLinks(parent, parentPath, Path.Combine(folder, "sub", "parent.lfxproj"));
        Require(EffectNodeSchema.Read(rebased.Nodes.Single(item => item.Id == node.Id))!.Path == "../linked.lfxproj",
            "Save As to another folder rewrites the relative path.");
        var clipboard = EffectNodeAssets.RebaseLinks(parent, parentPath, null);
        Require(Path.IsPathRooted(EffectNodeSchema.Read(clipboard.Nodes.Single(item => item.Id == node.Id))!.Path) &&
                EffectNodeSchema.Read(EffectNodeAssets.RebaseLinks(clipboard, null, Path.Combine(folder, "sub", "other.lfxproj"))
                    .Nodes.Single(item => item.Id == node.Id))!.Path == "../linked.lfxproj",
            "The clipboard carries absolute paths; pasting makes them relative to the target project.");
    }

    // A project with an Effect node opens again after every kind of save, and its undo history goes with it: the saved
    // history and the one in the editor follow the project's new folder like the graph does.
    private static void SaveAndReopen(string folder)
    {
        var childPath = Write(folder, "saved-child.lfxproj", Child(Guid.NewGuid()));
        var first = Path.Combine(folder, "saved-parent.lfxproj");
        var moved = Path.Combine(folder, "moved", "saved-parent.lfxproj");
        Directory.CreateDirectory(Path.GetDirectoryName(moved)!);
        var files = new ProjectFileService();
        foreach (var archived in new[] { false, true })
        {
            using var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            using var document = new GraphDocumentViewModel(graph);
            var effect = graph.AddEffectNode(childPath, 0, 0);
            // Enough steps that the block with the first ones is compressed (UndoRedoManager.CompressionBlockSize).
            var steps = archived ? UndoRedoManager.CompressionBlockSize * 2 + 20 : 2;
            for (var step = 0; step < steps; step++) graph.CreateNode(GraphNodeKind.Float);
            graph.History.PendingCompressionTask.GetAwaiter().GetResult(); Dispatcher.UIThread.RunJobs();
            Require(graph.History.GetStats().CompressedEntries > 0 == archived, "The long history has a compressed block.");
            var added = graph.History.GetItems()[1].Id; // the entry right after the Effect node was placed

            // Never saved -> its first file -> the same file again -> another folder -> that file again.
            foreach (var (path, link) in new[] { (first, "saved-child.lfxproj"), (first, "saved-child.lfxproj"),
                         (moved, "../saved-child.lfxproj"), (moved, "../saved-child.lfxproj") })
            {
                var what = $"{(archived ? "Compressed" : "Short")} history, {Path.GetRelativePath(folder, path)}";
                var bytes = Save(files, document, path);
                var loaded = Load(bytes);
                Require(LinkOf(loaded.Graph, effect.Id) == link, $"{what}: the graph's path follows the folder.");
                Require(loaded.History!.Entries.All(entry => LinkOf(entry.State, effect.Id) is not { } saved || saved == link),
                    $"{what}: every state of the saved history has the graph's path.");
                Require(!document.IsDirty, $"{what}: nothing is left to save.");
                using var reopened = new GraphWorkspaceViewModel(new UndoRedoManager()) { ProjectFileKey = new Uri(path).AbsoluteUri };
                reopened.InitializeFromSnapshot(loaded.Graph);
                reopened.History.LoadSnapshot(loaded.History);
                foreach (var editor in new[] { graph, reopened })
                {
                    var now = editor.History.CurrentNodeId;
                    Require(editor.History.NavigateTo(added) && LinkOf(editor.CreateSnapshot(), effect.Id) == link &&
                            !editor.EffectStatuses().Single().Missing, $"{what}: an old state finds the effect's file.");
                    Require(editor.History.Undo() && LinkOf(editor.CreateSnapshot(), effect.Id) is null && editor.History.Redo() &&
                            LinkOf(editor.CreateSnapshot(), effect.Id) == link && editor.History.NavigateTo(now),
                        $"{what}: Undo and Redo pass the Effect node.");
                }
            }
        }
    }

    private static string? LinkOf(GraphSnapshot graph, Guid node) =>
        graph.Nodes.FirstOrDefault(item => item.Id == node) is { } found ? EffectNodeSchema.Read(found)?.Path : null;

    // As the editor saves (MainViewModel.SaveActiveProjectAsAsync).
    private static byte[] Save(ProjectFileService files, GraphDocumentViewModel document, string path)
    {
        using var buffer = new MemoryStream();
        var previous = document.Workspace.ProjectFilePath;
        var saved = files.SaveAsync(buffer, document.Workspace, path).GetAwaiter().GetResult();
        document.MarkSaved(Path.GetFileName(path), new Uri(path).AbsoluteUri, saved.Graph, saved.History);
        document.Workspace.RebaseEffectLinks(previous);
        return buffer.ToArray();
    }

    private static LoadedLiberaFxProject Load(byte[] bytes)
    {
        using var stream = new MemoryStream(bytes);
        return ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
    }

    // #377: Undo checks the whole graph, with the content of the effect files: an effect may have a Field graph of its own.
    // A link that nobody can read (a file that was changed by hand) keeps no document closed: the node beside it is refreshed, and only a build refuses it.
    private static void UnreadableLink(string folder)
    {
        Write(folder, "good-child.lfxproj", Child(Guid.NewGuid()));
        var parentPath = Path.Combine(folder, "unreadable.lfxproj");
        foreach (var text in new[] { "a", "{}", "[1]" })
        {
            using var made = new GraphWorkspaceViewModel(new UndoRedoManager()) { ProjectFileKey = new Uri(parentPath).AbsoluteUri };
            var good = made.AddEffectNode(Path.Combine(folder, "good-child.lfxproj"), 0, 0).Id;
            var bad = made.AddEffectNode(Path.Combine(folder, "good-child.lfxproj"), 0, 300).Id;
            var graph = made.CreateSnapshot();
            graph = graph with { Nodes = [.. graph.Nodes.Select(node => node.Id != bad ? node : node with { Parameters =
                [.. node.Parameters!.Where(item => item.Id != EffectNodeSchema.ParameterId), new(EffectNodeSchema.ParameterId, "string", JsonSerializer.SerializeToElement(text))] })] };

            using var opened = new GraphWorkspaceViewModel(new UndoRedoManager()) { ProjectFileKey = new Uri(parentPath).AbsoluteUri };
            opened.InitializeFromSnapshot(graph);
            opened.RefreshEffectNodes();
            Require(opened.Nodes.Count == 2 && opened.EffectStatuses().Single().NodeId == good, $"'{text}': the document opens, and the other node has its file.");
            opened.MoveNode(opened.GetNode(bad), 50, 400);
            Require(opened.History.Undo() && opened.History.Redo() && opened.GetNode(bad).Y == 400, $"'{text}': it can be edited, and undone.");
            var refused = false;
            try { new GroupCompilationResolver([]).Resolve(opened.CreateSnapshot(), parentPath); }
            catch (Exception error) when (error is InvalidDataException or JsonException) { refused = true; }
            Require(refused, $"'{text}': it is not built as a group without its effect.");
            refused = false;
            try { SpawnableGroupPackage.Compile(opened.CreateSnapshot()); }
            catch (Exception error) when (error is InvalidDataException or JsonException) { refused = true; }
            Require(refused, $"'{text}': nor compiled.");
        }
    }

    private static void UndoWithFields()
    {
        using var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var effect = graph.AddEffectNode(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "CpuPointSetTopology.lfxproj"), 0, 0);
        graph.CreateNode(GraphNodeKind.Float);
        Require(graph.History.Undo() && graph.History.Undo() && graph.CreateSnapshot().Nodes.Count == 0 && graph.History.Redo() &&
                graph.CreateSnapshot().Nodes.Single().Id == effect.Id && !graph.EffectStatuses().Single().Missing,
            "Undo and Redo pass an Effect node whose effect has Field, Topology and Attribute graphs.");
    }

    // An Owner Matrix belongs in a group too, so it can be grouped, and pasted into a group.
    private static void OwnerMatrixInGroups()
    {
        using var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.SelectNode(graph.CreateNode(new GraphNodeKind("OwnerMatrix")));
        var copied = graph.CreateSelectionSnapshot();
        Require(graph.GroupSelection(), "An Owner Matrix can be grouped: " + graph.ConnectionStatus);
        var group = graph.Nodes.Single();
        graph.NavigateToNode([group.Id], Guid.Empty, false);
        graph.PasteSnapshot(copied, 0, 0);
        Require(graph.CreateSnapshot().Nodes.Single().ChildGraph!.Nodes.Count(item => item.Kind.Value == "OwnerMatrix") == 2,
            "An Owner Matrix can be pasted into a group.");
    }

    // #506: the automatic Sample Index comes from a node's id, and a copy has ids of its own. A placed effect still draws what it draws alone:
    // in its own graph, in a group, in a linked group (whose content comes from the library each time), and placed in a placed effect.
    private static void RandomNodes(string folder)
    {
        var library = new GroupAssetLibrary(Path.Combine(folder, "groups"));
        var deep = library.Create("Deep", new([Random("Deep")], []));
        var outer = library.Create("Outer", new([Random("Outer"), Linked(deep)], []));
        var typed = Random("Typed") with { Parameters = [new("sampleIndex", "float", JsonSerializer.SerializeToElement(7d))] };
        var wired = Random("Wired");
        var seed = Node("Float", "Seed", Guid.NewGuid());
        var group = Group([Random("In a group"), Linked(deep)]);
        var root = new GraphSnapshot([Random("Own"), typed, wired, seed, group, Linked(outer), Linked(outer)], [new(seed.Id, wired.Id, "seed")]) { AssetId = Guid.NewGuid() };
        var childPath = Write(folder, "chance.lfxproj", root);
        var midPath = Path.Combine(folder, "chance-mid.lfxproj");
        Write(folder, "chance-mid.lfxproj", EffectNodeAssets.StripCopies(new GraphSnapshot([EffectNodeAssets.CreateNode(EffectNodeAssets.Load(childPath), midPath, null, 0, 0)], []) { AssetId = Guid.NewGuid() }));
        var alone = Indices(EffectNodeAssets.Load(childPath).Root, childPath);
        Require(alone.Length == 9 && alone.Contains(7) && alone.Contains(0) && alone.Distinct().Count() == 9, $"Alone every Random node has an index of its own, also in two cards of one linked group: {string.Join(", ", alone)}");
        foreach (var path in new[] { childPath, midPath })
        {
            var parentPath = Path.Combine(folder, "chance-top.lfxproj");
            GraphNodeSnapshot Place() => EffectNodeAssets.CreateNode(EffectNodeAssets.Load(path), parentPath, null, 0, 0);
            var placed = Indices(new([Place(), Place()], []), parentPath);
            Require(placed.SequenceEqual([.. alone, .. alone]), $"{Path.GetFileName(path)}: placed twice {string.Join(", ", placed)}; alone {string.Join(", ", alone)}");
        }

        double[] Indices(GraphSnapshot graph, string path) => [.. All(ParticleRandomLowering.LowerSampleIndices(new GroupCompilationResolver([library]).Resolve(graph, path)))
            .Where(node => ParticleRandomLowering.IsRandom(node.Kind)).Select(node => node.Parameters?.FirstOrDefault(item => item.Id == "sampleIndex")?.Value.GetDouble() ?? 0)];
        static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) => graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? All(child).Prepend(node) : [node]);
        static GraphNodeSnapshot Random(string name) => Node("RandomFloat", name, Guid.NewGuid());
        static GraphNodeSnapshot Group(GraphNodeSnapshot[] nodes) => Node("GraphGroup", "Group", Guid.NewGuid()) with { ChildGraph = new(nodes, []) };
        static GraphNodeSnapshot Linked(GroupAsset asset)
        {
            var id = Guid.NewGuid();
            return Node("GraphGroup", asset.Name, id) with { ChildGraph = GroupCompilationResolver.Clone(asset.Graph, id, out _), GroupAsset = new(asset.Id, asset.Revision, asset.Locked) };
        }
    }

    // #184: a child that plays a grandchild: both expand from their files when the parent is built, and a change two
    // levels down is a new revision of the child.
    private static void Nested(string folder)
    {
        var grandPath = Write(folder, "grand.lfxproj", Child(Guid.NewGuid()));
        var midPath = Path.Combine(folder, "mid.lfxproj");
        var inner = EffectNodeAssets.CreateNode(EffectNodeAssets.Load(grandPath), midPath, null, 0, 0);
        Write(folder, "mid.lfxproj", EffectNodeAssets.StripCopies(new GraphSnapshot([inner], []) { AssetId = Guid.NewGuid() }));
        var parentPath = Path.Combine(folder, "top.lfxproj");
        var mid = EffectNodeAssets.CreateNode(EffectNodeAssets.Load(midPath), parentPath, null, 0, 0);
        var nested = mid.ChildGraph!.Nodes.Single(item => EffectNodeSchema.IsEffect(item));
        Require(EffectNodeSchema.Read(nested) is { IsExpanded: true } && nested.ChildGraph!.Nodes.Any(item => item.Name == "Size"),
            "The grandchild is expanded from its file inside the child.");
        var top = EffectNodeAssets.StripCopies(new GraphSnapshot([mid], []));
        Require(top.Nodes.Single().ChildGraph!.Nodes.All(item => !EffectNodeSchema.IsEffect(item)), "The parent saves none of the child's content.");
        var resolved = new GroupCompilationResolver([]).Resolve(top, parentPath);
        EffectNodeAssets.RequireExpanded(resolved);
        Write(folder, "grand.lfxproj", Child(Guid.NewGuid(), withHeat: false));
        Require(EffectNodeAssets.Statuses(new GraphSnapshot([mid], []), parentPath).Single().UpdateAvailable,
            "A change in the grandchild is a new revision of the child.");
        // Built twice from the saved form: the same package (the converter is reproducible).
        var first = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(new GroupCompilationResolver([]).Resolve(top, parentPath)));
        var second = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(new GroupCompilationResolver([]).Resolve(top, parentPath)));
        Require(first.AsSpan().SequenceEqual(second), "Building the saved form twice gives the same package.");
        // Two files that play each other: an error, not a note.
        var aPath = Path.Combine(folder, "loop-a.lfxproj");
        var bPath = Path.Combine(folder, "loop-b.lfxproj");
        Write(folder, "loop-a.lfxproj", Child(Guid.NewGuid()));
        var aNode = EffectNodeAssets.CreateNode(EffectNodeAssets.Load(aPath), bPath, null, 0, 0);
        Write(folder, "loop-b.lfxproj", EffectNodeAssets.StripCopies(new GraphSnapshot([aNode], []) { AssetId = Guid.NewGuid() }));
        var bNode = EffectNodeAssets.CreateNode(EffectNodeAssets.Load(bPath), null, null, 0, 0); // written behind the editor's back
        Write(folder, "loop-a.lfxproj", EffectNodeAssets.StripCopies(new GraphSnapshot([bNode], []) { AssetId = Guid.NewGuid() }));
        Require(Throws(() => EffectNodeAssets.Expand(new GraphSnapshot([aNode], []), Path.Combine(folder, "outer.lfxproj"), null,
            new EffectNodeAssets.EffectFiles(), out _), "itself"), "Files that play each other are refused.");
    }

    private static void Cycles(string folder)
    {
        var parentId = Guid.NewGuid();
        var parentPath = Path.Combine(folder, "self.lfxproj");
        Write(folder, "self.lfxproj", Child(parentId));
        Require(Throws(() => EffectNodeAssets.CreateNode(EffectNodeAssets.Load(parentPath), parentPath, parentId, 0, 0), "itself"),
            "An effect cannot contain itself.");
        // b plays a; placing b into a would make a cycle (found by path and by asset id).
        var aPath = Write(folder, "a.lfxproj", Child(parentId));
        var bInner = EffectNodeAssets.CreateNode(EffectNodeAssets.Load(aPath), Path.Combine(folder, "b.lfxproj"), null, 0, 0);
        var bPath = Write(folder, "b.lfxproj", new GraphSnapshot([bInner], []) { AssetId = Guid.NewGuid() });
        Require(Throws(() => EffectNodeAssets.CreateNode(EffectNodeAssets.Load(bPath), aPath, parentId, 0, 0), "itself"),
            "A child that plays the parent is refused.");
        Require(Throws(() => EffectNodeAssets.CreateNode(EffectNodeAssets.Load(bPath), Path.Combine(folder, "moved-a.lfxproj"), parentId, 0, 0), "itself"),
            "A moved parent is still found by its asset id.");
    }

    private static void Package(string folder)
    {
        var path = Write(folder, "pkg.lfxproj", Burst());
        var effect = EffectNodeAssets.Load(path);
        var start = Node("OnStart", "On Start", Guid.NewGuid());
        var first = EffectNodeAssets.CreateNode(effect, null, null, 0, 0);
        var second = EffectNodeAssets.CreateNode(effect, null, null, 0, 300);
        var sequence = Node("Sequence", "Both", Guid.NewGuid());
        var graph = new GraphSnapshot([start, sequence, first, second], [new(start.Id, sequence.Id, "signal", "then"),
            new(sequence.Id, first.Id, "spawn", SequenceSchema.OutputId(0)), new(sequence.Id, second.Id, "spawn", SequenceSchema.OutputId(1))]);
        var package = SpawnableGroupPackage.Compile(graph);
        Require(package.Templates.Count(item => item.EndWhenIdle) == 2, "Each Effect node is one template that ends when idle: " +
            string.Join(", ", package.Templates.Select(item => $"{item.ContainerId}:{item.EndWhenIdle}")) + $" first={first.Id} copy={first.ChildGraph!.EndWhenIdle}");
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        Require((BitConverter.ToUInt32(bytes, 20) & 4) != 0, "Effect templates set header flag 4.");
        Require(SpawnableGroupPackageBinary.Deserialize(bytes).Templates.All(item => item.EndWhenIdle), "The flag round-trips.");
        var plain = SpawnableGroupPackage.Compile(graph with { Nodes = graph.Nodes.Select(node => node.ChildGraph is { } child
            ? node with { ChildGraph = child with { EndWhenIdle = false } } : node).ToArray() });
        // Same file, same revision: one body in the package (header flag 8). Make Unique on one keeps two bodies.
        Require((BitConverter.ToUInt32(bytes, 20) & 8) != 0, "Two Effect nodes of the same file share one template body.");
        var editor = new GraphWorkspaceViewModel(new UndoRedoManager());
        editor.InitializeFromSnapshot(graph);
        editor.MakeEffectUnique(second.Id);
        var unique = editor.CreateSnapshot();
        var uniqueBytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(unique));
        var body = package.Templates[0].Bytecode.Length + package.Templates[0].CpuPrograms.Length;
        Require((BitConverter.ToUInt32(uniqueBytes, 20) & 8) == 0 && uniqueBytes.Length - bytes.Length >= body,
            $"A unique copy stores its own body ({bytes.Length} shared vs {uniqueBytes.Length} unique bytes).");
        var read = SpawnableGroupPackageBinary.Deserialize(bytes);
        Require(read.Templates[1].Bytecode.AsSpan().SequenceEqual(read.Templates[0].Bytecode) &&
                read.Templates[0].ContainerId != read.Templates[1].ContainerId, "The shared body is restored for both templates.");
        var older = graph with { Nodes = graph.Nodes.Select(node => node.Id == second.Id
            ? EffectNodeSchema.WithLink(node, EffectNodeSchema.Read(node)! with { Revision = "older" }) : node).ToArray() };
        Require((BitConverter.ToUInt32(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(older)), 20) & 8) == 0,
            "A different revision keeps its own body.");
        var plainBytes = SpawnableGroupPackageBinary.Serialize(plain);
        Require((BitConverter.ToUInt32(plainBytes, 20) & 4) == 0 && plainBytes.Length == bytes.Length - 2,
            "Without Effect nodes the package has no end-when-idle block.");
    }

    private static void Playback(string folder)
    {
        var effect = EffectNodeAssets.Load(Write(folder, "play.lfxproj", Burst()));
        var start = Node("OnStart", "On Start", Guid.NewGuid());
        var node = EffectNodeAssets.CreateNode(effect, null, null, 0, 0);
        var graph = new GraphSnapshot([start, node], [new(start.Id, node.Id, "spawn", "then")]);
        var ending = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        var endless = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph with
        {
            Nodes = graph.Nodes.Select(item => item.ChildGraph is { } child ? item with { ChildGraph = child with { EndWhenIdle = false } } : item).ToArray()
        }));
        using var native = new Native();
        var (startCount, endCount, finished) = native.Run(ending, 6.0);
        Require(startCount == 1 && endCount == 0 && finished, $"The played effect ends by itself and so does the parent ({startCount}, {endCount}, {finished}).");
        (startCount, endCount, finished) = native.Run(endless, 6.0);
        Require(startCount == 1 && endCount == 1 && !finished, $"Without the flag a Spawnable instance lives on ({startCount}, {endCount}, {finished}).");
    }

    // Two Effect nodes share one body but play as separate instances, each placed by its own Matrix.
    private static void SharedPlayback(string folder)
    {
        var (graph, left, right) = SharedGraph(folder, 10);
        var package = SpawnableGroupPackage.Compile(graph);
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        Require((BitConverter.ToUInt32(bytes, 20) & 8) != 0 && package.AssetId == Guid.Empty, "The two placed effects share one body.");
        // The body indices close a package with no asset id and no dependency table (#203: the Effect nodes are listed
        // there, after the bodies): a package where no template shares is refused.
        // (#251: and without the cost weight, #262: the instance matrices, #376: the names, which would follow them.)
        var broken = SpawnableGroupPackageBinary.Serialize(package with
        {
            Dependencies = [], CostWeight = 0,
            Templates = package.Templates.Select(template => template with { InstanceMatrixInput = null, Name = "" }).ToArray()
        });
        broken[^1] = broken[^2] = 0xFF;
        Require(Throws(() => SpawnableGroupPackageBinary.Deserialize(broken), "body"), "Body indices that share nothing are refused.");
        // The shared body's CPU systems: the copy's ids are the first node's.
        var systems = left.ChildGraph!.Nodes
            .Where(node => node.Kind.Value == "CpuParticle").Select(node => node.Id).ToArray();
        using var native = new Native();
        Require(native.CreateResult(broken) == 2, "Core refuses body indices that share nothing.");
        var result = native.RunScoped(bytes, systems, 6.0);
        Require(result.Spawned.Count == 2 && result.Spawned.Select(item => item.Container).Distinct().Count() == 2,
            $"Both Effect nodes spawn an instance ({result.Spawned.Count}).");
        var leftX = result.MeanX[(left.Id, result.Spawned.Single(item => item.Container == left.Id).Instance)];
        var rightX = result.MeanX[(right.Id, result.Spawned.Single(item => item.Container == right.Id).Instance)];
        Require(leftX < -5 && rightX > 5, $"Each instance plays at its own Matrix ({leftX:0.00}, {rightX:0.00}).");
        Require(result.Ended == 2 && result.Finished, $"Both instances end by themselves ({result.Ended}, {result.Finished}).");
    }

    /// <summary>The engine smokes' package: On Start spawns two Effect nodes of an old hit effect, which
    /// share one body, at x = -offset and x = +offset. Both end by themselves, and then the effect ends.</summary>
    public static void WriteFixtures(string directory)
    {
        Directory.CreateDirectory(directory);
        var (graph, _, _) = SharedGraph(directory, 1.5);
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Require((BitConverter.ToUInt32(bytes, 20) & 8) != 0, "The fixture's two Effect nodes share one body.");
        File.WriteAllBytes(Path.Combine(directory, "effect-node.lfxp"), bytes);
        File.Delete(Path.Combine(directory, "shared.lfxproj"));
        var draws = LiberaFx.Tests.ScopeDrawsFixture.Graph();
        File.WriteAllBytes(Path.Combine(directory, LiberaFx.Tests.ScopeDrawsFixture.File),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(draws)));
        LiberaFx.Tests.ManyRenderersFixture.Write(directory);
        LiberaFx.Tests.ManyGroupsFixture.Write(directory);
        LiberaFx.Tests.StageInputFixture.Write(directory);
        LiberaFx.Tests.ShapeNormalFixture.Write(directory);
        LiberaFx.Tests.ReadByIdFixture.Write(directory);
        LiberaFx.Tests.PhaseFixtures.WriteBoth(directory);
        LiberaFx.Tests.RenderValuesFixture.Write(directory);
        File.WriteAllBytes(Path.Combine(directory, LiberaFx.Tests.ScopeLifeFixture.File),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(LiberaFx.Tests.ScopeLifeFixture.Graph())));
        File.WriteAllText(Path.Combine(directory, LiberaFx.Tests.ScopeLifeFixture.Script), LiberaFx.Tests.ScopeLifeFixture.Text.ReplaceLineEndings("\n") + "\n");
        LiberaFx.Tests.WarmupTests.WriteFixtures(directory);
        LiberaFx.Tests.HostPointSetFixtures.Write(directory);
        LiberaFx.Tests.PlacedPicturesFixture.Write(directory);
    }

    private static (GraphSnapshot Graph, GraphNodeSnapshot Left, GraphNodeSnapshot Right) SharedGraph(string folder, double offset)
    {
        var effect = EffectNodeAssets.Load(Write(folder, "shared.lfxproj", Burst()));
        var start = Node("OnStart", "On Start", Guid.NewGuid());
        var sequence = Node("Sequence", "Both", Guid.NewGuid());
        var left = EffectNodeAssets.CreateNode(effect, null, null, 0, 0);
        var right = EffectNodeAssets.CreateNode(effect, null, null, 0, 300);
        GraphNodeSnapshot Place(string name, double x)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == "MatrixCompose");
            return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: [new("row0", "vector4", JsonSerializer.SerializeToElement(new[] { 1, 0, 0, x }))]); // translation = column 3
        }
        var leftPlace = Place("Left", -offset);
        var rightPlace = Place("Right", offset);
        string Matrix(GraphNodeSnapshot node) => SpawnableGroupSchema.PortId(EffectNodeSchema.MatrixInput(node.ChildGraph)!.Id);
        var graph = new GraphSnapshot([start, sequence, left, right, leftPlace, rightPlace],
        [
            new(start.Id, sequence.Id, "signal", "then"),
            new(sequence.Id, left.Id, "spawn", SequenceSchema.OutputId(0)), new(sequence.Id, right.Id, "spawn", SequenceSchema.OutputId(1)),
            new(leftPlace.Id, left.Id, Matrix(left), "value"), new(rightPlace.Id, right.Id, Matrix(right), "value")
        ]) { AutoDestroyWhenIdle = true };
        return (graph, left, right);
    }

    // A short burst that ends by itself. It draws models: Unreal's check counts the drawn models of each instance.
    private static GraphSnapshot Burst()
    {
        var path = Path.Combine(AppContext.BaseDirectory, "PastAssets", "ReferenceHitImpact", "ReferenceHitImpact.lfxproj");
        return EffectNodeAssets.Load(path).Root;
    }

    private static GraphNodeSnapshot Node(string kind, string name, Guid id, params (string Id, string Type, string Value)[] parameters)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
        return new(id, definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null
                : parameters.Select(item => new NodeParameterSnapshot(item.Id, item.Type, JsonSerializer.SerializeToElement(item.Value))).ToArray());
    }

    internal static string Write(string folder, string name, GraphSnapshot graph)
    {
        var path = Path.Combine(folder, name);
        File.WriteAllBytes(path, SavedGraph.Bytes(graph));
        return path;
    }

    private static bool Throws(Action action, string text)
    {
        try { action(); return false; }
        catch (InvalidDataException exception) { return exception.Message.Contains(text, StringComparison.Ordinal); }
    }

    private static Exception Fail(string message) => new InvalidOperationException(message);

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private sealed class Native : IDisposable
    {
        private readonly IntPtr _library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        private T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));

        /// <summary>Plays the package at 60 fps for <paramref name="seconds"/>: the active instance count after the first
        /// frames and at the end, and whether the root finished.</summary>
        public (ulong Start, ulong End, bool Finished) Run(byte[] package, double seconds)
        {
            var create = Export<Create>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var active = Export<Active>("libera_spawnable_host_active_count");
            var finished = Export<Finished>("libera_spawnable_host_root_finished");
            Check(create(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host), "create");
            try
            {
                Check(advance(host, 0, 0), "first advance");
                Check(advance(host, 1 / 60.0, 1 / 60.0), "second advance");
                Check(active(host, out var start), "active count");
                var frames = (int)(seconds * 60);
                for (var frame = 2; frame <= frames; frame++)
                {
                    var status = advance(host, frame / 60.0, 1 / 60.0);
                    Check(finished(host, out var done), "finished");
                    if (done != 0) break;
                    Check(status, $"advance {frame}");
                }
                Check(active(host, out var end), "active count");
                Check(finished(host, out var rootFinished), "finished");
                return (start, end, rootFinished != 0);
            }
            finally { Check(release(host), "release"); }
        }

        public int CreateResult(byte[] package)
        {
            var result = Export<Create>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host);
            if (result == 0) Check(Export<Release>("libera_spawnable_host_release")(host), "release");
            return result;
        }

        public sealed record ScopedRun(List<(Guid Container, ulong Instance)> Spawned,
            Dictionary<(Guid, ulong), double> MeanX, int Ended, bool Finished);

        /// <summary>Plays the package at 60 fps; records spawns, the mean X where the particles of each instance are drawn
        /// a few frames in (#396: they count from the effect's own place, which is in its Draw Matrix), natural ends, and whether the root finished.</summary>
        public ScopedRun RunScoped(byte[] package, Guid[] systems, double seconds)
        {
            var create = Export<Create>("libera_spawnable_host_create");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var release = Export<Release>("libera_spawnable_host_release");
            var finished = Export<Finished>("libera_spawnable_host_root_finished");
            var next = Export<NextEvent>("libera_spawnable_host_next_event");
            var count = Export<ScopedCount>("libera_spawnable_host_scoped_cpu_particle_count");
            var particle = Export<ScopedParticle>("libera_spawnable_host_scoped_cpu_particle_at");
            var value = Export<ChildValue>("libera_spawnable_host_child_value");
            Check(create(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host), "create");
            var spawned = new List<(Guid Container, ulong Instance)>();
            var meanX = new Dictionary<(Guid, ulong), double>();
            var ended = new HashSet<(Guid, ulong)>();
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            try
            {
                for (var frame = 0; frame <= (int)(seconds * 60); frame++)
                {
                    var status = advance(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0);
                    while (true)
                    {
                        Check(next(host, out var item, out var has), "next event");
                        if (has == 0) break;
                        var container = new Guid(item.Container, bigEndian: true);
                        if (item.Kind == 1) spawned.Add((container, item.Instance));
                        else if (item.Kind is 2 or 3) ended.Add((container, item.Instance));
                    }
                    Check(finished(host, out var done), "finished");
                    if (done != 0) break;
                    Check(status, $"advance {frame}");
                    if (frame != 6) continue;
                    foreach (var (container, instance) in spawned)
                    {
                        var sum = 0.0;
                        var total = 0u;
                        foreach (var system in systems)
                        {
                            var systemBytes = system.ToByteArray(true);
                            Check(count(host, container.ToByteArray(true), instance, systemBytes, out var alive), "scoped count");
                            var draw = new double[5]; // four lanes, then width and padding
                            Check(value(host, container.ToByteArray(true), instance, CpuEmitterMatrixLowering.RowIds(system, "draw").First().ToByteArray(true), draw), "draw matrix");
                            for (uint index = 0; index < alive; index++)
                            {
                                Check(particle(host, container.ToByteArray(true), instance, systemBytes, index, memory), "scoped particle");
                                sum += draw[3] + Enumerable.Range(0, 3).Sum(axis => draw[axis] * CpuParticleSnapshotLayout.Lane(memory, axis));
                            }
                            total += alive;
                        }
                        meanX[(container, instance)] = total == 0 ? double.NaN : sum / total;
                    }
                }
                Check(finished(host, out var rootFinished), "finished");
                return new(spawned, meanX, ended.Count, rootFinished != 0);
            }
            finally { Marshal.FreeHGlobal(memory); Check(release(host), "release"); }
        }

        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private struct HostEvent
        {
            public uint Kind, Reserved;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Container;
            public ulong Instance;
            public double Time;
            public ulong Seed;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Signal;
            public ulong Parent;
        }
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NextEvent(ulong host, out HostEvent item, out uint has);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ScopedCount(ulong host, byte[] container, ulong instance, byte[] system, out uint count);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ScopedParticle(ulong host, byte[] container, ulong instance, byte[] system, uint index, nint output);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ChildValue(ulong host, byte[] container, ulong instance, byte[] node, [Out] double[] output);

        public void Dispose() => NativeLibrary.Free(_library);
        private static void Check(int status, string step) => Require(status == 0, $"Native operation {step} failed: {status}");
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Active(ulong host, out ulong count);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Finished(ulong host, out uint finished);
    }
}
