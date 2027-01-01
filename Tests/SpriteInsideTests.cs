using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Sprite;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;

/// <summary>The Sprite editor and the animation library work on the graph that is open, not only on the Effect Graph: a particle in a Spawnable
/// Group, a Sprite renderer inside its particle, and a group that is opened on the canvas.</summary>
internal static class SpriteInsideTests
{
    public static void Run()
    {
        var wrong = new List<string>();
        foreach (var inline in new[] { false, true })
            foreach (var kind in new[] { "CpuParticle", "GpuParticle", "DirectDraw" })
                Try($"{kind} in a Spawnable Group{(inline ? " opened on the canvas" : "")}", () =>
                {
                    var root = Document();
                    var group = root.CreateNode(GraphNodeKind.SpawnableGroup);
                    var graph = Open(root, group, inline);
                    return (graph, graph.CreateNode(new GraphNodeKind(kind)), true);
                });
        foreach (var inline in new[] { false, true })
            Try($"A Sprite renderer inside its particle{(inline ? " opened on the canvas" : "")}", () =>
            {
                var root = Document();
                var graph = Open(root, root.CreateNode(new GraphNodeKind("CpuParticle")), inline);
                return (graph, graph.Nodes.Single(node => node.BaseDefinition.Kind.Value == "CpuParticleSpriteDraw"), false);
            });
        foreach (var inline in new[] { false, true })
            try { NewSprite(inline); }
            catch (Exception error) when (error is ArgumentException or InvalidOperationException) { wrong.Add($"  A new sprite in a Spawnable Group, on the canvas {inline}: {error.Message}"); }
        try { Window(); }
        catch (InvalidOperationException error) { wrong.Add($"  The window of the Sprite editor: {error.Message}"); }
        if (wrong.Count > 0) throw new InvalidOperationException("Sprites away from the Effect Graph:\n" + string.Join("\n", wrong));
        Console.WriteLine("Sprite editor and animation library: particles in a group and a renderer inside its particle passed.");

        void Try(string name, Func<(GraphWorkspaceViewModel Graph, GraphNodeViewModel Target, bool Texture)> make)
        {
            foreach (var (what, edit) in new (string, Action<GraphWorkspaceViewModel, Guid, bool>)[] { ("a sprite animation", Animation), ("layers", Layers), ("the library", Library) })
                try
                {
                    var (graph, target, texture) = make();
                    edit(graph, target.Id, texture);
                }
                catch (Exception error) when (error is ArgumentException or InvalidOperationException or InvalidDataException or KeyNotFoundException)
                {
                    wrong.Add($"  {name}, {what}: {error.GetType().Name}: {error.Message.ReplaceLineEndings(" ")}");
                }
        }
    }

    private static readonly EngineAsset Sheet = new("/Game/VFX/T_Sheet.T_Sheet", "T_Sheet", "texture", "Unreal");

    private static SpriteAnimationData Sequence()
    {
        var cells = Enumerable.Range(0, 2).Select(index => new SpriteAnimationCell(Guid.NewGuid(), $"Cell {index}", index * 32, 0, 32, 32)).ToArray();
        return new()
        {
            TextureWidth = 64, TextureHeight = 32, Fps = 8, Loop = true, Cells = [.. cells],
            Frames = [.. cells.Select(cell => new SpriteAnimationFrame(Guid.NewGuid(), cell.Id, 1))], StartFrame = 0, EndFrame = 1
        };
    }

    private static GraphWorkspaceViewModel Document()
    {
        var root = new GraphWorkspaceViewModel(new UndoRedoManager());
        root.EnterLayer(GraphLayer.Effect);
        root.CreateNode(GraphNodeKind.Float);
        return root;
    }

    private static GraphWorkspaceViewModel Open(GraphWorkspaceViewModel root, GraphNodeViewModel owner, bool inline)
    {
        if (inline) return root.OpenInlineGraph(owner);
        Require(root.EnterGraph(owner), "The graph opens.");
        return root;
    }

    private static void Animation(GraphWorkspaceViewModel graph, Guid target, bool texture) =>
        OneStep(graph, target, texture, () => SpriteEditorAuthoring.Apply(graph, graph.GetNode(target), Sheet, new(2, 1, 8, 0, true), Sequence()),
            read => read.Animation?.Frames.Count == 2);

    private static void Layers(GraphWorkspaceViewModel graph, Guid target, bool texture)
    {
        var sequence = Sequence();
        var layers = new SpriteCompositionData
        {
            TextureWidth = 64, TextureHeight = 32, Fps = 2, Cells = sequence.Cells,
            Tracks = [.. new[] { "Back", "Front" }.Select(name => new SpriteCompositionTrack { Id = Guid.NewGuid(), Name = name, Frames = [new(Guid.NewGuid(), sequence.Cells[0].Id, 1)] })]
        };
        OneStep(graph, target, texture, () => SpriteCompositionAuthoring.Apply(graph, graph.GetNode(target), Sheet, layers), read => read.Composition?.Tracks.Count == layers.Tracks.Count);
    }

    private static void Library(GraphWorkspaceViewModel graph, Guid target, bool texture)
    {
        var store = SpriteAnimationLibrary.Store(Path.Combine(Path.GetFullPath(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!), "sprites-inside-" + Guid.NewGuid().ToString("N")));
        var shared = store.Create(SpriteAnimationLibrary.New("Shared", Sequence(), null));
        OneStep(graph, target, false, () => ParticleSpriteAuthoring.UseLibrary(graph, graph.GetNode(target), shared), read => read.Animation?.Frames.Count == 2);
        Require(ParticleSpriteAuthoring.ReadLink(graph.GetNode(target))?.Id == shared.Id, "The renderer has its link.");
        OneStep(graph, target, false, () => ParticleSpriteAuthoring.MakeLocal(graph, graph.GetNode(target)), read => read.Animation?.Frames.Count == 2);
        Require(ParticleSpriteAuthoring.ReadLink(graph.GetNode(target)) is null, "The renderer has its own copy.");
    }

    // Without a node to apply to, the Sprite editor makes a Direct Draw with its material.
    private static void NewSprite(bool inline)
    {
        var root = Document();
        var graph = Open(root, root.CreateNode(GraphNodeKind.SpawnableGroup), inline);
        var (before, nodes) = (graph.CreateSnapshot(), graph.Nodes.Count);
        var made = SpriteEditorAuthoring.Apply(graph, null, Sheet, new(2, 1, 8, 0, true), Sequence());
        Require(graph.Nodes.Contains(made) && graph.Nodes.Count == nodes + 3 && ParticleSpriteAuthoring.Read(made).Path == Sheet.Path, "The Direct Draw, its material and its texture are in the group.");
        Require(graph.CreateSnapshot().Nodes.Count == before.Nodes.Count, "Nothing is added to the Effect Graph.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "It is one step.");
    }

    private static void Window()
    {
        var main = new MainViewModel();
        try
        {
            var graph = main.ActiveDocument!.Workspace;
            graph.EnterLayer(GraphLayer.Effect);
            Require(graph.EnterGraph(graph.CreateNode(GraphNodeKind.SpawnableGroup)), "The group opens.");
            var particle = SpriteEditorAuthoring.Apply(graph, graph.CreateNode(new GraphNodeKind("CpuParticle")), Sheet, new(2, 1, 8, 0, true), Sequence());
            graph.SelectNode(particle);
            using var model = new SpriteEditorViewModel(main);
            Require(model.Cells.Count == 2, "The window shows the sprite of the particle in the group.");
            model.Catalog.SelectedAsset = Sheet with { Path = "/Game/VFX/T_Other.T_Other" };
            model.Apply(true);
            var read = ParticleSpriteAuthoring.Read(graph.GetNode(particle.Id));
            Require(read.Path == "/Game/VFX/T_Other.T_Other" && !graph.IsRootGraph, $"Apply sets the texture in the group: \"{read.Path}\", {model.Status}");
        }
        finally { main.DisposeStorageFiles(); }
    }

    // One step of the history: the open graph stays open, the rest of the document stays as it is, and the texture is on a material beside the node.
    private static void OneStep(GraphWorkspaceViewModel graph, Guid target, bool texture, Action edit,
        Func<(SpriteAnimationData? Animation, SpriteCompositionData? Composition, string Path), bool> done)
    {
        var (before, path, nodes) = (graph.CreateSnapshot(), graph.CurrentGraphPath, graph.Nodes.Count);
        edit();
        var read = ParticleSpriteAuthoring.Read(graph.GetNode(target));
        Require(done(read), "The renderer has the sprite.");
        Require(!texture || read.Path == Sheet.Path && graph.Nodes.Count == nodes + 2, $"The texture is on a material beside the node: \"{read.Path}\".");
        Require(graph.CurrentGraphPath.SequenceEqual(path), "The same graph is open.");
        var after = graph.CreateSnapshot();
        Require(after.Nodes.Count == before.Nodes.Count && after.Connections.Count == before.Connections.Count, "Nothing is added to the Effect Graph.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "It is one step.");
        Require(graph.History.Redo() && GraphSnapshot.ContentEquals(after, graph.CreateSnapshot()), "It can be done again.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
