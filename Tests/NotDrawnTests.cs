using System.Numerics;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;

namespace LiberaFx.Tests;

// #391 (docs/design/target-renderers.md §§7, 8): grey nodes, their owners with the number, the mark's jump, and what the walk costs.
internal static class NotDrawnTests
{
    private const string Compatibility = "Godot/compatibility", BuiltIn = "Unity/builtin", ForwardPlus = "Godot/forwardPlus";

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Not drawn: " + message);
    }

    // Not every node's kind is its name.
    private static GraphNodeKind Kind(string typeName) => GraphNodeDefinition.All.Single(definition => definition.TypeName == typeName).Kind;

    private static void Check(params string[] ids) => TargetRenderers.Current = [.. ids.Select(id => new TargetRenderer(id))];

    public static void Run(string? captureDirectory = null)
    {
        try
        {
            Judgement();
            NotDrawnRuleTests.Run();
            NotDrawnEverywhereTests.Run();
            var world = World.Create();
            SameObjects(world);
            Large();
            Numbers(world);
            Jumps(world);
            EffectNode();
            Schemes();
            Interface(captureDirectory);
        }
        finally { TargetRenderers.Current = []; }
        Console.WriteLine("Not drawn tests passed.");
    }

    private static void Judgement()
    {
        Check();
        Require(RendererJudge.For(EngineTargets.All) is null, "nothing is checked, but there is a judge.");
        Check(Compatibility, BuiltIn);
        Require(RendererJudge.For(["Unreal"]) is null, "renderers of other engines judge the effect.");
        var judge = RendererJudge.For(EngineTargets.All)!;
        Require(ReferenceEquals(judge, RendererJudge.For([.. EngineTargets.All])), "the same choice must give the same judge.");
        string[] In(string kind) => [.. judge.In(judge.Of(Kind(kind))?.Missing ?? 0).Select(renderer => renderer.Id)];
        Require(In("GpuParticle").SequenceEqual([Compatibility]) && In("CpuParticleDecalRenderer").SequenceEqual([BuiltIn]) &&
            In("GpuParticleDecalRenderer").Order().SequenceEqual([Compatibility, BuiltIn]) && In("CpuParticleSpriteDraw").Length == 0, "the kinds are judged wrongly: " + string.Join("; ", new[] { "GpuParticle", "CpuParticleDecalRenderer", "GpuParticleDecalRenderer", "CpuParticleSpriteDraw" }.Select(kind => kind + " " + string.Join(",", In(kind)))));
        Require(judge.Of(Kind("Float")) is null, "a node without needs has an answer.");
        // Limited and unknown: words, never grey.
        Check(ForwardPlus, "Unreal/mobile");
        judge = RendererJudge.For(EngineTargets.All)!;
        foreach (var definition in GraphNodeDefinition.All.Where(item => item.Needs.Count > 0))
        {
            var verdict = judge.Of(definition.Kind)!;
            foreach (var renderer in judge.Renderers)
                Require(judge.In(verdict.Missing).Contains(renderer) == definition.Needs.Any(need => renderer.Renderer!.Support(need).Is == EngineFeatureSupport.No),
                    $"{definition.Kind} is grey for another reason than a \"no\" of {renderer.Name}.");
        }
        Require(judge.Of(Kind("CpuParticleDecalRenderer"))!.Notes.Any(note => note.Support.Is == EngineFeatureSupport.Limited), "a limit is not noted.");

        // An engine of one's own: the reason that stops the effect comes before one that leaves a part out, and an owner covers what says nothing new.
        EngineFeatureSupport No(string then, string? why = null) => new(EngineFeatureSupport.No, EngineFeatureSupport.Code, Then: then, Why: why);
        TargetRendererChoice Made(string id, params (string Feature, EngineFeatureSupport Support)[] features) => new("Atelier/" + id, true, EngineTargets.Definitions[0] with { DisplayName = "Atelier" },
            new EngineRenderer(id, id, id, features.ToDictionary(item => item.Feature, item => item.Support), 1));
        judge = new([Made("a", ("gpuParticles", No(EngineFeatureSupport.LeftOut)), ("decals", No(EngineFeatureSupport.EffectDoesNotStart, "Decals are not built."))),
            Made("b", ("gpuParticles", No(EngineFeatureSupport.LeftOut)), ("decals", new(EngineFeatureSupport.Yes, EngineFeatureSupport.Code)))]);
        var decal = judge.Of(Kind("GpuParticleDecalRenderer"))!;
        Require(decal.Missing == 3 && decal.Stops == 1 && decal.NotDrawn.Count == 2 && decal.NotDrawn[0].Support.Why == "Decals are not built.", "the reason that stops the effect must win.");
        GraphNodeSnapshot Node(string kind, params GraphNodeSnapshot[] inside) => Snapshot(kind, inside.Length == 0 ? null : new GraphSnapshot(inside, []));
        NotDrawnInside InsideOf(GraphNodeSnapshot node) => judge.Inside(node, new GraphSnapshot([node], []), RendererNeedsScope.Empty);
        Require(InsideOf(Node("GpuParticle", Node("GpuParticleSpriteRenderer"))).Count == 0, "a GPU particle's own reason must cover its sprites.");
        Require(InsideOf(Node("GpuParticle", Node("GpuParticleDecalRenderer"))) is { Count: 1 } stop && stop.Stops == 1, "a decal that stops the effect must show through the particle.");
        NotDrawnState State(GraphNodeSnapshot node) => NotDrawnState.Of(judge, node, new GraphSnapshot([node], []), RendererNeedsScope.Empty)!;
        var state = State(Node("GpuParticle", Node("GpuParticleDecalRenderer")));
        var text = LocalizationService.Shared;
        Require(state.Text.StartsWith(text.Get("NotDrawn.Own", "Atelier a" + text.Get("NotDrawn.Separator") + "Atelier b"), StringComparison.Ordinal) &&
            state.Text.Contains(text.Get("NotDrawn.InsideStops", "Atelier a"), StringComparison.Ordinal), "the owner's own reason must come first: " + state.Text);
        Require(State(Node("GpuParticleDecalRenderer")).Text.Contains("Decals are not built.", StringComparison.Ordinal), "a sentence of an engine definition is lost.");
    }

    // A node that changes the screen: an Output Property with a name of LIBERA FX's own (#526).
    internal static readonly NamedNodePreset Screen = new(NamedNodePreset.PostProcess, "PostProcess.Vignette.Strength");
    internal static GraphNodeSnapshot ScreenNode(string name) => Snapshot(GraphNodeKind.OutputProperty.Value, name: name) with { Parameters = Screen.Parameters };

    private static GraphNodeSnapshot Snapshot(string kind, GraphSnapshot? child = null, string? name = null)
    {
        var definition = GraphNodeDefinition.Find(Kind(kind)) ?? throw new InvalidOperationException(kind);
        return new(Guid.NewGuid(), definition.Kind, name ?? definition.Name, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: child);
    }

    // One document with every kind of owner. Compatibility draws neither GPU particles, fluids, Scene Depth nor the screen effect.
    private sealed record World(GraphWorkspaceViewModel Graph, Guid Group, Guid Inner, Guid Spawnable, Guid Cpu, Guid Gpu, Guid Texture, Guid Material, Guid Direct, Guid Plain)
    {
        public static World Create()
        {
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            Guid Add(string kind, double x = 0, double y = 0) => graph.CreateNode(Kind(kind), x, y).Id;
            var plain = Add("Float", -400);
            var spawnable = graph.CreateNode(GraphNodeKind.SpawnableGroup, 0, 200).Id;
            var cpu = Add("CpuParticle", 0, 400);
            var gpu = GpuParticleEditorService.Create(graph, 0, 600).Id;
            var texture = Add("ProceduralTexture", 0, 800);
            var material = Add("ProceduralMaterial", 0, 1000);
            var direct = Add(DirectDrawSchema.KindName, 0, 1200);
            graph.EnterScopeGraph([spawnable]);
            GpuParticleEditorService.Create(graph, 0, 0);
            GpuParticleEditorService.Create(graph, 0, 300);
            var cpuGraph = graph.CreateSnapshot().Nodes.Single(node => node.Id == cpu).ChildGraph!;
            graph.EnterScopeGraph([cpu, cpuGraph.Nodes.First(node => node.Kind == Kind("CpuParticleUpdate")).Id]);
            Add("CollideSceneDepth");
            graph.EnterScopeGraph([]);
            var root = graph.CreateSnapshot();
            // Graph Groups in each other, the layers and the particle's hidden graphs.
            var inner = Snapshot("GraphGroup", new GraphSnapshot([ScreenNode("Screen A"), ScreenNode("Screen B")], []), "Inner");
            var group = Snapshot("GraphGroup", new GraphSnapshot([inner], []), "Outer");
            root = GraphLayers.Ensure(root, GraphLayer.Field, out var field);
            root = GraphLayers.Ensure(root, GraphLayer.Topology, out _);
            root = GraphLayers.Ensure(root, GraphLayer.Attribute, out _);
            root = GraphLayers.EnsureLocalField(root, out _);
            root = GraphLayers.EnsureLocalTopology(root, out _);
            root = root with
            {
                Nodes = [.. root.Nodes.Select(node =>
                    node.Id == field.Id ? node with { ChildGraph = new GraphSnapshot([.. node.ChildGraph!.Nodes, Snapshot("WorldFieldSceneDepth")], []) } :
                    node.Id == cpu ? ParticleConnect.Add(node, GraphLayers.ParticleConstraintKind, out _) : node), group]
            };
            var opened = new GraphWorkspaceViewModel(new UndoRedoManager());
            opened.InitializeFromSnapshot(root);
            opened.EnterLocalFieldGraph([]);
            opened.CreateNode(GpuParticleEditorService.FluidKind, 80, 80);
            opened.EnterScopeGraph([]);
            root = opened.CreateSnapshot();
            opened = new GraphWorkspaceViewModel(new UndoRedoManager());
            opened.InitializeFromSnapshot(root);
            return new(opened, group.Id, inner.Id, spawnable, cpu, gpu, texture, material, direct, plain);
        }
    }

    private static Dictionary<Guid, GraphSnapshot> Children(GraphSnapshot root)
    {
        var found = new Dictionary<Guid, GraphSnapshot>();
        void Walk(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
                if (node.ChildGraph is { } child) { found.Add(node.Id, child); Walk(child); }
        }
        Walk(root);
        return found;
    }

    // The number of a graph is kept for its object, so a graph that nobody edited must stay the same object, whatever owns it.
    private static void SameObjects(World world)
    {
        Check(Compatibility);
        var graph = world.Graph;
        graph.EnterScopeGraph([]);
        graph.RefreshTypeDiagnostics();
        var judge = graph.RendererJudge ?? throw new InvalidOperationException("Not drawn: no judge.");
        var before = Children(graph.CreateSnapshot());
        foreach (var owner in new[] { world.Group, world.Inner, world.Spawnable, world.Cpu, world.Gpu, world.Texture, world.Material, world.Direct })
            Require(before.ContainsKey(owner), "the test graph misses a kind of owner.");
        void Same(string after, params Guid[] edited)
        {
            var now = Children(graph.CreateSnapshot());
            foreach (var (owner, child) in before)
                Require(edited.Contains(owner) != ReferenceEquals(now.GetValueOrDefault(owner), child),
                    $"after {after}, the graph of {owner} is {(edited.Contains(owner) ? "still the old" : "another")} object: {Name(graph.CreateSnapshot(), owner)}.");
            before = now;
        }
        Same("reading it again");
        var walked = judge.Walked;
        void Edit(string value) => graph.SetParameter(graph.GetNode(world.Plain), "value", JsonSerializer.SerializeToElement(float.Parse(value)));
        Edit("3");
        Same("an edit of the root");
        graph.History.Undo();
        Same("undo");
        graph.History.Redo();
        Same("redo");
        graph.RefreshTypeDiagnostics();
        Require(judge.Walked == walked, $"{judge.Walked - walked} graphs were walked again for edits of the root.");
        // Leaving a graph reads it from the canvas again: a new object for the graphs on the way, and only for them.
        foreach (var path in new Guid[][] { [world.Group], [world.Group, world.Inner], [world.Spawnable], [world.Cpu], [world.Material], [] })
        {
            graph.EnterScopeGraph(path);
            graph.EnterScopeGraph([]);
            Same("a visit to " + Name(graph.CreateSnapshot(), path.LastOrDefault()), path);
        }
        // An edit inside makes new objects on the way to it and nowhere else.
        graph.EnterScopeGraph([world.Group, world.Inner]);
        graph.CreateNode(Kind("Float"), 300, 0);
        Same("an edit in the inner group", world.Group, world.Inner);
        graph.History.Undo();
        graph.EnterScopeGraph([]);
    }

    // 2,000 nodes in 5 levels: every level holds 400, one of them the group with the next level.
    private static GraphSnapshot LargeGraph(int levels = 5)
    {
        var nodes = Enumerable.Range(0, 399).Select(index => (index % 10 == 0 ? ScreenNode("Screen") : Snapshot("Float")) with { X = index % 20 * 300, Y = index / 20 * 200 });
        return new GraphSnapshot([.. nodes, Snapshot("GraphGroup", levels == 1 ? new GraphSnapshot([], []) : LargeGraph(levels - 1))], []);
    }

    private static void Large()
    {
        var root = LargeGraph();
        Check(Compatibility);
        var judge = new RendererJudge(RendererJudge.For(EngineTargets.All)!.Renderers);
        Require(judge.Inside(root, RendererNeedsScope.Empty).Count == 200 && judge.Walked == 6, $"the large graph gives {judge.Inside(root, RendererNeedsScope.Empty).Count} nodes in {judge.Walked} walks.");
        judge.Inside(root with { Nodes = [.. root.Nodes] }, RendererNeedsScope.Empty);
        Require(judge.Walked == 7, "an edit of the root must walk the root alone.");
        Require(judge.Paths(root, [], RendererNeedsScope.Empty).Count() == 200, "the way to a node is missing.");
    }

    /// <summary>--not-drawn-cost: the time of a refresh with and without checked renderers (docs/design/target-renderers.md §8). Only on a quiet machine.</summary>
    public static void Cost()
    {
        var sample = Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj").OrderByDescending(path => new FileInfo(path).Length).First();
        try
        {
            foreach (var (name, root) in new[] { (Path.GetFileName(sample), EffectNodeAssets.Load(sample).Root), ("2,000 nodes in 5 levels", LargeGraph()) })
            {
                Check();
                var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
                graph.InitializeFromSnapshot(root);
                double Median()
                {
                    var times = new List<double>();
                    for (var i = 0; i < 60; i++)
                    {
                        var start = System.Diagnostics.Stopwatch.GetTimestamp();
                        graph.RefreshTypeDiagnostics();
                        if (i >= 10) times.Add(System.Diagnostics.Stopwatch.GetElapsedTime(start).TotalMilliseconds);
                    }
                    return times.Order().ElementAt(times.Count / 2);
                }
                var rounds = Enumerable.Range(0, 5).Select(_ => { Check(); var none = Median(); Check(Compatibility, BuiltIn); return (None: none, Checked: Median()); }).ToArray();
                var (off, on) = (rounds.Select(round => round.None).Order().ElementAt(2), rounds.Select(round => round.Checked).Order().ElementAt(2));
                Console.WriteLine($"{name}: {off:0.000} ms with nothing checked, {on:0.000} ms with two renderers ({(on / off - 1) * 100:+0.0;-0.0} %).");
            }
        }
        finally { TargetRenderers.Current = []; }
    }

    private static string Name(GraphSnapshot graph, Guid id)
    {
        foreach (var node in graph.Nodes)
        {
            if (node.Id == id) return $"{node.Name} ({node.Kind})";
            if (node.ChildGraph is { } child && Name(child, id) is { Length: > 0 } name) return name;
        }
        return "";
    }

    private static void Numbers(World world)
    {
        var graph = world.Graph;
        graph.EnterScopeGraph([]);
        int Count(Guid id) => graph.GetNode(id).NotDrawn?.Inside.Count ?? 0;
        bool Grey(Guid id) => graph.GetNode(id).IsNotDrawn;
        Check(Compatibility);
        graph.RefreshTypeDiagnostics();
        Require(Grey(world.Gpu) && Count(world.Gpu) == 0, "a GPU particle must be grey, without a number for its renderers.");
        Require(Grey(world.Group) && Count(world.Group) == 2 && Grey(world.Spawnable) && Count(world.Spawnable) == 2 && Grey(world.Cpu) && Count(world.Cpu) == 1,
            $"an owner must be grey with the number of nodes inside: {Count(world.Group)}, {Count(world.Spawnable)}, {Count(world.Cpu)}.");
        Require(!Grey(world.Plain) && !Grey(world.Direct) && !Grey(world.Texture) && !Grey(world.Material), "a node that is drawn is grey.");
        Require(graph.TypeProblems.Count == 0 && graph.Nodes.All(node => !node.HasDiagnostics), "grey is no problem: " + string.Join("; ", graph.TypeProblems.Select(problem => problem.Message)));
        var tiles = graph.NotDrawnTiles();
        Require(tiles["WorldField"].State?.Inside.Count == 1 && tiles["LocalField"].State?.Inside.Count == 1 && tiles["Effect"].State?.Inside.Count == 6 &&
            tiles["Attribute"].State is null && tiles["WorldTopology"].State is null && tiles["LocalTopology"].State is null,
            "the tiles count wrongly: " + string.Join(", ", tiles.Select(tile => $"{tile.Key} {tile.Value.State?.Inside.Count}")));

        // Red wins the border, and grey stays.
        var group = graph.GetNode(world.Group);
        group.SetDiagnostics("wrong");
        Require(group.IsNotDrawn && group.BorderBrush == Brushes.Red && group.DiagnosticToolTip!.StartsWith("wrong", StringComparison.Ordinal) &&
            group.DiagnosticToolTip.Contains(group.NotDrawnText, StringComparison.Ordinal), "a grey node with an error must show both.");

        // Only cards that change are told.
        var told = 0;
        group.PropertyChanged += (_, e) => told += e.PropertyName == nameof(GraphNodeViewModel.NotDrawn) ? 1 : 0;
        graph.RefreshTypeDiagnostics();
        Require(told == 0, "a card without a change was told.");
        // The effect's engines decide which renderers judge it.
        graph.SetTargetEngine("Godot", false);
        Require(graph.RendererJudge is null && graph.Nodes.All(node => node.NotDrawn is null) && graph.NotDrawnTiles().Values.All(tile => tile.State is null), "without Godot in the effect nothing is grey.");
        graph.SetTargetEngine("Godot", true);
        Require(graph.GetNode(world.Gpu).IsNotDrawn, "with Godot in the effect the nodes are grey again.");
        Check();
        graph.RefreshTypeDiagnostics();
        Require(graph.Nodes.All(node => node.NotDrawn is null), "nothing is checked, but a node is grey.");
    }

    private static void Jumps(World world)
    {
        Check(Compatibility);
        var graph = world.Graph;
        graph.EnterScopeGraph([]);
        graph.RefreshTypeDiagnostics();
        var seen = new List<string>();
        for (var click = 0; click < 3; click++)
        {
            graph.EnterScopeGraph([]);
            graph.GetNode(world.Group).OpenNextNotDrawn();
            Require(graph.GraphPath.SequenceEqual([world.Group, world.Inner]), "the mark does not open the graph of the node.");
            seen.Add(graph.SelectedNode?.Name ?? "");
        }
        Require(seen.SequenceEqual(["Screen A", "Screen B", "Screen A"]), "clicks must go from one to the next: " + string.Join(", ", seen));
        graph.ShowRootOverview();
        graph.NotDrawnTiles()["WorldField"].Open();
        Require(graph.IsFieldLayer && graph.SelectedNode?.BaseDefinition.TypeName == "WorldFieldSceneDepth", "the World Field tile does not lead to its node.");
        graph.ShowRootOverview();
        graph.NotDrawnTiles()["LocalField"].Open();
        Require(graph.IsLocalFieldLayer && GpuParticleEditorService.IsFluid(graph.SelectedNode!.BaseDefinition.Kind), "the Local Field tile does not lead to its node.");
        graph.EnterScopeGraph([]);
    }

    // An Effect node is judged by what its file holds, and its mark opens that file: the copy in here cannot be edited.
    private static void EffectNode()
    {
        var folder = Path.Combine(AppDataDirectory.Root, "not-drawn-effect");
        Directory.CreateDirectory(folder);
        try
        {
            var file = new GraphWorkspaceViewModel(new UndoRedoManager());
            GpuParticleEditorService.Create(file, 0, 0);
            var child = Write(folder, "child.lfxproj", file.CreateSnapshot());
            Check(Compatibility);
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            var opened = "";
            graph.OpenEffectRequested += path => opened = path;
            var node = graph.AddEffectNode(child, 0, 0);
            Require(node.NotDrawn is { Own: null, Inside.Count: 1 }, "an Effect node is not judged by its file.");
            node.OpenNextNotDrawn();
            Require(Path.GetFullPath(opened) == Path.GetFullPath(child), "the mark does not open the file.");
        }
        finally { Directory.Delete(folder, true); }
    }

    private static string Write(string folder, string name, GraphSnapshot graph)
    {
        var path = Path.Combine(folder, name);
        var stateId = Guid.NewGuid();
        var document = new LiberaFxProjectDocument
        {
            Nodes = graph.Nodes.Select(node => new LiberaFxProjectNode(node.Id, node.Name, node.Kind.ToString(), node.X, node.Y,
                node.Curve, node.ChildGraph, node.Parameters, node.GroupAsset, node.IsPolymorphic, node.GroupOverrides)).ToList(),
            Connections = graph.Connections.Select(edge => new LiberaFxProjectConnection(edge.SourceNodeId, edge.TargetNodeId,
                edge.TargetPortId, edge.SourcePortId)).ToList(),
            AutoDestroyWhenIdle = graph.AutoDestroyWhenIdle,
            ResourceIdentities = graph.ResourceIdentities,
            AssetId = graph.AssetId,
            History = new(stateId, stateId, Guid.NewGuid(), 1, [new(stateId, null, null, name, "Main", false, graph)])
        };
        File.WriteAllText(path, JsonSerializer.Serialize(document, new JsonSerializerOptions { Converters = { new System.Text.Json.Serialization.JsonStringEnumConverter() } }));
        return path;
    }

    // Text must stay readable on the grey in every colour scheme: 4.5 : 1, or nearly as well as on the scheme's own cards. Secondary text has the same colour there (NotDrawnSurface).
    private static void Schemes()
    {
        static double Luminance(string text)
        {
            var color = Avalonia.Media.Color.Parse(text);
            static double Channel(byte value) => value / 255.0 is var c && c <= .04045 ? c / 12.92 : Math.Pow((c + .055) / 1.055, 2.4);
            return .2126 * Channel(color.R) + .7152 * Channel(color.G) + .0722 * Channel(color.B);
        }
        static double Contrast(string a, string b) => (Math.Max(Luminance(a), Luminance(b)) + .05) / (Math.Min(Luminance(a), Luminance(b)) + .05);
        var files = Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "ColorSchemes"), "*.json");
        Require(files.Length >= 20, "the colour schemes are missing.");
        foreach (var path in files)
        {
            using var file = JsonDocument.Parse(File.ReadAllText(path));
            var name = Path.GetFileNameWithoutExtension(path);
            var grey = file.RootElement.GetProperty("editorColors").GetProperty("NodeNotDrawn").GetString()!;
            var color = Avalonia.Media.Color.Parse(grey);
            Require(color.A == 255 && color.R == color.G && color.G == color.B, $"{name}: {grey} is not a flat neutral grey.");
            var palette = file.RootElement.GetProperty("palette");
            // The system's own scheme is light or dark: black and white text must both be readable.
            var texts = palette.ValueKind == JsonValueKind.Null
                ? new[] { ("#FFFFFF", 4.5), ("#000000", 4.5) }
                : [(ThemeSettingsService.TextOn(color, Avalonia.Media.Color.Parse(Color("foreground"))).ToString(), 4.5)];
            foreach (var (text, least) in texts)
                Require(Contrast(text, grey) >= least, $"{name}: {text} on {grey} has a contrast of {Contrast(text, grey):0.00}, not {least:0.00}.");
            if (palette.ValueKind != JsonValueKind.Null)
                Require(Contrast(grey, Color("surface")) >= 1.3 && Contrast(grey, Color("region")) >= 1.15,
                    $"{name}: the grey is not seen beside a normal card ({Contrast(grey, Color("surface")):0.00}) or on the canvas ({Contrast(grey, Color("region")):0.00}).");
            string Color(string key) => palette.GetProperty(key).GetString()!;
        }
    }

    private static void Pump()
    {
        for (var i = 0; i < 5; i++) Dispatcher.UIThread.RunJobs();
    }

    private static void Interface(string? captureDirectory)
    {
        Check();
        var model = new MainViewModel();
        var graph = model.Graph!;
        var file = Path.Combine(AppDataDirectory.Root, "not-drawn.lfxsettings");
        File.WriteAllText(file, """{ "version": 1 }""");
        Require(model.TeamProfiles.SetProjectSettingsFile(model.TeamProfiles.Active.Id, file), model.TeamProfiles.Status);
        graph.EnterScopeGraph([]);
        var drawn = graph.CreateNode(Kind("CpuParticle"), 20, 20);
        var gpu = GpuParticleEditorService.Create(graph, 480, 20);
        var owner = graph.CreateNode(GraphNodeKind.SpawnableGroup, 20, 330);
        graph.EnterScopeGraph([owner.Id]);
        GpuParticleEditorService.Create(graph, 0, 0);
        GpuParticleEditorService.Create(graph, 0, 320);
        graph.EnterScopeGraph([]);
        var error = graph.CreatePresetNode(Screen, 480, 330);
        var opened = "";
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 900, Height = 760 };
        using var pane = new NodePropertiesPaneViewModel(new(graph)) { Profiles = model.TeamProfiles, OpenSettings = page => opened = page };
        var inspector = new Window { Content = new NodePropertiesView { DataContext = pane }, Width = 420, Height = 420 };
        window.Show();
        inspector.Show();
        var text = LocalizationService.Shared;
        var language = model.Localization.SelectedLanguage;
        try
        {
            Pump();
            GraphNodeView Card(GraphNodeViewModel node) => view.GetVisualDescendants().OfType<GraphNodeView>().Single(card => ReferenceEquals(card.DataContext, node));
            NotDrawnMark? Mark(GraphNodeViewModel node) => Card(node).GetVisualDescendants().OfType<NotDrawnMark>().SingleOrDefault(mark => mark.IsEffectivelyVisible);
            Color Fill(GraphNodeViewModel node, string part) => ((ISolidColorBrush)Card(node).GetVisualDescendants().OfType<Border>().Single(item => item.Name == part).Background!).Color;
            var plain = Fill(gpu, "NodeBody");
            Require(graph.Nodes.All(node => Mark(node) is null), "nothing is checked, but a card has the mark.");
            Require(model.TeamProfiles.SaveTargetRenderers(model.TeamProfiles.Active.Id, _ => [new(Compatibility), new(BuiltIn)]), model.TeamProfiles.Status);
            Pump();
            var grey = ((ISolidColorBrush)ThemeSettingsService.EditorBrush("NodeNotDrawn")).Color;
            Require(Fill(gpu, "NodeBody") == grey && Fill(gpu, "NodeHeader") == grey && Fill(drawn, "NodeBody") == plain && plain != grey, "a card is not grey after the setting changed.");
            Require(Mark(gpu) is { } leaf && !leaf.GetVisualDescendants().OfType<Button>().Any() && Mark(drawn) is null, "the mark of a node itself is no button.");
            string[] Muted(GraphNodeViewModel node) => [.. Card(node).GetVisualDescendants().OfType<TextBlock>().Where(item => item.IsEffectivelyVisible &&
                item.Foreground is ISolidColorBrush brush && brush.Color == ((ISolidColorBrush)Application.Current!.FindResource("EffectMutedForegroundBrush")!).Color).Select(item => item.Text ?? "")];
            Require(Muted(drawn).Length > 0 && Muted(gpu).Length == 0, "secondary text on the grey is too weak: " + string.Join(", ", Muted(gpu)));
            var button = Mark(owner)!.GetVisualDescendants().OfType<Button>().Single();
            Require(button.GetVisualDescendants().OfType<TextBlock>().Single().Text == "2", "an owner's mark must show the number.");
            var height = Card(gpu).Bounds.Height;
            error.SetDiagnostics("wrong");
            graph.SelectNode(gpu);
            Pump();
            TextBlock Line(string name) => inspector.GetVisualDescendants().OfType<TextBlock>().Single(item => item.Name == name);
            Require(Line("NodeNotDrawnText") is { IsVisible: true } line && line.Text!.Contains("Godot Compatibility", StringComparison.Ordinal) &&
                line.Text.Contains(text.Get("EngineThen.leftOut"), StringComparison.Ordinal), "the Inspector does not say why: " + Line("NodeNotDrawnText").Text);
            inspector.GetVisualDescendants().OfType<Button>().Single(item => item.Name == "NodeNotDrawnMark").Command!.Execute(null);
            Require(opened == "TargetRenderersTab", "the mark in the Inspector does not open the settings.");
            foreach (var other in model.Localization.Languages)
            {
                model.Localization.SelectedLanguage = other;
                Pump();
                Require(Line("NodeNotDrawnText").Text == gpu.NotDrawnText && gpu.NotDrawnText.StartsWith(text.Get("NotDrawn.Own", "Godot Compatibility"), StringComparison.Ordinal) &&
                    Equals(ToolTip.GetTip(Mark(owner)!.GetVisualDescendants().OfType<Button>().Single()), owner.NotDrawnText + Environment.NewLine + text.Get("NotDrawn.Next")), $"the texts do not follow the language {other.Id}.");
                if (captureDirectory is null || !(other.Id.StartsWith("en") || other.Id.StartsWith("ja"))) continue;
                error.SetDiagnostics("wrong");
                Pump();
                Capture(window, captureDirectory, "grey-cards-" + other.Id[..2]);
                Capture(inspector, captureDirectory, "grey-inspector-" + other.Id[..2]);
            }
            // The scheme changes while the cards are open: the text follows, also where the scheme's own text is too weak on the grey.
            var firstScheme = model.SelectedColorScheme;
            model.Localization.SelectedLanguage = model.Localization.Languages.First(item => item.Id.StartsWith("ja"));
            foreach (var scheme in new[] { "SolarizedLight", "SolarizedDark", "OneDark", "SageForest" })
            {
                model.SelectedColorScheme = scheme;
                error.SetDiagnostics("wrong");
                Pump();
                var expected = ((ISolidColorBrush)ThemeSettingsService.NotDrawnText).Color;
                var title = Card(gpu).GetVisualDescendants().OfType<TextBlock>().First(item => item.IsEffectivelyVisible && item.Text == gpu.DisplayName);
                Require(title.Foreground is ISolidColorBrush shown && shown.Color == expected && Muted(gpu).Length == 0, $"{scheme}: the title on the grey is {title.Foreground}, not {expected}.");
                if (captureDirectory is not null) Capture(window, captureDirectory, "grey-cards-ja-" + scheme);
            }
            model.SelectedColorScheme = firstScheme;
            model.Localization.SelectedLanguage = language;
            Pump();
            Require(Math.Abs(Card(gpu).Bounds.Height - height) < .5, "the card changed its height.");
            Mark(owner)!.GetVisualDescendants().OfType<Button>().Single().RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump();
            Require(graph.GraphPath.SequenceEqual([owner.Id]) && graph.SelectedNode is { IsNotDrawn: true }, "a click on the mark does not lead inside.");
            graph.ShowRootOverview();
            Pump();
            var overview = view.GetVisualDescendants().OfType<EffectOverviewView>().Single();
            Require(overview.GetVisualDescendants().OfType<NotDrawnMark>().Single(mark => mark.Name == "EffectNotDrawn").State?.Inside.Count == 4, "the Effect card of the root page has no number.");
            if (captureDirectory is not null)
            {
                model.Localization.SelectedLanguage = model.Localization.Languages.First(item => item.Id.StartsWith("ja"));
                Pump();
                Capture(window, captureDirectory, "grey-overview-ja");
                model.Localization.SelectedLanguage = language;
            }
            Require(model.TeamProfiles.SaveTargetRenderers(model.TeamProfiles.Active.Id, _ => []), model.TeamProfiles.Status);
            Pump();
            Require(overview.GetVisualDescendants().OfType<NotDrawnMark>().All(mark => !mark.IsVisible), "the root page does not follow the setting.");
        }
        finally
        {
            model.Localization.SelectedLanguage = language;
            window.Close();
            inspector.Close();
            model.DisposeStorageFiles();
        }
    }

    private static void Capture(Window window, string directory, string name)
    {
        Directory.CreateDirectory(directory);
        window.UpdateLayout();
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
        bitmap.Render(window);
        bitmap.Save(Path.Combine(directory, name + ".png"), PngBitmapEncoderOptions.Default);
    }
}
