using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Sprite;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Services.Compilation;

internal static class SpriteCompositionTests
{
    public static void Run(string? fixtureDirectory)
    {
        var a = new SpriteAnimationCell(Guid.NewGuid(), "Wide", 2, 4, 20, 10);
        var b = new SpriteAnimationCell(Guid.NewGuid(), "Tall", 24, 8, 8, 24);
        SpriteAnimationFrame Frame(SpriteAnimationCell cell, double duration) => new(Guid.NewGuid(), cell.Id, duration);
        var back = new SpriteCompositionTrack { Id = Guid.NewGuid(), Name = "Back", Frames = [Frame(a, 0.5), Frame(b, 1)] };
        var front = new SpriteCompositionTrack
        {
            Id = Guid.NewGuid(), Name = "Front", Frames = [Frame(a, 4)],
            Keys = [new(Guid.NewGuid(), 0.5, 2, 4, 10, 1, 2), new(Guid.NewGuid(), 2.5, 10, -4, 90, 3, 0.5)]
        };
        var hidden = new SpriteCompositionTrack { Id = Guid.NewGuid(), Name = "Hidden", Visible = false };
        var data = new SpriteCompositionData { TextureWidth = 64, TextureHeight = 32, Fps = 2,
            Cells = [a, b], Tracks = [back, hidden, front] };
        Require(data.DurationFrames == 4 && data.SampleFrame(2) == 0 && data.SampleFrame(0.75) == 1.5, "Shared timing");
        Require((data with { Loop = false }).SampleFrame(10) == 4, "Non-loop clamp");
        Require(front.PoseAt(1.5) == new SpritePose(6, 0, 50, 2, 1.25) &&
            front.PoseAt(0).X == 2 && front.PoseAt(10).X == 10 && back.PoseAt(0) == new SpritePose(0, 0, 0, 1, 1),
            "Linear pose and holds");
        foreach (var invalid in new[]
        {
            data with { Fps = double.NaN },
            data with { Tracks = [hidden with { Visible = true }] },
            data with { Tracks = [back, front with { Id = back.Id }] },
            data with { Tracks = [back, front with { Name = " back " }] },
            data with { Tracks = [front with { Keys = [front.Keys[1], front.Keys[0]] }] },
            data with { Tracks = [front with { Keys = [front.Keys[0] with { ScaleX = double.PositiveInfinity }] }] },
            data with { Cells = [a] }
        })
        {
            try { invalid.Validate(); }
            catch (InvalidDataException) { continue; }
            throw new Exception("Invalid sprite composition passed validation.");
        }

        // A composition lives on a Direct Draw's Sprite card (the atlas texture on its sprite material).
        var asset = new EngineAsset("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture", "Fixture", "texture", "Unreal");
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = SpriteCompositionAuthoring.Apply(graph, null, asset, data);
        Require(DirectDrawSchema.IsNode(node.Definition.Kind), "A new composition is a Direct Draw");
        var original = graph.CreateSnapshot();
        var created = graph.Nodes.Count;
        Require(graph.History.Undo() && graph.Nodes.Count == 0 && graph.History.Redo() && graph.Nodes.Count == created,
            "Creation undo/redo");
        SpriteCompositionAuthoring.Apply(graph, graph.GetNode(node.Id), asset, data with { Fps = 6 });
        Require(ParticleSpriteAuthoring.Read(graph.GetNode(node.Id)).Composition?.Fps == 6, "Edit applies");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(original, graph.CreateSnapshot()) &&
            graph.History.Redo() && graph.History.Undo(), "Atomic edit undo/redo");
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        stream.Position = 0;
        var restored = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
        Require(GraphSnapshot.ContentEquals(original, restored), "Project JSON roundtrip");
        var read = ParticleSpriteAuthoring.Read(graph.GetNode(node.Id));
        Require(read.Composition?.Tracks[2].PoseAt(1.5) == front.PoseAt(1.5) && read.Path == asset.Path,
            "Composition JSON roundtrip");
        graph.PasteSnapshot(original, 100, 100);
        Require(graph.Nodes.Count(item => DirectDrawSchema.IsNode(item.Definition.Kind)) == 2, "Copied composition");
        var package = SpawnableGroupPackage.Compile(restored);
        using var render = JsonDocument.Parse(SpawnableGroupPackageBinary.Deserialize(
            SpawnableGroupPackageBinary.Serialize(package)).RootRenderConfiguration);
        Require(render.RootElement.GetProperty("cpuParticles").GetArrayLength() == 1, "One Direct Draw sprite draw");
        _ = fixtureDirectory; // Engine fixtures for compositions return with the SDK sprite kernel.
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new Exception($"Sprite composition: {message}.");
    }
}
