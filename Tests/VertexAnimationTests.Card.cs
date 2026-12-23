using System.Text.Json;
using System.Text.Json.Nodes;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;

namespace LiberaFx.Tests;

internal static partial class VertexAnimationTests
{
    /// <summary>The card Vertex Animation in the editor: file, settings, undo, picture, Node Properties. With a folder, pictures to look at.</summary>
    public static void RunCard(string? pictures = null)
    {
        _library = PreviewNativeLibrary.ResolveLibraryPath();
        var folder = Path.Combine(Path.GetTempPath(), "liberafx-vertex-animation-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        try
        {
            Wait(Card(folder));
            Screen(folder);
            if (pictures is not null) Capture(folder, pictures);
        }
        finally { Directory.Delete(folder, true); }
        Console.WriteLine("Vertex Animation card: file, settings, undo, messages, picture and Node Properties passed.");
    }

    // A box of eight cubes. "Break" throws them apart, "Hover" moves the lowest up and back.
    private static byte[] Crate(float far = 1)
    {
        var make = new GltfFileTests.Maker();
        var cube = Box(System.Numerics.Vector3.Zero, new(.24f));
        float[] Flat(System.Numerics.Vector3[] values) => [.. values.SelectMany(value => new[] { value.X, value.Y, value.Z })];
        make.Meshes.Add(new JsonObject { ["primitives"] = new JsonArray(new JsonObject
        {
            ["attributes"] = new JsonObject { ["POSITION"] = make.Floats("VEC3", 3, Flat(cube.Positions)), ["NORMAL"] = make.Floats("VEC3", 3, Flat(cube.Normals)) },
            ["indices"] = make.Accessor(make.View(GltfFileTests.Shorts(cube.Indices)), 5123, "SCALAR", cube.Indices.Length)
        }) });
        var times = make.Floats("SCALAR", 1, 0, 1);
        var threeTimes = make.Floats("SCALAR", 1, 0, .5f, 1);
        JsonArray samplers = [], channels = [];
        for (var piece = 0; piece < 8; piece++)
        {
            float x = (piece & 1) - .5f, y = (piece >> 1 & 1) - .5f, z = (piece >> 2) - .5f;
            make.Nodes.Add(new JsonObject { ["name"] = "Piece" + piece, ["mesh"] = 0, ["translation"] = new JsonArray(x * .5f, y * .5f, z * .5f) });
            channels.Add(new JsonObject { ["sampler"] = samplers.Count, ["target"] = new JsonObject { ["node"] = piece, ["path"] = "translation" } });
            samplers.Add(new JsonObject { ["input"] = times, ["output"] = make.Floats("VEC3", 3, x * .5f, y * .5f, z * .5f, x * (1 + far), y * (1 + far), z * (1 + far)) });
        }
        make.Root["animations"] = new JsonArray(
            new JsonObject { ["name"] = "Break", ["samplers"] = samplers, ["channels"] = channels },
            new JsonObject
            {
                ["name"] = "Hover", ["samplers"] = new JsonArray(new JsonObject { ["input"] = threeTimes, ["output"] = make.Floats("VEC3", 3, -.25f, -.25f, -.25f, -.25f, -1, -.25f, -.25f, -.25f, -.25f) }),
                ["channels"] = new JsonArray(new JsonObject { ["sampler"] = 0, ["target"] = new JsonObject { ["node"] = 0, ["path"] = "translation" } })
            });
        return make.Glb();
    }

    private static (GraphWorkspaceViewModel Graph, GraphNodeViewModel Card) OpenCard(string folder)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager()) { ProjectFileKey = Path.Combine(folder, "effect.lfxproj") };
        return (graph, graph.CreateNode(GraphNodeDefinition.All.Single(item => item.TypeName == VertexAnimationCard.NodeKind).Kind, 0, 0));
    }

    private static async Task Card(string folder)
    {
        var (graph, card) = OpenCard(folder);
        GraphNodeSnapshot Shot() => graph.CreateCurrentSnapshot().Nodes.Single(node => node.Id == card.Id);
        VertexAnimationInfo Info() => VertexAnimationCard.Info(Shot()) ?? throw new InvalidOperationException("The card has no frames.");
        void Set(string id, object value) => graph.SetParameter(card, id, JsonSerializer.SerializeToElement(value));
        async Task Refuse(string message, Func<Task> action)
        {
            var before = JsonSerializer.Serialize(Shot());
            try { await action(); }
            catch (Exception exception) when (exception is InvalidDataException or InvalidOperationException or IOException)
            {
                Require(exception.Message.Contains(message, StringComparison.Ordinal), $"'{exception.Message}' does not say '{message}'");
                Require(JsonSerializer.Serialize(Shot()) == before, "a refused change must change nothing: " + message);
                return;
            }
            throw new InvalidOperationException("not refused: " + message);
        }

        // A setting without a file is only a setting.
        Set(VertexAnimationCard.LoopParameter, "off");
        Require(graph.History.Undo() && VertexAnimationCard.Data(Shot()) is null, "an empty card has no frames");
        card = graph.Nodes.Single(node => node.Id == card.Id);
        await Refuse(".glb", () => graph.ReadVertexAnimationAsync(card));
        Directory.CreateDirectory(Path.Combine(folder, "models"));
        var path = Path.Combine(folder, "models", "crate.glb");
        File.WriteAllBytes(path, Crate());
        await graph.ReadVertexAnimationAsync(card, path);
        Require(VertexAnimationCard.File(Shot()) == "models/crate.glb", "a file of the project's folder is kept by its place from there");
        Require(Info() is { Clip: "Break", Clips: ["Break", "Hover"], Pieces: true, PieceCount: 8, Vertices: 192, Frames: 31, Loop: false } && Math.Abs(Info().Size[0] - 2.48f) < .01f, "the frames of the first animation: " + Info());
        using (var made = VertexAnimationFile.Read(VertexAnimationCard.Data(Shot())!, _library)) Require(made.Info.Frames == 31, "the card holds the file of the frames");

        // Another animation, and the settings that the frames depend on, each in one undoable step.
        Set(VertexAnimationCard.ClipParameter, "Hover");
        Require(Info() is { Clip: "Hover", Frames: 30, Loop: true }, "a clip that ends as it began loops by itself");
        Set(VertexAnimationCard.LoopParameter, "off");
        Require(Info() is { Frames: 31, Loop: false }, "without a loop it stops at its end");
        Set(VertexAnimationCard.RateParameter, 10);
        Require(Info() is { Frames: 11, FrameRate: 10 }, "ten frames a second");
        var data = VertexAnimationCard.Data(Shot())!;
        Set(VertexAnimationCard.StartParameter, "random");
        Require(VertexAnimationCard.Data(Shot())!.SequenceEqual(data), "the start is no matter of the frames");
        Require(graph.History.Undo() && graph.History.Undo() && Info() is { Frames: 31, Loop: false }, "undo brings a setting and its frames back together");
        card = graph.Nodes.Single(node => node.Id == card.Id);
        await Refuse("no animation 'Walk'", () => { Set(VertexAnimationCard.ClipParameter, "Walk"); return Task.CompletedTask; });
        await Refuse("1 to 240", () => { Set(VertexAnimationCard.RateParameter, 0); return Task.CompletedTask; });
        await Refuse("Only .glb", () => { Set(VertexAnimationCard.FileParameter, "models/crate.obj"); return Task.CompletedTask; });

        // The file changes: the card says so and keeps its frames until it is told to read again.
        var text = LocalizationService.Shared;
        Require(!graph.VertexAnimationStatus(card).Contains(text.Get("VertexAnimation.Changed"), StringComparison.Ordinal), "an unchanged file");
        File.WriteAllBytes(path, Crate(2));
        File.SetLastWriteTimeUtc(path, DateTime.UtcNow.AddMinutes(1));
        Require(graph.VertexAnimationStatus(card).Contains(text.Get("VertexAnimation.Changed"), StringComparison.Ordinal), "a changed file is told");
        var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
        graph.SelectNode(card);
        Require(pane is { IsVertexAnimationCard: true, HasVertexAnimationClips: true, VertexAnimationClip: "Hover" }, "Node Properties shows the animations");
        pane.VertexAnimationClip = "Break";
        Require(Info() is { Clip: "Break" } && Math.Abs(Info().Size[0] - 3.48f) < .01f, "the new file is read with the next change");
        await pane.ReadVertexAnimationAsync();
        Require(!pane.VertexAnimationStatus.Contains(text.Get("VertexAnimation.Changed"), StringComparison.Ordinal), "read again");
        File.Delete(path);
        Require(graph.VertexAnimationStatus(card).Contains(text.Get("VertexAnimation.Missing"), StringComparison.Ordinal), "a missing file is told");
        await Refuse("is not there", () => { Set(VertexAnimationCard.RateParameter, 12); return Task.CompletedTask; });

        // The project keeps the frames, so another PC needs no file.
        var other = new GraphWorkspaceViewModel(new UndoRedoManager());
        other.InitializeFromSnapshot(graph.CreateSnapshot());
        var opened = other.CreateCurrentSnapshot().Nodes.Single(node => node.Id == card.Id);
        Require(VertexAnimationCard.Data(opened)!.SequenceEqual(VertexAnimationCard.Data(Shot())!) && VertexAnimationCard.Picture(opened, _library)!.Vertices.Length == 192 * 18, "the project keeps the frames");
    }

    private static void Screen(string folder)
    {
        var path = Path.Combine(folder, "crate.glb");
        File.WriteAllBytes(path, Crate());
        var (graph, card) = OpenCard(folder);
        var window = new Window { Content = new GraphEditorView { DataContext = graph }, Width = 900, Height = 600 };
        window.Show();
        try
        {
            Pump(window, () => card.PictureProblem.Length > 0);
            Require(card is { HasPicture: true, Picture: null } && card.PictureProblem == LocalizationService.Shared.Get("VertexAnimation.Choose"), "an empty card asks for a file: " + card.PictureProblem);
            Wait(graph.ReadVertexAnimationAsync(card, path));
            Pump(window, () => card.Picture is not null);
            Require(card is { Picture: not null, HasPictureProblem: false }, "the card shows a frame: " + card.PictureProblem);
            var picture = card.Picture;
            graph.SetParameter(card, VertexAnimationCard.StartParameter, JsonSerializer.SerializeToElement("random"));
            Pump(window, () => false, .3);
            Require(ReferenceEquals(card.Picture, picture), "a setting that moves nothing draws nothing again");
            graph.SetParameter(card, VertexAnimationCard.ClipParameter, JsonSerializer.SerializeToElement("Hover"));
            Pump(window, () => !ReferenceEquals(card.Picture, picture));
            Require(card.Picture is not null && !ReferenceEquals(card.Picture, picture), "another animation has another picture");
        }
        finally { window.Close(); }

        // The compiler says which card stands in the way until an engine draws it.
        var root = LiberaFx.Services.Samples.ParticleSamples.Create(LiberaFx.Services.Samples.ParticleSamples.PetalsName);
        var model = root.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralModel");
        var definition = GraphNodeDefinition.Find(card.Definition.Kind)!;
        var moving = new GraphNodeSnapshot(model.Id, definition.Kind, "My crate", 0, 0, definition.PortType, definition.PortCategory);
        var changed = root with { Nodes = [.. root.Nodes.Select(node => node.Id == model.Id ? moving : node)], Connections = [.. root.Connections.Where(edge => edge.TargetNodeId != model.Id)] };
        try { SpawnableGroupPackage.Compile(changed); }
        catch (InvalidDataException exception)
        {
            Require(exception.Message.Contains("'My crate' is a Vertex Animation", StringComparison.Ordinal), exception.Message);
            return;
        }
        throw new InvalidOperationException("Vertex animation: the compiler must name the card");
    }

    private static void Capture(string folder, string directory)
    {
        Directory.CreateDirectory(directory);
        var text = LocalizationService.Shared;
        var (language, nodes) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == id);
                var (graph, card) = OpenCard(folder);
                Wait(graph.ReadVertexAnimationAsync(card, Path.Combine(folder, "crate.glb")));
                Save(new() { Width = 700, Height = 520, Content = new GraphEditorView { DataContext = graph } }, "card-" + id);
                graph.SelectNode(card);
                Save(new() { Width = 420, Height = 760, Content = new NodePropertiesView { DataContext = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph)) } }, "properties-" + id);
            }
        }
        finally { (text.SelectedLanguage, text.SelectedNodeLanguage) = (language, nodes); }

        void Save(Window window, string name)
        {
            window.Show();
            try
            {
                Pump(window, () => false, 1);
                using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Width, (int)window.Height));
                bitmap.Render(window);
                bitmap.Save(Path.Combine(directory, name + ".png"), PngBitmapEncoderOptions.Default);
            }
            finally { window.Close(); }
        }
    }

    private static void Pump(Window window, Func<bool> done, double seconds = 15)
    {
        var until = DateTime.UtcNow.AddSeconds(seconds);
        do { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Thread.Sleep(5); } while (!done() && DateTime.UtcNow < until);
    }

    private static void Wait(Task task)
    {
        for (var spin = 0; spin < 12000 && !task.IsCompleted; spin++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
        Require(task.IsCompleted, "the work did not end in a minute");
        task.GetAwaiter().GetResult();
    }
}
