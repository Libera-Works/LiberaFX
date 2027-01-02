using System.Text.Json;
using Avalonia.Controls;
using Avalonia.LogicalTree;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

// Draw order (docs/design/sort-order.md §1, §3, #130): the hidden sortGroup / sortOrder renderer parameters, scope Sort
// Groups (root SortGroups, a Spawnable Group's sortGroups), the append rule, Draw Stack edits (one undo step each), the
// package (target.group / target.order as the place in the Draw Stack, render configuration sortGroups) and the Draw Order screen.
public static partial class DrawOrderTests
{
    private const string Slot = "Distortion";

    public static void Run()
    {
        RenderTargets.ResetCurrent();
        Parameters();
        Groups();
        PackageRanks();
        PackageGroups();
        OtherRenderers();
        SpawnableScopes();
        PlacesInTheStack();
        Edits();
        AppendRule();
        Persistence();
        Mcp();
        RenderViewScopes();
        ProjectRenderViewNames();
        Screen();
        Console.WriteLine("Draw order: parameters, groups, package ranks, Spawnable scopes, edits, append rule, persistence and the Draw Stack screen passed.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void Parameters()
    {
        foreach (var definition in GraphNodeDefinition.All.Where(item => item.RendererCards is { Count: > 0 }))
        {
            Require(definition.Parameters.Single(p => p.Id == DrawOrder.GroupParameterId) is { Hidden: true, Type: "string" } group &&
                group.DefaultValue.GetString() == "", $"{definition.TypeName} has the hidden sortGroup parameter (\"\" = first group).");
            Require(definition.Parameters.Single(p => p.Id == DrawOrder.OrderParameterId) is { Hidden: true, Type: "int" } order &&
                order.DefaultValue.GetInt32() == 0, $"{definition.TypeName} has the hidden sortOrder parameter.");
        }
        Require(GraphNodeDefinition.Find(GraphNodeKind.SpawnableGroup)!.Parameters.Single(p => p.Id == DrawOrder.ScopeGroupsParameterId)
            is { Hidden: true, Type: "string" }, "A Spawnable Group has the hidden sortGroups parameter.");
    }

    private static void Groups()
    {
        Require(DrawOrder.Effective(null).Single() is { Name: "Default", GlobalOrder: 0 } && DrawOrder.Effective([]).Count == 1,
            "No groups means one Default group with Global Order 0.");
        var json = DrawOrder.Serialize([new("Front", 0), new("Water", 10)]);
        Require(json == """[{"name":"Front","globalOrder":0},{"name":"Water","globalOrder":10}]""", "Sort Groups serialize as {name, globalOrder}: " + json);
        Require(DrawOrder.Parse(json)!.SequenceEqual([new SortGroup("Front", 0), new SortGroup("Water", 10)]) && DrawOrder.Parse("") is null,
            "Sort Groups round-trip; an empty parameter is the default.");
        Rejected(() => DrawOrder.Validate([new("1st")]), "starts with a letter", "A group name starting with a digit");
        Rejected(() => DrawOrder.Validate([new("Front"), new("front")]), "defined twice", "Duplicate group names");
        Rejected(() => DrawOrder.Validate([new("Front", 200)]), "Global Order", "A Global Order out of range");
        Require(DrawOrder.GroupIndex([new("Front"), new("Water")], "Water") == 1 && DrawOrder.GroupIndex([new("Front"), new("Water")], "") == 0 &&
            DrawOrder.GroupIndex([new("Front"), new("Water")], "Gone") == 0, "\"\" and unknown names are the first group.");
    }

    // A CPU particle (default sprite renderer) with its renderer's sort parameters and Target set.
    private static GraphNodeSnapshot Particle(string name, int? order = null, string? group = null, string? slot = null)
    {
        RenderTargetTests.CpuSample(out var system, slot, material: false);
        return WithRenderer(system with { Name = name }, order, group);
    }

    private static GraphNodeSnapshot WithRenderer(GraphNodeSnapshot container, int? order = null, string? group = null)
    {
        GraphSnapshot Visit(GraphSnapshot graph) => graph with
        {
            Nodes = graph.Nodes.Select(node => DrawOrder.IsRenderer(node.Kind)
                ? node with { Parameters = Set(Set(node.Parameters, DrawOrder.OrderParameterId, "int", order), DrawOrder.GroupParameterId, "string", group) }
                : node.ChildGraph is { } child && node.Kind != GraphNodeKind.SpawnableGroup ? node with { ChildGraph = Visit(child) } : node).ToArray()
        };
        return container with { ChildGraph = Visit(container.ChildGraph!) };
    }

    private static IReadOnlyList<NodeParameterSnapshot>? Set<T>(IReadOnlyList<NodeParameterSnapshot>? parameters, string id, string type, T? value) =>
        value is null ? parameters : [.. (parameters ?? []).Where(p => p.Id != id), new(id, type, JsonSerializer.SerializeToElement(value))];

    private static JsonElement Render(GraphSnapshot graph)
    {
        using var scene = JsonDocument.Parse(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)).RootRenderConfiguration);
        return scene.RootElement.Clone();
    }

    private static JsonElement Target(JsonElement render, Guid system) => render.GetProperty("cpuParticles").EnumerateArray()
        .Single(entry => entry.TryGetProperty("systemNodeId", out var id) && id.GetGuid() == system).GetProperty("target");

    private static string Groups(JsonElement render) => render.GetProperty(DrawOrderLowering.GroupsProperty).GetRawText();

    private static void PackageRanks()
    {
        // sortOrder 5, 2, 2, 9 → dense ranks 2, 0, 1 (tie: graph order), 3; one under the slot ranks on its own.
        var a = Particle("A", 5);
        var b = Particle("B", 2);
        var c = Particle("C", 2);
        var d = Particle("D", 9);
        var s = Particle("S", 7, slot: Slot);
        var render = Render(new GraphSnapshot([a, b, c, d, s], []) { AutoDestroyWhenIdle = false });
        int Order(GraphNodeSnapshot node) => Target(render, node.Id).GetProperty("order").GetInt32();
        Require(Order(b) == 0 && Order(c) == 1 && Order(a) == 2 && Order(d) == 3,
            $"Framebuffer ranks are dense, ties keep graph order: A {Order(a)}, B {Order(b)}, C {Order(c)}, D {Order(d)}.");
        var framebuffer = Target(render, a.Id);
        Require(framebuffer.GetProperty("kind").GetString() == "framebuffer" && framebuffer.GetProperty("group").GetInt32() == 0,
            "A Framebuffer target carries its Sort Group index: " + framebuffer.GetRawText());
        var slot = Target(render, s.Id);
        Require(slot.GetProperty("slot").GetString() == Slot && slot.GetProperty("order").GetInt32() == 0 && !slot.TryGetProperty("group", out _),
            "A slot target carries its own rank and no group: " + slot.GetRawText());
        Require(Groups(render) == """[{"name":"Default","globalOrder":0}]""" &&
            render.GetProperty(RenderTargetCompilation.SlotsProperty)[0].GetString() == Slot,
            "The render configuration lists the Default Sort Group (and the slot): " + render.GetRawText());
        var slotOnly = Render(new GraphSnapshot([Particle("S", slot: Slot)], []) { AutoDestroyWhenIdle = false });
        Require(!slotOnly.TryGetProperty(DrawOrderLowering.GroupsProperty, out _),
            "Without a Framebuffer renderer the scope lists no Sort Groups.");
    }

    private static void PackageGroups()
    {
        var front = Particle("Front", 3, "Front");
        var water = Particle("Water", 8, "Water");
        var lost = Particle("Lost", 1, "Gone");
        var graph = new GraphSnapshot([front, water, lost], [])
        {
            AutoDestroyWhenIdle = false,
            SortGroups = [new("Front", 0), new("Water", 10)]
        };
        var render = Render(graph);
        Require(Target(render, water.Id).GetProperty("group").GetInt32() == 1 && Target(render, water.Id).GetProperty("order").GetInt32() == 2,
            "A renderer in Water is group 1 and after those of Front.");
        Require(Target(render, lost.Id).GetProperty("group").GetInt32() == 0 && Target(render, lost.Id).GetProperty("order").GetInt32() == 0 &&
            Target(render, front.Id).GetProperty("order").GetInt32() == 1,
            "An unknown group name compiles into the first group and ranks there.");
        Require(Groups(render) == """[{"name":"Front","globalOrder":0},{"name":"Water","globalOrder":10}]""",
            "The render configuration lists the root's Sort Groups: " + Groups(render));
    }

    private static void OtherRenderers()
    {
        // Direct Draw items and GPU renderer bindings carry the same target fields.
        var direct = RenderTargetTests.DirectSample(out var draw, null);
        var drawTarget = Target(Render(direct), draw.Id);
        Require(drawTarget.GetProperty("group").GetInt32() == 0 && drawTarget.GetProperty("order").GetInt32() == 0,
            "A Direct Draw item carries group and order: " + drawTarget.GetRawText());

        var gpuGraph = RenderTargetTests.GpuSample(out var gpu, null);
        gpuGraph = gpuGraph with
        {
            Nodes = gpuGraph.Nodes.Select(node => node.Id == gpu.Id ? WithRenderer(node, 0, "Water") : node).ToArray(),
            SortGroups = [new("Front", 0), new("Water", 4)]
        };
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(gpuGraph));
        using var payload = JsonDocument.Parse(package.RootGpuPrograms);
        var binding = payload.RootElement.GetProperty("programs")[0].GetProperty("delivery").GetProperty("rendererBindings")[0].GetProperty("target");
        Require(binding.GetProperty("group").GetInt32() == 1 && binding.GetProperty("order").GetInt32() == 0,
            "A GPU renderer binding carries its Sort Group and rank: " + binding.GetRawText());
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        Require(render.RootElement.GetProperty(DrawOrderLowering.GroupsProperty).GetArrayLength() == 2,
            "A GPU-only scope lists its Sort Groups too.");
    }

    private static GraphNodeSnapshot Node(GraphNodeKind kind, GraphSnapshot? child)
    {
        var definition = GraphNodeDefinition.Find(kind)!;
        return new(Guid.NewGuid(), kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child, Parameters: []);
    }

    /// <summary>The effect root (two particles) and a Spawnable "Debris" with its own Sort Groups and one particle.</summary>
    private static GraphSnapshot Document(out GraphNodeSnapshot debris, out GraphNodeSnapshot chunks, string? debrisGroups = null)
    {
        chunks = Particle("Chunks", 0, "Heavy");
        debris = Node(GraphNodeKind.SpawnableGroup, new GraphSnapshot([chunks], [])) with
        {
            Name = "Debris",
            Parameters = debrisGroups is null ? [] : [new(DrawOrder.ScopeGroupsParameterId, "string", JsonSerializer.SerializeToElement(debrisGroups))]
        };
        var spawn = Node(GraphNodeKind.InputSignal, null) with
        {
            Parameters = [new NodeParameterSnapshot("name", "string", JsonSerializer.SerializeToElement("spawn"))]
        };
        return new GraphSnapshot([spawn, Particle("Smoke", 0), Particle("Sparks", 1), debris], [new(spawn.Id, debris.Id, "spawn", "then")])
        {
            AutoDestroyWhenIdle = false
        };
    }

    private static void SpawnableScopes()
    {
        var document = Document(out var debris, out var chunks, DrawOrder.Serialize([new("Light", 0), new("Heavy", 3)]));
        var scopes = DrawOrder.Build(document);
        Require(scopes.Count == 2 && scopes[0].GroupId is null && scopes[0].Entries.Count == 2 &&
            scopes[1].GroupId == debris.Id && scopes[1].Entries.Single().Owner?.Id == chunks.Id && scopes[1].Groups.Count == 2,
            "The root and the Spawnable are separate scopes; the Spawnable's renderers are its own.");
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(document));
        using var render = JsonDocument.Parse(package.Templates.Single(item => item.ContainerId == debris.Id).RenderConfiguration);
        var target = Target(render.RootElement, chunks.Id);
        Require(target.GetProperty("group").GetInt32() == 1 && target.GetProperty("order").GetInt32() == 0 &&
            render.RootElement.GetProperty(DrawOrderLowering.GroupsProperty).GetRawText() ==
                """[{"name":"Light","globalOrder":0},{"name":"Heavy","globalOrder":3}]""",
            "The Spawnable's package lists its own Sort Groups, its renderer indexes them and is counted from 0 (Core puts the scopes in a row): " + target.GetRawText());
        using var plain = JsonDocument.Parse(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(Document(out var plainDebris, out _))).Templates
            .Single(item => item.ContainerId == plainDebris.Id).RenderConfiguration);
        Require(plain.RootElement.GetProperty(DrawOrderLowering.GroupsProperty).GetRawText() == """[{"name":"Default","globalOrder":0}]""",
            "A Spawnable without Sort Groups has Default.");
        Rejected(() => SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(Document(out _, out _, "not json"))), "Sort Group", "A broken sortGroups parameter");
    }

    private static GraphWorkspaceViewModel Workspace(GraphSnapshot graph, UndoRedoManager? history = null)
    {
        var workspace = new GraphWorkspaceViewModel(history ?? new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        return workspace;
    }

    private static DrawOrderEntry Entry(GraphWorkspaceViewModel graph, string owner) =>
        graph.DrawOrderScopes().SelectMany(scope => scope.Entries).Single(entry => (entry.Owner ?? entry.Renderer).Name == owner);

    private static string[] Stack(GraphWorkspaceViewModel graph, Guid? scope = null, int group = 0) =>
        graph.DrawOrderScopes().Single(item => item.GroupId == scope).Section(null, group).Select(entry => (entry.Owner ?? entry.Renderer).Name).ToArray();

    private static void Edits()
    {
        var graph = Workspace(Document(out var debris, out _));
        var history = graph.History;
        Require(Stack(graph).SequenceEqual(["Smoke", "Sparks"]), "The root stack is Smoke, Sparks.");
        var before = graph.CreateSnapshot();
        Require(graph.MoveDrawOrderEntry(Entry(graph, "Sparks").Renderer.Id, null, 0) && Stack(graph).SequenceEqual(["Sparks", "Smoke"]),
            "Dragging Sparks to the top draws it first.");
        Require(DrawOrder.Order(Entry(graph, "Sparks").Renderer.Parameters) == 0 && DrawOrder.Order(Entry(graph, "Smoke").Renderer.Parameters) == 1,
            "A drag rewrites the section's sortOrder 0..n-1.");
        Require(history.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo step restores the order.");
        Require(history.Redo() && Stack(graph).SequenceEqual(["Sparks", "Smoke"]), "Redo moves it again.");

        Require(graph.AddSortGroup(null) && graph.DrawOrderScopes()[0].Groups.Select(g => g.Name).SequenceEqual(["Default", "Group1"]),
            "+ Add Sort Group appends Group1.");
        Require(graph.MoveDrawOrderEntry(Entry(graph, "Smoke").Renderer.Id, 1, 0) && Stack(graph, group: 1).SequenceEqual(["Smoke"]) &&
            DrawOrder.Group(Entry(graph, "Smoke").Renderer.Parameters) == "Group1" && Stack(graph).SequenceEqual(["Sparks"]),
            "Dropping Smoke into Group1 changes its sortGroup.");
        Require(graph.RenameSortGroup(null, 1, "Water") && DrawOrder.Group(Entry(graph, "Smoke").Renderer.Parameters) == "Water",
            "Renaming a group renames it in its renderers.");
        Require(!graph.RenameSortGroup(null, 1, "Default") && !graph.RenameSortGroup(null, 1, "2bad"), "Duplicate or invalid names are refused.");
        Require(graph.SetSortGroupGlobalOrder(null, 1, 10) && graph.CreateSnapshot().SortGroups!.SequenceEqual([new SortGroup("Default", 0), new SortGroup("Water", 10)]),
            "Global Order is stored on the root's SortGroups.");
        Require(graph.MoveDrawOrderEntry(Entry(graph, "Smoke").Renderer.Id, 0, 0) && Stack(graph).SequenceEqual(["Smoke", "Sparks"]) &&
            DrawOrder.Group(Entry(graph, "Smoke").Renderer.Parameters) == "", "Back into the first group stores \"\".");
        Require(graph.MoveDrawOrderEntry(Entry(graph, "Smoke").Renderer.Id, 1, 0) && graph.RemoveSortGroup(null, 1) &&
            Stack(graph).SequenceEqual(["Sparks", "Smoke"]) && graph.CreateSnapshot().SortGroups is null,
            "Removing a group moves its renderers to the end of the first group; one Default group is stored as none.");
        Require(!graph.RemoveSortGroup(null, 0), "The last group cannot be removed.");

        // A Spawnable's groups live in its hidden parameter.
        Require(graph.AddSortGroup(debris.Id) && graph.RenameSortGroup(debris.Id, 1, "Heavy"), "A Spawnable gets its own group.");
        var stored = graph.CreateSnapshot().Nodes.Single(node => node.Id == debris.Id);
        Require(DrawOrder.StoredGroups(stored)!.Select(g => g.Name).SequenceEqual(["Default", "Heavy"]),
            "The Spawnable's Sort Groups are its sortGroups parameter.");
        Require(Stack(graph, debris.Id, 1).SequenceEqual(["Chunks"]), "Chunks named Heavy before it existed and now sits in it.");
        Rejected(() => DrawOrderEdits.Move(graph.CreateSnapshot(), Entry(graph, "Chunks").Renderer.Id, 5, 0), "Sort Group", "A move into a missing group");
        var summary = graph.DrawOrderSummary();
        Require(summary == "Effect: Default (2) | Debris: Default (0) · Heavy (1)", "The Draw Order card summary: " + summary);

        // #142: cross-Target drag moves a compatible renderer into a Render Texture slot and back to Framebuffer.
        var smokeId = Entry(graph, "Smoke").Renderer.Id;
        Require(graph.MoveDrawOrderEntry(smokeId, Slot, null, 0) &&
            RenderTargets.Slot(Entry(graph, "Smoke").Renderer.Parameters) == Slot &&
            Stack(graph).SequenceEqual(["Sparks"]) && graph.DrawOrderScopes()[0].Section(Slot, null).Select(e => (e.Owner ?? e.Renderer).Name).SequenceEqual(["Smoke"]),
            "MoveToTarget moves Smoke into the Distortion slot.");
        Require(graph.MoveDrawOrderEntry(smokeId, null, 0, 1) &&
            RenderTargets.Slot(Entry(graph, "Smoke").Renderer.Parameters) is null &&
            Stack(graph).SequenceEqual(["Sparks", "Smoke"]),
            "MoveToTarget moves Smoke back to the Framebuffer.");
    }

    private static void AppendRule()
    {
        var graph = Workspace(new GraphSnapshot([Particle("Old", 4)], []) { AutoDestroyWhenIdle = false });
        var particle = graph.CreateNode(GraphNodeDefinition.All.Single(d => d.TypeName == "CpuParticle").Kind, 400, 400);
        Require(DrawOrder.Order(Entry(graph, particle.Name).Renderer.Parameters) == 5, "A new CPU Particle's renderer gets max + 1 (5).");
        // #155: a Direct Draw with a Direct Ribbon Renderer card.
        var direct = graph.CreateDirectRibbonNode([], out var cardId, 600, 400);
        var inner = graph.Document.WorkspaceAtPath([direct.Id]);
        var ribbon = inner.Nodes.Single(node => node.Id == cardId);
        Require(DrawOrder.Order(ribbon.Parameters) == 6, "A new Direct Ribbon Renderer gets the next order (6).");
        var gpu = graph.CreateNode(GpuParticleEditorService.Kind, 800, 400);
        var gpuEntries = graph.DrawOrderScopes()[0].Entries.Where(entry => entry.Owner?.Id == gpu.Id).ToArray();
        Require(gpuEntries.Length == 1 && gpuEntries[0].SortOrder == 7, "A new GPU Particle's renderer goes to the end (7).");
        inner.SetParameter(ribbon, RenderTargets.ParameterId, JsonSerializer.SerializeToElement(Slot));
        inner.AppendToDrawOrder(ribbon);
        Require(DrawOrder.Order(ribbon.Parameters) == 0, "Moved under a slot, the Ribbon renderer is first of that (empty) section.");
        inner.AppendToDrawOrder(ribbon);
        Require(DrawOrder.Order(ribbon.Parameters) == 0, "Appending again changes nothing.");
        Require(Stack(graph).Length == 3 && Stack(graph)[^1] == gpu.Name, "The Framebuffer stack ends with the newest renderer.");
    }

    private static void Persistence()
    {
        var graph = Workspace(Document(out var debris, out _));
        graph.AddSortGroup(null);
        graph.SetSortGroupGlobalOrder(null, 1, -5);
        graph.AddSortGroup(debris.Id);
        using var saved = new MemoryStream();
        new ProjectFileService().SaveAsync(saved, graph).GetAwaiter().GetResult();
        saved.Position = 0;
        var loaded = ProjectDocumentReader.LoadAsync(saved).GetAwaiter().GetResult().Graph;
        Require(loaded.SortGroups?.SequenceEqual([new SortGroup("Default", 0), new SortGroup("Group1", -5)]) == true,
            "The root's Sort Groups are saved with the document.");
        Require(DrawOrder.StoredGroups(loaded.Nodes.Single(node => node.Id == debris.Id))?.Count == 2, "A Spawnable's Sort Groups are saved.");
        saved.Position = 0;
        var text = new StreamReader(saved).ReadToEnd();
        Require(text.Contains("\"SortGroups\"", StringComparison.OrdinalIgnoreCase), "The project file has a SortGroups field.");
        Require(graph.History.Undo() && graph.History.Undo() && graph.CreateSnapshot().SortGroups?.Count == 2 &&
            graph.History.Undo() && graph.CreateSnapshot().SortGroups is null, "Group edits undo one by one.");
    }

    private static void Mcp()
    {
        var graph = Workspace(Document(out var debris, out _));
        var provider = new ActiveGraphProvider(graph);
        T Wait<T>(Task<T> task) { Dispatcher.UIThread.RunJobs(); return task.GetAwaiter().GetResult(); }
        using (var read = JsonDocument.Parse(Wait(Services.Mcp.DrawOrderMcpTools.Read(provider))))
        {
            var root = read.RootElement[0];
            Require(read.RootElement.GetArrayLength() == 2 && root.GetProperty("scopeId").ValueKind == JsonValueKind.Null &&
                root.GetProperty("sections")[0].GetProperty("entries").GetArrayLength() == 2 &&
                root.GetProperty("sections")[0].GetProperty("entries")[0].GetProperty("owner").GetString() == "Smoke",
                "libera_draw_order lists the scopes, sections and entries: " + read.RootElement.GetRawText());
        }
        Wait(Services.Mcp.DrawOrderMcpTools.Move(provider, Entry(graph, "Sparks").Renderer.Id.ToString(), 0));
        Require(Stack(graph).SequenceEqual(["Sparks", "Smoke"]), "libera_draw_order_move reorders.");
        Wait(Services.Mcp.DrawOrderMcpTools.Groups(provider, "add", debris.Id.ToString()));
        Wait(Services.Mcp.DrawOrderMcpTools.Groups(provider, "globalOrder", debris.Id.ToString(), 1, globalOrder: 7));
        Require(graph.DrawOrderScopes()[1].Groups[1] == new SortGroup("Group1", 7), "libera_draw_order_groups edits a Spawnable's groups.");
        var failed = false;
        try { Wait(Services.Mcp.DrawOrderMcpTools.Groups(provider, "rename", null, 0, "9bad")); }
        catch (ModelContextProtocol.McpException) { failed = true; }
        Require(failed && graph.DrawOrderScopes()[0].Groups[0].Name == "Default", "An invalid name is an MCP error and changes nothing.");
    }

    private static void Screen()
    {
        var history = new UndoRedoManager();
        var graph = Workspace(Document(out _, out _), history);
        var window = new Window { Width = 1200, Height = 800, Content = new GraphEditorView { DataContext = graph } };
        window.Show();
        try
        {
            graph.StartAtRootOverview();
            Pump(window);
            var overview = window.GetLogicalDescendants().OfType<EffectOverviewView>().Single();
            var summary = overview.GetLogicalDescendants().OfType<TextBlock>().Single(block => block.Name == "DrawOrderSummary");
            Require(summary.Text == "Effect: Default (2) | Debris: Default (1)", "The Draw Order card shows the summary: " + summary.Text);
            var edit = overview.GetLogicalDescendants().OfType<Button>().Single(button => button.Name == "EditDrawOrder");
            edit.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window);
            Require(graph.IsDrawOrderOverview && graph.Breadcrumbs.Count == 2 && graph.Breadcrumbs[1].IsDrawOrder &&
                graph.Breadcrumbs[1].Name == "Draw Order", "Edit enters the Draw Stack: document › Draw Order.");
            var view = window.GetLogicalDescendants().OfType<DrawStackView>().Single();
            Require(view.IsEffectivelyVisible, "The Draw Stack covers the canvas.");
            var cards = view.GetLogicalDescendants().OfType<Border>().Where(border => border.Tag is DrawOrderEntry).ToArray();
            Require(cards.Length == 3 && cards.Select(card => ((DrawOrderEntry)card.Tag!).Owner!.Name).SequenceEqual(["Smoke", "Sparks", "Chunks"]),
                "The Draw Stack lists Smoke, Sparks (Effect) and Chunks (Debris).");
            Require(DrawStackView.CardLabel((DrawOrderEntry)cards[0].Tag!).Length > 0, "Each entry names its renderer card.");
            Require(view.GetLogicalDescendants().OfType<TextBox>().Count() == 4,
                "Each scope's Sort Group has an editable name and Global Order.");
            var add = view.GetLogicalDescendants().OfType<Button>().First(button => button.Name?.StartsWith("AddSortGroup_", StringComparison.Ordinal) == true);
            add.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            Pump(window);
            Require(view.GetLogicalDescendants().OfType<TextBox>().Count() == 6, "+ Add Sort Group shows the new group.");
            Require(history.Undo(), "Adding a group is undoable.");
            Pump(window);
            graph.MoveDrawOrderEntry(Entry(graph, "Sparks").Renderer.Id, null, 0);
            Pump(window);
            cards = view.GetLogicalDescendants().OfType<Border>().Where(border => border.Tag is DrawOrderEntry).ToArray();
            Require(((DrawOrderEntry)cards[0].Tag!).Owner!.Name == "Sparks", "The list follows a move.");
            graph.OpenDrawOrderEntry((DrawOrderEntry)cards[1].Tag!);
            Pump(window);
            Require(!graph.IsDrawOrderOverview && graph.SelectedNode?.Name == "Smoke", "Opening an entry selects its node in its graph.");
            graph.NavigateBack();
            Require(graph.IsDrawOrderOverview, "Back returns to the Draw Stack.");
            graph.ShowRootOverview();
            Require(graph.IsRootOverview && !graph.IsDrawOrderOverview, "The document crumb returns to the cards.");
        }
        finally { window.Close(); }
    }

    private static void Pump(Window window) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Dispatcher.UIThread.RunJobs(); }

    /// <summary>
    /// Engine fixtures (--draw-order-fixtures): draw-order.lfxp and draw-order-front.lfxp (its Sort Group has Global
    /// Order 1; it draws blue and yellow instead of red and green). Each is one scope with two Direct Draw sprites placed
    /// by the Owner Matrix: "Near", a red 1 m quad 1 m in front of the owner along effect −Z (Godot +Z), first in the
    /// Draw Stack; "Far", a green 1 m quad 1 m behind it, second. Stack order is the reverse of their depth from a
    /// camera on Godot +Z, so only the draw order puts Far on top.
    /// </summary>
    public static void WriteFixtures(string directory)
    {
        RenderTargets.ResetCurrent();
        Directory.CreateDirectory(directory);
        void Write(string file, int globalOrder)
        {
            var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(Pair(globalOrder)));
            using var render = JsonDocument.Parse(package.RootRenderConfiguration);
            Require(render.RootElement.GetProperty(DrawOrderLowering.GroupsProperty)[0].GetProperty("globalOrder").GetInt32() == globalOrder,
                $"{file} lists its Sort Group with Global Order {globalOrder}.");
            File.WriteAllBytes(Path.Combine(directory, file), SpawnableGroupPackageBinary.Serialize(package));
        }
        Write("draw-order.lfxp", 0);
        Write("draw-order-front.lfxp", 1);
        WriteTieFixtures(directory); // #647
        WriteDecalFixtures(directory);
        WriteRenderViewFixtures(directory);
        WriteQualityLodFixture(directory);
        RenderBlockFixtures.WriteBands(directory);
        WriteFeatureLevelFixtures(directory);
        WriteLevelsOffFixtures(directory);
        WriteQualityLodFadeFixture(directory);
        WriteExposureFixtures(directory); // #284
        WriteQualityLodSkipFixtures(directory);
        WriteQualityLodViewFixtures(directory);
        WriteQualityStopGpuFixture(directory);
        WriteQualityStopFluidFixtures(directory);
        WriteInstanceLodFixture(directory); // #262
        WriteGpuChildrenFixture(directory); // #274
        WritePerViewFixtures(directory); // #285
    }

    private static GraphSnapshot Pair(int globalOrder)
    {
        GraphNodeSnapshot Make(string typeName, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == typeName);
            return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                Parameters: parameters.Length == 0 ? null : parameters);
        }
        NodeParameterSnapshot Value<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
        var owner = Make("OwnerMatrix");
        var nodes = new List<GraphNodeSnapshot> { owner };
        var edges = new List<GraphConnectionSnapshot>();
        void Sprite(string name, double z, double[] color, int order)
        {
            // The sprite's Render Graph: its color and a 1 m size from constants instead of the particle's.
            var draw = Node(DirectDrawSchema.Kind, CpuParticleSchema.CreateChild(DirectDrawSchema.Kind)) with { Name = name };
            var tint = Make("Color", Value("value", "color", color));
            var size = Make("FloatX2", Value("value", "vector2", new[] { 1.0, 1.0 }));
            GraphNodeSnapshot Renderer(GraphNodeSnapshot renderer)
            {
                var graph = renderer.ChildGraph!;
                var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
                return renderer with
                {
                    ChildGraph = graph with
                    {
                        Nodes = [.. graph.Nodes, tint, size],
                        Connections = [.. graph.Connections.Where(edge => edge.TargetNodeId != output.Id ||
                            (edge.TargetPortId != "color" && edge.TargetPortId != "size")),
                            new(tint.Id, output.Id, "color"), new(size.Id, output.Id, "size")]
                    },
                    Parameters = Set(renderer.Parameters, DrawOrder.OrderParameterId, "int", order)
                };
            }
            draw = draw with
            {
                ChildGraph = draw.ChildGraph! with
                {
                    Nodes = draw.ChildGraph.Nodes.Select(node => DrawOrder.IsRenderer(node.Kind) ? Renderer(node) : node).ToArray()
                }
            };
            var local = Make("MatrixCompose", Value("row2", "vector4", new[] { 0.0, 0.0, 1.0, z }));
            var placed = Make("MatrixMultiply");
            nodes.AddRange([local, placed, draw]);
            edges.AddRange([new(owner.Id, placed.Id, "parent", "value"), new(local.Id, placed.Id, "local", "value"),
                new(placed.Id, draw.Id, "drawMatrix", "value")]);
        }
        Sprite("Near", -1, globalOrder == 0 ? [1, 0, 0, 1] : [0, 0, 1, 1], 0);
        Sprite("Far", 1, globalOrder == 0 ? [0, 1, 0, 1] : [1, 1, 0, 1], 1);
        return new GraphSnapshot(nodes, edges) { AutoDestroyWhenIdle = false, SortGroups = [new("Front", globalOrder)] };
    }

    private static void Rejected(Action action, string expected, string label)
    {
        try { action(); }
        catch (Exception error) when (error.ToString().Contains(expected, StringComparison.Ordinal)) { return; }
        catch (Exception error) { throw new InvalidOperationException($"{label} must be rejected with '{expected}', got: {error.Message}"); }
        throw new InvalidOperationException($"{label} must be rejected with '{expected}'.");
    }
}
