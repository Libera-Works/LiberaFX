using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.Media.Imaging;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;

internal static class GraphFlowLayoutTests
{
    public static void Run()
    {
        _ = new ThemeSettingsService();
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var chain = Enumerable.Range(0, 9).Select(index => graph.CreateNode(GraphNodeKind.Add,
            -9000 + index * 12, 7000 + index * 8)).ToArray();
        for (var index = 1; index < chain.Length; index++)
            Require(graph.TryConnectNodes(chain[index - 1], chain[index], out _, "a"), "Could not connect the test chain.");
        var manual = graph.CreateNode(GraphNodeKind.Float, -7000, 7400);
        var before = graph.CreateSnapshot();
        var revision = graph.History.CurrentNodeId;
        var ids = chain.Select(node => node.Id).ToArray();
        var preview = graph.PreviewLayout(ids);
        Require(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) && graph.History.CurrentNodeId == revision,
            "Preview changed graph coordinates or history.");
        var repeated = graph.PreviewLayout(ids.Reverse().ToArray());
        Require(preview.Moves.SequenceEqual(repeated.Moves), "Layout must be deterministic, independent of ID-list order.");
        graph.ApplyLayout(preview.PreviewId);
        var arranged = graph.CreateSnapshot();
        Require(VfxProgram.Compile(before).ToBinary().SequenceEqual(VfxProgram.Compile(arranged).ToBinary()),
            "Layout must not change compiled effect behavior.");
        for (var index = 1; index < chain.Length; index++)
            Require(chain[index].X > chain[index - 1].X + chain[index - 1].RenderedWidth,
                "A chain longer than four nodes wrapped or lost dependency order.");
        Require(manual.X == -7000 && manual.Y == 7400, "Unselected manual coordinates moved.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) &&
            graph.History.Redo() && GraphSnapshot.ContentEquals(arranged, graph.CreateSnapshot()),
            "Layout must be exactly one undoable edit.");
        var stale = graph.PreviewLayout(ids);
        graph.RenameNode(graph.GetNode(ids[0]), "Changed after preview");
        Reject(() => graph.ApplyLayout(stale.PreviewId));
        var source = graph.GetNode(ids[0]);
        var fixedPreview = graph.PreviewLayout(ids, [source.Id], originX: -8000, originY: -1200);
        var fixedMove = fixedPreview.Moves.Single(move => move.NodeId == source.Id);
        Require(fixedMove.Fixed && fixedMove.DeltaX == 0 && fixedMove.DeltaY == 0, "A fixed node would move.");
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
            stream.Position = 0;
            var loaded = new ProjectFileService().LoadAsync(stream).GetAwaiter().GetResult();
            Require(GraphSnapshot.ContentEquals(loaded.Graph, graph.CreateSnapshot()), "Layout coordinates did not persist.");
        }
        VerifyPlanAndGeometry();
        VerifyPlanBlocks();
        VerifyRerouteAndHorizontalPlacement();
        VerifyColumns();
        VerifyFrames();
        VerifyExposedPins();
        VerifySpecialCards();
        VerifyCardSizes();
        VerifyManyCardsStayCheap();
        VerifyBundledLayout();
        Console.WriteLine("Deterministic flow layout, scope/fixed guards, stale previews, plans, geometry and Undo/Redo passed.");
    }

    // #358: a comment frame and the cards inside it move as one, in the order of their named reroutes; also when two frames use each other.
    private static void VerifyFrames()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        void Set(GraphNodeViewModel node, string id, string type, JsonElement value) => graph.History.Execute(new SetNodeParametersCommand(node, node.Parameters,
            [.. (node.Parameters ?? []).Where(item => item.Id != id), new NodeParameterSnapshot(id, type, value)], "Set " + id));
        GraphNodeViewModel Reroute(string kind, string name, double x, double y)
        {
            var node = graph.CreateNode(new GraphNodeKind(kind), x, y);
            Set(node, "name", "string", JsonSerializer.SerializeToElement(name));
            return graph.GetNode(node.Id);
        }
        // The frame that uses the value stands at the left of the one that makes it.
        var use = graph.CreateNode(GraphNodeKind.Comment, 0, 0);
        var make = graph.CreateNode(GraphNodeKind.Comment, 1500, 40);
        foreach (var frame in new[] { use, make })
        {
            Set(graph.GetNode(frame.Id), "width", "float", JsonSerializer.SerializeToElement(1200d));
            Set(graph.GetNode(frame.Id), "height", "float", JsonSerializer.SerializeToElement(800d));
        }
        var declaration = Reroute("NamedRerouteDeclaration", "speed", 2100, 180);
        var usage = Reroute("NamedRerouteUsage", "speed", 60, 120);
        var sum = graph.CreateNode(GraphNodeKind.Add, 600, 200);
        var value = graph.CreateNode(GraphNodeKind.Float, 1560, 160);
        Require(graph.TryConnectNodes(graph.GetNode(usage.Id), graph.GetNode(sum.Id), out _, "a", "out") &&
            graph.TryConnectNodes(graph.GetNode(value.Id), graph.GetNode(declaration.Id), out _, "in", null), "Frame fixture wiring failed.");
        Check();
        // Now the first frame also makes a value for the second one: still arranged, without an error.
        var back = Reroute("NamedRerouteDeclaration", "back", graph.GetNode(use.Id).X + 60, graph.GetNode(use.Id).Y + 500);
        Reroute("NamedRerouteUsage", "back", graph.GetNode(make.Id).X + 60, graph.GetNode(make.Id).Y + 500);
        Require(graph.TryConnectNodes(graph.GetNode(sum.Id), back, out _, "in"), "Frame fixture back wiring failed.");
        Check(false);

        void Check(bool ordered = true)
        {
            var before = graph.Nodes.ToDictionary(node => node.Id, node => new Point(node.X, node.Y));
            var frames = SnapshotLayout.Frames(graph.CreateSnapshot().Nodes, graph.CreateSnapshot().Connections);
            Require(frames.Count == graph.Nodes.Count(node => !node.IsComment), "Every card of the fixture must lie in a frame.");
            graph.ApplyLayout(graph.PreviewLayout(graph.Nodes.Select(node => node.Id).ToArray()).PreviewId);
            var (left, right) = (GraphFlowLayout.Bounds(graph.GetNode(make.Id)), GraphFlowLayout.Bounds(graph.GetNode(use.Id)));
            Require(!left.Intersects(right) && (!ordered || left.Right < right.X), "The frame that makes a value must stand before the one that uses it.");
            foreach (var (card, frame) in frames)
                Require((new Point(graph.GetNode(card).X, graph.GetNode(card).Y) - before[card]) == (new Point(graph.GetNode(frame).X, graph.GetNode(frame).Y) - before[frame]),
                    "A card must keep its place in its frame.");
        }
    }

    // #364: every card that gets its size or moves asks for the size of the canvas, and every wire asks for its ends at each drawing. Neither
    // may reckon the widths of all cards again: that was half of the time to open a large graph. Counted in memory, not in time.
    private static void VerifyManyCardsStayCheap()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var nodes = Enumerable.Range(0, 60).Select(index => graph.CreateNode(GraphNodeKind.Add, index % 20 * 300, index / 20 * 200)).ToArray();
        for (var index = 1; index < nodes.Length; index++)
            Require(graph.TryConnectNodes(graph.GetNode(nodes[index - 1].Id), graph.GetNode(nodes[index].Id), out _, "a"), "The chain of cards cannot be wired.");
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 1600, Height = 900, Content = view };
        window.Show();
        try
        {
            Pump(window);
            Pump(window);
            static long Bytes(Action work)
            {
                work();
                var before = GC.GetAllocatedBytesForCurrentThread();
                work();
                return GC.GetAllocatedBytesForCurrentThread() - before;
            }
            var widest = graph.Nodes.MaxBy(node => node.X)!;
            var oneWidth = Bytes(() => _ = widest.RenderedWidth);
            var canvas = Bytes(view.UpdateCanvasExtent);
            var wires = Bytes(() => { foreach (var wire in graph.Connections) _ = (wire.StartPoint, wire.EndPoint); });
            Require(oneWidth > 0 && canvas < 10 * oneWidth, $"The size of the canvas costs {canvas} bytes with {nodes.Length} cards, the width of one card {oneWidth}.");
            Require(wires < 10 * oneWidth, $"The ends of {graph.Connections.Count} wires cost {wires} bytes, the width of one card {oneWidth}.");
            // The card at the right edge still makes the canvas larger.
            var before = view.GraphCanvas.Width;
            graph.MoveNode(widest, widest.X + 9000, widest.Y);
            Pump(window);
            Require(view.GraphCanvas.Width >= before + 5000 && view.GraphCanvas.Width >= widest.DisplayX + widest.RenderedWidth + 200, "The canvas does not reach to the card at its edge.");
        }
        finally { window.Close(); }
    }

    // #358: a constant stands beside the node that uses it, in the order of the pins, and not at the left edge.
    private static void VerifyColumns()
    {
        var ids = Enumerable.Range(0, 7).Select(index => new Guid(index + 1, 0, 0, new byte[8])).ToArray();
        var boxes = ids.Select(id => new GraphColumns.Box(id, 200, 100)).ToArray();
        // 0 -> 1 -> 2 -> 3 is the chain; 4 and 5 are constants of 3 (5 in the upper pin), 6 is a constant of 1.
        GraphColumns.Wire[] wires = [new(ids[0], ids[1], 50, 60), new(ids[1], ids[2], 50, 60), new(ids[2], ids[3], 50, 60),
            new(ids[4], ids[3], 50, 108), new(ids[5], ids[3], 50, 84), new(ids[6], ids[1], 50, 84)];
        var places = GraphColumns.Place(boxes, wires, 100, 40);
        Require(places[ids[4]].X == places[ids[2]].X && places[ids[5]].X == places[ids[2]].X && places[ids[6]].X == places[ids[0]].X,
            "A constant must stand in the column just before the node that uses it.");
        Require(places[ids[2]].Y < places[ids[5]].Y && places[ids[5]].Y < places[ids[4]].Y, "Inputs must stand in the order of the pins.");
        Require(places.Values.Min(place => place.Y) == 0 && places.Values.Min(place => place.X) == 0, "The arrangement must start at 0, 0.");
        try { GraphColumns.Place(boxes, [.. wires, new(ids[3], ids[0], 50, 60)], 100, 40); }
        catch (ArgumentException) { return; }
        throw new InvalidOperationException("A cycle must be refused.");
    }

    // Every graph of every sample and standard module: wires go to the right, and nothing overlaps.
    // A large graph is divided into blocks when it is made.

    private static void VerifyBundledLayout()
    {
        var root = AppContext.BaseDirectory;
        while (!Directory.Exists(Path.Combine(root, "Assets", "Samples"))) root = Path.GetDirectoryName(root) ?? throw new DirectoryNotFoundException("Assets/Samples");
        var graphs = 0;
        var problems = new List<string>();
        var largeKernels = new HashSet<string>();
        foreach (var file in Directory.GetFiles(Path.Combine(root, "Assets", "Samples"), "*.lfxproj").Order())
        {
            using var stream = new MemoryStream(File.ReadAllBytes(file));
            Check(new ProjectFileService().LoadAsync(stream).GetAwaiter().GetResult().Graph, Path.GetFileNameWithoutExtension(file));
        }
        var modules = new StandardGroupAssetLibrary().LoadAll(out _);
        Require(modules.Count > 0, "No standard modules.");
        foreach (var module in modules) Check(module.Graph, "Module " + module.Name);
        // What a new node starts with.
        foreach (var definition in GraphNodeDefinition.All)
            if (CpuParticleSchema.HasChild(definition.Kind)) Check(CpuParticleSchema.CreateChild(definition.Kind), "New " + definition.TypeName);
        // #187 the graphs that "Edit as graph" opens.
        foreach (var kind in new[] { PreviewMotionKind.Circle, PreviewMotionKind.Sphere, PreviewMotionKind.Scatter })
            Check(PreviewMotionGraph.ReadyMade(new PreviewMotion { Kind = kind, ScatterRandomYaw = true })!, $"Motion graph {kind}");
        problems.AddRange(LargeKernels.Keys.Where(name => !largeKernels.Contains(name)).Select(name => $"{name} is no large kernel any more: take it out of LargeKernels"));
        Require(problems.Count == 0, $"{problems.Count} layout problems in the samples, the modules and new nodes: " + string.Join("; ", problems.Take(12)));
        Console.WriteLine($"Sample layout: {graphs} graphs.");

        void Check(GraphSnapshot graph, string path)
        {
            graphs++;
            problems.AddRange(SnapshotLayout.Problems(graph.Nodes, graph.Connections).Select(problem => path + ": " + problem));
            // A graph in blocks: every card in a frame, and the frames beside each other.
            var framed = SnapshotLayout.Frames(graph.Nodes, graph.Connections);
            var count = graph.Nodes.Count(node => node.Kind != GraphNodeKind.Comment && node.Kind.Value is not ("Reroute" or "NamedRerouteDeclaration" or "NamedRerouteUsage"));
            if (count >= GraphPlanBlocks.Required && framed.Count == 0) problems.Add($"{path}: {count} nodes and no blocks (comment frames and named reroutes)");
            if (framed.Count > 0)
            {
                foreach (var loose in graph.Nodes.Where(node => node.Kind != GraphNodeKind.Comment && !framed.ContainsKey(node.Id)))
                    problems.Add($"{path}: {loose.Name} is in no frame");
                var areas = graph.Nodes.Where(node => framed.Values.Contains(node.Id)).Select(node => (node.Name, Area: new Rect(node.X, node.Y,
                    node.Parameters!.Single(value => value.Id == "width").Value.GetDouble(), node.Parameters!.Single(value => value.Id == "height").Value.GetDouble()))).ToArray();
                for (var i = 0; i < areas.Length; i++)
                    for (var j = i + 1; j < areas.Length; j++)
                        if (areas[i].Area.Intersects(areas[j].Area)) problems.Add($"{path}: the frames {areas[i].Name} and {areas[j].Name} overlap");
            }
            foreach (var node in graph.Nodes)
            {
                if (node.ChildGraph is { } child) Check(child, path + "/" + node.Name);
                if (node.Kind.Value == "GpuParticle") CheckKernels(node, path + "/" + node.Name);
            }
        }

        // The kernels of a GPU particle are graphs too. They cannot have comment frames: a large one is divided with Graph Groups.
        void CheckKernels(GraphNodeSnapshot particle, string path)
        {
            foreach (var kernel in GpuParticleEditorService.ReadProgram(particle).Kernels)
            {
                var count = kernel.Nodes.Count(node => node.Op != GpuOp.Reroute);
                if (count < GraphPlanBlocks.Required) continue;
                var name = path + "/" + kernel.Id;
                largeKernels.Add(name);
                if (!LargeKernels.TryGetValue(name, out var known)) problems.Add($"{name}: {count} nodes in one kernel; put parts of it into Graph Groups");
                else if (count > known) problems.Add($"{name}: {count} nodes, more than the {known} it had; put parts of it into Graph Groups");
            }
        }
    }

    // Kernels that were this large before kernels were checked (#358). The list only gets shorter.
    private static readonly Dictionary<string, int> LargeKernels = new()
    {
        ["GpuCurlTurbulence/GpuCurlTurbulence/update"] = 47,
        ["GpuFireworks/Stars/spawn"] = 54,
        ["GpuPointSetBand/Dots/spawn"] = 224,
        ["GpuPointSetBand/Dots/update"] = 113
    };

    private static void VerifyRerouteAndHorizontalPlacement()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var created = Enumerable.Range(0, 6).Select(_ => graph.CreateNode(GraphNodeKind.Float)).ToArray();
        Require(created.All(node => Math.Abs(node.Y - 80) < 0.01) &&
                created.Zip(created.Skip(1)).All(pair => pair.First.X < pair.Second.X),
            "Default node creation must stay horizontal left-to-right without 4-column wrapping.");

        var sum = graph.CreateNode(GraphNodeKind.Add, 2200, 80);
        Require(graph.TryConnectNodes(created[0], sum, out _, "a"), "Connect float to add.");
        var originalBinary = VfxProgram.Compile(graph.CreateSnapshot()).ToBinary();
        var connection = graph.Connections.Single();
        var mid = new Point((connection.StartPoint.X + connection.EndPoint.X) * 0.5,
            (connection.StartPoint.Y + connection.EndPoint.Y) * 0.5);
        Require(GraphSceneLayer.HitTestConnection(graph, mid) == connection, "HitTestConnection must detect wire midpoint.");
        var reroute = graph.InsertRerouteOnConnection(connection, mid.X, mid.Y);
        Require(reroute is not null && reroute.IsReroute && graph.Connections.Count == 2,
            "InsertRerouteOnConnection must insert one reroute node and split the wire.");
        var reroutedBinary = VfxProgram.Compile(graph.CreateSnapshot()).ToBinary();
        Require(originalBinary.SequenceEqual(reroutedBinary), "Reroute bypass must compile identically.");
        Require(graph.History.Undo() && graph.Connections.Count == 1 && !graph.Nodes.Any(n => n.IsReroute),
            "Undo must restore the original wire.");
        Require(graph.History.Redo() && graph.Connections.Count == 2 && graph.Nodes.Any(n => n.IsReroute),
            "Redo must reapply the reroute node.");
    }

    // An AI gives blocks; the frames, the names of the values between them and all places are made here (#358).
    private static void VerifyPlanBlocks()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var provider = new ActiveGraphProvider(graph);
        graph.CreateNode(GraphNodeKind.Float, 80, 80);
        var before = graph.CreateSnapshot();
        LiberaFxMcpPlanNode Node(string key, string kind, string? block) => new(key, kind, "Value " + key, IsPolymorphic: false, Block: block);
        var nodes = new[] { Node("a", "Float", "first"), Node("b", "Add", "first"), Node("c", "Add", "second"), Node("d", "Add", "second"), Node("e", "Add", "third") };
        LiberaFxMcpPlanConnection[] wires = [new("a", "b", "a"), new("b", "c", "a"), new("b", "d", "b"), new("c", "d", "a"), new("b", "e", "a"), new("d", "e", "b")];
        LiberaFxMcpPlanBlock[] blocks = [new("first", "First", "What the first block does."), new("second", "Second"), new("third", "Third")];
        Complete(LiberaFxMcpTools.ApplyGraphPlan(provider, nodes, wires, blocks: blocks));
        var after = graph.CreateSnapshot();
        var added = after.Nodes.Where(node => before.Nodes.All(old => old.Id != node.Id)).ToArray();
        Require(added.Count(node => node.Kind == GraphNodeKind.Comment) == 3 && added.Count(node => node.Kind.Value == "NamedRerouteDeclaration") == 2 &&
            added.Count(node => node.Kind.Value == "NamedRerouteUsage") == 3, "Three blocks, two values between them and three places that use one.");
        var frames = SnapshotLayout.Frames(added, after.Connections);
        Require(added.Where(node => node.Kind != GraphNodeKind.Comment).All(node => frames.ContainsKey(node.Id)) &&
            !SnapshotLayout.Problems(added, after.Connections).Any(), "Every node of a plan with blocks is inside its frame, and none on another.");
        Require(after.Connections.All(wire => frames[wire.SourceNodeId] == frames[wire.TargetNodeId]), "No wire goes from block to block.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) && graph.History.Redo(), "A plan with blocks is one edit.");
        // The same plan again: the names of its values are free ones.
        Complete(LiberaFxMcpTools.ApplyGraphPlan(provider, nodes, wires, blocks: blocks));
        var all = graph.CreateSnapshot();
        Require(all.Nodes.Count(node => node.Kind.Value == "NamedRerouteDeclaration") == 4, "The second plan has its own values.");

        void Refused(string why, IReadOnlyList<LiberaFxMcpPlanNode> some, IReadOnlyList<LiberaFxMcpPlanBlock>? of)
        {
            try { Complete(LiberaFxMcpTools.ApplyGraphPlan(provider, some, [], layout: "flow", blocks: of)); }
            catch (ModelContextProtocol.McpException) { Require(GraphSnapshot.ContentEquals(all, graph.CreateSnapshot()), "A refused plan changed the graph."); return; }
            throw new InvalidOperationException(why);
        }
        Refused("A large plan without blocks was taken.", [.. Enumerable.Range(0, 40).Select(index => Node("n" + index, "Add", null))], null);
        Refused("A node without a block was taken.", [Node("a", "Float", null)], [blocks[0]]);
        Refused("A block without a node was taken.", [Node("a", "Float", "first")], blocks);
        Refused("A place inside a block was taken.", [Node("a", "Float", "first") with { X = 1, Y = 1 }], [blocks[0]]);
    }

    private static void VerifyPlanAndGeometry()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var provider = new ActiveGraphProvider(graph);
        var prior = graph.CreateNode(GraphNodeKind.Float, 80, 80);
        var before = graph.CreateSnapshot();
        var nodes = Enumerable.Range(0, 8).Select(index => new LiberaFxMcpPlanNode("n" + index, "Add",
            "Long readable stage " + index + " with descriptive author text", IsPolymorphic: false)).ToArray();
        var edges = Enumerable.Range(1, 7).Select(index =>
            new LiberaFxMcpPlanConnection("n" + (index - 1), "n" + index, "a")).ToArray();
        Complete(LiberaFxMcpTools.ApplyGraphPlan(provider, nodes, edges, layout: "flow"));
        var added = graph.Nodes.Where(node => !before.Nodes.Any(original => original.Id == node.Id)).ToArray();
        Require(added.Length == 8 && added.Zip(added.Skip(1)).All(pair => pair.First.X < pair.Second.X) &&
            prior.X == 80 && prior.Y == 80, "Flow plans must only position their new nodes.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()) && graph.History.Redo(),
            "Creation plus automatic layout must share one history edit.");
        var fork = graph.CreateNode(GraphNodeKind.Add, 900, 200);
        var merge = graph.CreateNode(GraphNodeKind.Add, 1200, 200);
        var first = graph.GetNode(added[0].Id);
        var second = graph.GetNode(added[1].Id);
        Require(graph.TryConnectNodes(first, fork, out _, "a") &&
            graph.TryConnectNodes(fork, merge, out _, "a") &&
            graph.TryConnectNodes(second, merge, out _, "b"), "Could not create branch/merge fixture.");
        var group = graph.CreateNode(GraphNodeKind.GraphGroup, -4000, -3000);
        graph.SetInlinePresentation(group, true, 880, 480);
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 1400, Height = 900, Content = view };
        window.Show();
        try
        {
            Pump(window);
            var preview = graph.PreviewLayout(graph.Nodes.Select(node => node.Id).ToArray(), originX: -2500, originY: -2000);
            graph.ApplyLayout(preview.PreviewId);
            Pump(window);
            var rendered = view.GetVisualDescendants().OfType<GraphNodeView>().ToArray();
            foreach (var node in graph.Nodes)
            {
                var visual = rendered.Single(item => ReferenceEquals(item.DataContext, node));
                var box = GraphFlowLayout.Bounds(node);
                Require(visual.Bounds.Height <= box.Height + 1 && visual.Bounds.Width <= box.Width + 1,
                    "Layout dimensions underestimated an actual rendered node.");
            }
            var boxes = graph.Nodes.Select(GraphFlowLayout.Bounds).ToArray();
            for (var index = 0; index < boxes.Length; index++)
                for (var other = index + 1; other < boxes.Length; other++)
                    Require(!boxes[index].Intersects(boxes[other]), "Flow layout overlaps rendered nodes or expanded groups.");
            var snapshot = graph.CreateSnapshot();
            view.FrameAll();
            Pump(window);
            CaptureReview(view, "flow-overview.png");
            graph.NavigateToNode([], group.Id);
            Pump(window);
            CaptureReview(view, "flow-group.png");
            Require(GraphSnapshot.ContentEquals(snapshot, graph.CreateSnapshot()),
                "Framing a wide graph or selected node must not reposition it.");
        }
        finally { window.Close(); }
    }

    // #476: a card with a short name is as wide as the labels of its exposed values need, and the layout reckons with that.
    private static void VerifyExposedPins()
    {
        foreach (var (kind, value) in new[] { (4u, 0), (6u, 4), (16u, 0) })
        {
            var recipe = ProceduralResourceSchema.Default("ProceduralMaterial") with
            {
                Operations = [new() { Id = Guid.NewGuid(), Kind = 1, Values = [1, 1, 1, 1] }, new() { Id = Guid.NewGuid(), Kind = kind, InputA = 1, Values = [1, 1, 1, 1, 1, 1, 1, 1], Exposed = 1u << value }],
                OutputRegister = 2
            };
            var definition = GraphNodeDefinition.Find(new("ProceduralMaterial"))!;
            var node = ProceduralGraph.WithRecipe(new(Guid.NewGuid(), definition.Kind, "Line", 0, 0, definition.PortType, definition.PortCategory), recipe, ownStages: false);
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            graph.InitializeFromSnapshot(new([node], []));
            var real = graph.Nodes.Single().RenderedWidth;
            var reckoned = SnapshotLayout.Sizes([node], [])[node.Id].Width;
            Require(Math.Abs(real - reckoned) < 1, $"A material with an exposed value of image node {kind} is {real} wide, and the layout reckons with {reckoned}.");
        }
    }

    // #557: three cards that no sample had, each against its real card.
    private static void VerifySpecialCards()
    {
        static GraphNodeSnapshot Card(string kind, string name, GraphSnapshot? child = null)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.TypeName == kind && item.Namespace == "LiberaFx");
            return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child);
        }
        static GraphNodeSnapshot Group(params string[] pins) => Card("GraphGroup", "Group", new([.. pins.Select(pin => Card("GroupInputFloat", pin)), Card("GroupOutputFloat", "Result")], []));
        // A particle that draws nothing, or only lights, has no pin for a Material, whose line and long name make the others large.
        var bare = Card("CpuParticle", "Nothing to draw", new([], []));
        // Pins named "Ring: bend" and "Ring: throw" stand below one line "Ring"; another name begins another line, and a plain one has none.
        var (headed, plain) = (Group("Ring: bend", "Ring: throw", "Any point: bend", "Turn"), Group("Ring, bend", "Ring, throw", "Any point, bend", "Turn"));
        // The pins of a noise show longer names than its definition has.
        var noise = Card("Fbm", "Noise");
        var place = Card("FloatX3", "Place");
        GraphNodeSnapshot[] nodes = [bare, headed, plain, noise with { X = 900 }, place];
        GraphConnectionSnapshot[] wires = [new(place.Id, noise.Id, "position")];
        var sizes = SnapshotLayout.Sizes(nodes, wires);
        Require(sizes[headed.Id].Height - sizes[plain.Id].Height == 48, $"Two lines above pins are reckoned with {sizes[headed.Id].Height - sizes[plain.Id].Height}, not 48.");
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(new([.. nodes.Select((node, index) => node with { X = 800 * index })], wires));
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 3600, Height = 1500, Content = view };
        window.Show();
        try
        {
            Pump(window);
            view.FrameAll();
            Pump(window);
            foreach (var (name, node, tooHigh) in new[] { ("bare particle", bare, 12), ("group with lines above its pins", headed, 40), ("group with plain pins", plain, 40), ("noise", noise, 12) })
            {
                var real = view.GetVisualDescendants().OfType<GraphNodeView>().Single(card => card.DataContext is GraphNodeViewModel model && model.Id == node.Id).Bounds;
                var size = sizes[node.Id];
                Require(size.Width >= real.Width - 1 && size.Width <= real.Width + 10 && size.Height >= real.Height - 1 && size.Height <= real.Height + tooHigh,
                    $"The {name} is {real.Width:0} x {real.Height:0}, and the layout reckons with {size.Width:0} x {size.Height:0}.");
            }
        }
        finally { window.Close(); }
    }

    // The size a layout reckons with, against the real card: each kind of node in the samples, with each set of wired inputs.
    public static void VerifyCardSizes(int part = -1)
    {
        var root = AppContext.BaseDirectory;
        while (!Directory.Exists(Path.Combine(root, "Assets", "Samples"))) root = Path.GetDirectoryName(root) ?? throw new DirectoryNotFoundException("Assets/Samples");
        var seen = new HashSet<string>();
        var problems = new List<string>();
        var measured = 0;
        var pointSet = LocalizationService.Shared.Get("Procedural.PointSetPreview");
        var view = new GraphEditorView();
        var window = new Window { Width = 3600, Height = 1500, Content = view };
        window.Show();
        try
        {
            foreach (var file in Directory.GetFiles(Path.Combine(root, "Assets", "Samples"), "*.lfxproj").Order().Where((_, index) => index % 4 == part || part < 0))
            {
                using var stream = new MemoryStream(File.ReadAllBytes(file));
                var whole = new ProjectFileService().LoadAsync(stream).GetAwaiter().GetResult().Graph;
                var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
                workspace.InitializeFromSnapshot(whole);
                view.DataContext = null;
                Visit(whole, workspace, []);
            }
        }
        finally { window.Close(); }
        Require(problems.Count == 0, $"{problems.Count} of {measured} cards have another size than the layout reckons with: " + string.Join("; ", problems.Take(400)));
        Console.WriteLine($"Card sizes: {measured} kinds of card.");

        void Visit(GraphSnapshot graph, GraphWorkspaceViewModel workspace, Guid[] path)
        {
            var wires = graph.Connections.ToLookup(edge => edge.TargetNodeId, edge => edge.TargetPortId ?? "");
            var fresh = graph.Nodes.Where(node => node.Kind != GraphNodeKind.Comment && seen.Add(node.Kind.Value + ":" + string.Join(",", wires[node.Id].Order()))).Select(node => node.Id).ToHashSet();
            if (fresh.Count > 0)
            {
                workspace.NavigateToNode(path, fresh.First());
                view.DataContext = workspace;
                Pump(window);
                view.FrameAll();
                Pump(window);
                // Pictures are drawn in the background. One that is there already may have a line below it that says how to read
                // its values, or why a model and its result have none here (it reads a Point Set); the sizes are without it. No job runs between this and the measuring.
                foreach (var node in workspace.Nodes.Where(node => node.HasPicture))
                {
                    Require(!node.HasPictureProblem || node.PictureProblem == pointSet, $"The picture of {node.Definition.Kind.Value} failed: {node.PictureProblem}");
                    node.SetPicture(node.Picture);
                }
                window.UpdateLayout();
                var sizes = SnapshotLayout.Sizes(graph.Nodes, graph.Connections);
                foreach (var card in view.GetVisualDescendants().OfType<GraphNodeView>().Where(card => card.IsEffectivelyVisible)) // not the levels that are kept
                    if (card.DataContext is GraphNodeViewModel node && fresh.Contains(node.Id))
                    {
                        measured++;
                        var size = sizes[node.Id];
                        if (size.Width < card.Bounds.Width - 4 || size.Height < card.Bounds.Height - 4 || size.Height > card.Bounds.Height + 60 || size.Width > card.Bounds.Width + 220)
                            problems.Add($"{node.Definition.Kind.Value} [{string.Join(",", wires[node.Id])}] is {card.Bounds.Width:0} x {card.Bounds.Height:0}, not {size.Width:0} x {size.Height:0}");
                    }
            }
            foreach (var node in graph.Nodes) if (node.ChildGraph is { } child) Visit(child, workspace, [.. path, node.Id]);
        }
    }

    /// <summary>Draws one graph of a project in the real editor view, and lists the cards that lie on each other there.</summary>
    public static void Show(string project, string path, string image)
    {
        _ = new ThemeSettingsService();
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        if (!File.Exists(project))
        {
            // A standard module by its name, in a group that is not linked: a linked one opens only with its library.
            var module = new StandardGroupAssetLibrary().LoadAll(out _).Single(asset => asset.Name == project);
            var group = GraphNodeDefinition.Find(GraphNodeKind.GraphGroup)!;
            graph.InitializeFromSnapshot(new([new(Guid.NewGuid(), group.Kind, project, 0, 0, group.PortType, group.PortCategory, ChildGraph: module.Graph)], []));
            path = project;
        }
        else
        {
            using var stream = new MemoryStream(File.ReadAllBytes(project));
            graph.InitializeFromSnapshot(new ProjectFileService().LoadAsync(stream).GetAwaiter().GetResult().Graph);
        }
        foreach (var name in path.Split('/', StringSplitOptions.RemoveEmptyEntries)) graph.EnterGraph(graph.Nodes.Single(node => node.Name == name));
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 3600, Height = 1500, Content = view };
        window.Show();
        try
        {
            Pump(window);
            view.FrameAll();
            Pump(window);
            for (var wait = 0; wait < 200 && graph.Nodes.Any(node => node.HasPicture && node.Picture is null && !node.HasPictureProblem); wait++)
            {
                Thread.Sleep(50);
                Pump(window);
            }
            var cards = view.GetVisualDescendants().OfType<GraphNodeView>().Where(card => card.DataContext is GraphNodeViewModel { IsComment: false })
                .Select(card => (Node: (GraphNodeViewModel)card.DataContext!, card.Bounds.Width, card.Bounds.Height)).ToArray();
            Console.WriteLine($"{cards.Length} of {graph.Nodes.Count} cards drawn; widest {cards.Max(card => card.Width):0}, tallest {cards.Max(card => card.Height):0}");
            foreach (var card in cards)
            {
                var estimate = GraphFlowLayout.Bounds(card.Node);
                Console.WriteLine($"card {card.Node.Definition.Kind.Value} {card.Width:0} x {card.Height:0}, ports {card.Node.InputPorts.Count}/{card.Node.OutputPorts.Count}, layout {estimate.Width:0} x {estimate.Height:0}");
            }
            var boxes = cards.Select(card => (card.Node.Name, Box: new Rect(card.Node.X, card.Node.Y, card.Width, card.Height))).ToArray();
            for (var i = 0; i < boxes.Length; i++)
                for (var j = i + 1; j < boxes.Length; j++)
                    if (boxes[i].Box.Intersects(boxes[j].Box)) Console.WriteLine($"overlap {boxes[i].Name} | {boxes[j].Name}: {boxes[i].Box.Intersect(boxes[j].Box).Size}");
            using var bitmap = new RenderTargetBitmap(new PixelSize(3 * 3600, 3 * 1500), new Vector(288, 288)); // large enough to read a part
            bitmap.Render(view);
            bitmap.Save(image, PngBitmapEncoderOptions.Default);
        }
        finally { window.Close(); }
    }

    /// <summary>How long the editor takes to open a graph inside a node: the first time, and again after leaving it.</summary>
    /// <param name="cardsBefore">Tries what it would bring to make one card of each kind in idle time beforehand.</param>
    public static void OpenTimes(string project, string path, bool cardsBefore = false)
    {
        _ = new ThemeSettingsService();
        using var stream = new MemoryStream(File.ReadAllBytes(project));
        var whole = new ProjectFileService().LoadAsync(stream).GetAwaiter().GetResult().Graph;
        var names = path.Split('/', StringSplitOptions.RemoveEmptyEntries);
        if (cardsBefore) MakeCardsBefore(whole);
        var closed = new List<WeakReference>();
        for (var round = 0; round < 3; round++)
        {
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            graph.InitializeFromSnapshot(whole);
            var view = new GraphEditorView { DataContext = graph };
            var window = new Window { Width = 1600, Height = 900, Content = view };
            window.Show();
            try
            {
                foreach (var name in names[..^1]) graph.EnterGraph(graph.Nodes.Single(node => node.Name == name));
                Pump(window);
                for (var visit = 0; visit < 2; visit++)
                {
                    var (methods, compiling, bytes, collections) = Costs();
                    var processor = Environment.CpuUsage.TotalTime;
                    var cleaning = GC.GetTotalPauseDuration();
                    var clock = System.Diagnostics.Stopwatch.StartNew();
                    graph.EnterGraph(graph.Nodes.Single(node => node.Name == names[^1]));
                    var model = clock.Elapsed.TotalMilliseconds;
                    Dispatcher.UIThread.RunJobs(DispatcherPriority.Loaded); // everything before the filling of the outlines
                    var shown = clock.Elapsed.TotalMilliseconds;
                    var outlines = Cards(view).Count(card => card.IsOutline);
                    // What the user looks at: the cards in the window. And the longest time that a click has to wait.
                    var area = new Rect(view.Bounds.Size);
                    var seen = Cards(view).Where(card => card.IsOutline &&
                        card.TransformToVisual(view) is { } place && new Rect(card.Bounds.Size).TransformToAABB(place).Intersects(area)).ToArray();
                    var (ready, step, pause) = (seen.Length == 0 ? shown : 0d, clock.Elapsed.TotalMilliseconds, 0d);
                    var (cleaned, ownPause) = (GC.GetTotalPauseDuration(), 0d); // the pause without the time of the garbage collector
                    void Look()
                    {
                        var now = clock.Elapsed.TotalMilliseconds;
                        ownPause = Math.Max(ownPause, now - step - (GC.GetTotalPauseDuration() - cleaned).TotalMilliseconds);
                        (pause, step, cleaned) = (Math.Max(pause, now - step), now, GC.GetTotalPauseDuration());
                        if (ready == 0 && seen.All(card => !card.IsOutline)) ready = now;
                        if (Cards(view).Count(card => !card.IsOutline && card.IsEffectivelyVisible) < graph.Nodes.Count)
                            Dispatcher.UIThread.Post(Look, DispatcherPriority.Background);
                    }
                    Dispatcher.UIThread.Post(Look, DispatcherPriority.Background);
                    Dispatcher.UIThread.RunJobs();
                    var jobs = clock.Elapsed.TotalMilliseconds;
                    window.UpdateLayout();
                    var layout = clock.Elapsed.TotalMilliseconds;
                    Dispatcher.UIThread.RunJobs();
                    var all = clock.Elapsed.TotalMilliseconds;
                    var cards = Cards(view).Where(card => card.IsEffectivelyVisible).ToArray();
                    Console.WriteLine($"round {round} visit {visit}: {graph.Nodes.Count} nodes, {cards.Length} cards, {cards.Sum(card => card.GetVisualDescendants().Count())} controls; " +
                        $"model {model:0}, shown {shown:0} ({outlines} outlines), jobs {jobs - model:0}, layout {layout - jobs:0}, after {all - layout:0}, all {all:0} ms; processor {(Environment.CpuUsage.TotalTime - processor).TotalMilliseconds:0} ms, " +
                        $"compiled {Costs().Methods - methods} methods in {(Costs().Compiling - compiling).TotalMilliseconds:0} ms, allocated {(Costs().Bytes - bytes) / 1e6:0} MB, {Costs().Collections - collections} collections of {(GC.GetTotalPauseDuration() - cleaning).TotalMilliseconds:0} ms");
                    clock.Restart();
                    graph.NavigateToGraph(names.Length - 1);
                    Pump(window);
                    var back = clock.Elapsed.TotalMilliseconds;
                    Console.WriteLine($"  round {round} visit {visit}: in view {seen.Length} outlines, ready {ready:0}, longest pause {pause:0}, without the collector {ownPause:0}, back {back:0} ms, " +
                        $"kept {GC.GetTotalMemory(forceFullCollection: true) / 1e6:0} MB");
                }
            }
            finally { window.Close(); graph.Dispose(); }
            closed.Add(new WeakReference(view));
        }
        Dispatcher.UIThread.RunJobs();
        GC.Collect();
        GC.WaitForPendingFinalizers();
        GC.Collect();
        Console.WriteLine($"closed windows still in memory: {closed.Count(view => view.IsAlive)} of {closed.Count}"); // the last one can still be on the stack
        if (int.TryParse(Environment.GetEnvironmentVariable("LFX_OPEN_TIMES_WAIT"), out var seconds)) Thread.Sleep(seconds * 1000); // for a heap dump
    }

    // Not GetVisualDescendants: that walks through every control inside the cards, after each step of the filling.
    private static IEnumerable<GraphNodeView> Cards(Visual view) => view is GraphNodeView card ? [card] : view.GetVisualChildren().SelectMany(Cards);

    private static void MakeCardsBefore(GraphSnapshot whole)
    {
        var clock = System.Diagnostics.Stopwatch.StartNew();
        var before = Costs();
        static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) =>
            graph.Nodes.Concat(graph.Nodes.Where(node => node.ChildGraph is not null).SelectMany(node => All(node.ChildGraph!)));
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var window = new Window { Width = 1600, Height = 900, Content = new GraphEditorView { DataContext = graph } };
        window.Show();
        var made = 0;
        foreach (var kind in All(whole).Select(node => node.Kind).Distinct())
            if (graph.CanCreateNode(kind, out string? _)) { graph.CreateNode(kind, made % 8 * 300, made / 8 * 300); made++; Pump(window); }
        window.Close();
        var after = Costs();
        Console.WriteLine($"cards beforehand: {made} kinds, {clock.Elapsed.TotalMilliseconds:0} ms; compiled {after.Methods - before.Methods} methods, allocated {(after.Bytes - before.Bytes) / 1e6:0} MB");
    }

    // What does not depend on how busy the machine is, or shows how much of a time is the compilation of code used for the first time.
    private static (long Methods, TimeSpan Compiling, long Bytes, int Collections) Costs() => (System.Runtime.JitInfo.GetCompiledMethodCount(currentThread: true),
        System.Runtime.JitInfo.GetCompilationTime(currentThread: true), GC.GetAllocatedBytesForCurrentThread(), GC.CollectionCount(0));

    private static void Pump(Window window)
    {
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
    }
    private static void CaptureReview(Control view, string name)
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_LAYOUT_REVIEW") is not { Length: > 0 } directory) return;
        if (!Path.IsPathFullyQualified(directory)) throw new ArgumentException("Use an absolute review output path.");
        Directory.CreateDirectory(directory);
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)view.Bounds.Width, (int)view.Bounds.Height));
        bitmap.Render(view);
        using var stream = File.Create(Path.Combine(directory, name));
        bitmap.Save(stream, PngBitmapEncoderOptions.Default);
    }
    private static T Complete<T>(Task<T> task)
    {
        if (!task.IsCompleted)
        {
            var frame = new DispatcherFrame();
            using var timeout = DispatcherTimer.RunOnce(() => frame.Continue = false, TimeSpan.FromSeconds(15));
            _ = task.ContinueWith(_ => Dispatcher.UIThread.Post(() => frame.Continue = false), TaskScheduler.Default);
            Dispatcher.UIThread.PushFrame(frame);
        }
        if (!task.IsCompleted) throw new TimeoutException("Layout MCP timed out.");
        return task.GetAwaiter().GetResult();
    }
    private static void Reject(Action action)
    {
        try { action(); }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException) { return; }
        throw new InvalidOperationException("Stale layout was accepted.");
    }
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
