using System.Text;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.CardPictures;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Graph;

/// <summary>#481: the pictures that made-up engines send of their assets.</summary>
internal static partial class ReferencePictureTests
{
    private const string UnrealRock = "/Game/Rock.Rock", UnrealSand = "/Game/Sand.Sand", GodotRock = "res://rock.tres";

    private static void EngineAssets(string? output)
    {
        EngineThumbnails.Shared.Clear();
        AssetNames();
        Thumbnails();
        foreach (var engine in new[] { "Unreal", "Unity", "Godot" }) EngineCards(engine, output);
        EngineThumbnails.Shared.Clear();
    }

    private static byte[] Png(Color color)
    {
        using var bitmap = new RenderTargetBitmap(new PixelSize(64, 64));
        using (var context = bitmap.CreateDrawingContext())
        {
            context.FillRectangle(new SolidColorBrush(color), new Rect(0, 0, 64, 64));
            context.FillRectangle(Brushes.White, new Rect(16, 16, 32, 32));
        }
        using var stream = new MemoryStream();
        bitmap.Save(stream, PngBitmapEncoderOptions.Default);
        return stream.ToArray();
    }

    private static void WaitFor(Func<bool> done, string what)
    {
        var end = DateTime.UtcNow.AddSeconds(20);
        while (!done() && DateTime.UtcNow < end) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(2); }
        Require(done(), what);
    }

    private static void Settle()
    {
        var end = DateTime.UtcNow.AddMilliseconds(150);
        while (DateTime.UtcNow < end) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(2); }
    }

    // Each engine is asked for the asset by the name that it has for it, and by no name of another engine.
    private static void AssetNames()
    {
        var (unity, other) = (new EngineProjectIdentity("Unity", Guid.NewGuid()), new EngineProjectIdentity("Unity", Guid.NewGuid()));
        var texture = Node("EngineTexture", Text("assetPath", UnrealRock));
        var material = Node("EngineMaterial", new NodeParameterSnapshot("materialSchema", "string", JsonSerializer.SerializeToElement(RenderNodeSchema.EncodeMaterials([new(0, UnrealSand, "Sand", [])]))));
        var (draw, empty) = (Node("DirectDraw"), Node("EngineModel"));
        GraphSnapshot graph = new([texture, material, draw, empty], [new(material.Id, draw.Id, "cpu:material", "value")]);
        var reference = Guid.NewGuid().ToString("D") + ":0";
        var identities = EngineResourceBindings.Record(null, texture.Id, [], "assetPath", "texture", "Rock", unity, new("unity.asset-guid-local-id.v1", reference));
        var found = ReferencedResources.Of(graph, graph);
        Require(found[texture.Id] is [{ Kind: ReferencedKind.Engine } own] && own.Source == texture && PictureRow.IsOpenAtFirst(texture, found[texture.Id]), "The card of an engine's asset shows it, and is open at first.");
        Require(!found.ContainsKey(empty.Id), "A card without an asset shows nothing.");
        Require(found[draw.Id] is [{ Kind: ReferencedKind.Engine } wired] && wired.WithAsset(null).Asset is { } sand && sand.In("Unreal", null) == UnrealSand && sand.In("Godot", null) is null,
            "A card shows the material that is wired to it, and only the engine that can have it is asked.");
        var rock = found[texture.Id][0].WithAsset(identities).Asset!;
        Require(rock.In("Unreal", null) == UnrealRock && rock.In("Unity", unity) == reference && rock.In("Unity", null) == reference && rock.In("Unity", other) is null && rock.In("Godot", null) is null,
            "An engine has its own name for the asset, in its own project.");
    }

    private static void Thumbnails()
    {
        var png = Png(Colors.OrangeRed);
        var asked = new List<(string Engine, string Asset)>();
        var (source, view, otherView) = (new object(), new object(), new object());
        var store = new EngineThumbnails();
        EngineThumbnails.Connection[] engines = [];
        var waiting = new TaskCompletionSource<EngineAssetThumbnail>();
        store.Use(source, () => engines, (engine, asset) =>
        {
            asked.Add((engine.Engine, asset));
            return asset == "/Game/Slow.Slow" ? waiting.Task : asset == "/Game/None.None" ? Task.FromException<EngineAssetThumbnail>(new InvalidOperationException("No picture."))
                : Task.FromResult(new EngineAssetThumbnail(asset, "image/png", png, 64, 64));
        });
        EngineAssetUse Asset(string path) => new(path, []);
        var (rock, sand, none, slow) = (Asset(UnrealRock), Asset(UnrealSand), Asset("/Game/None.None"), Asset("/Game/Slow.Slow"));
        store.Ask(view, [rock]);
        Settle();
        Require(asked.Count == 0 && store.Get(rock) is null, "Without an engine nothing is asked.");
        engines = [new(Guid.NewGuid(), "Unreal")];
        store.EnginesChanged();
        store.Ask(view, [slow, rock]);
        store.Ask(view, [slow, sand]);
        Require(asked.Count == 1, "One picture at a time.");
        waiting.SetResult(new("", "image/png", png, 64, 64));
        WaitFor(() => store.Get(sand) is not null, "The picture of a card in view comes.");
        Require(!asked.Contains(("Unreal", UnrealRock)), "A card that left the view is not asked for.");
        store.Ask(otherView, [sand, none]);
        store.Ask(view, [sand, none]);
        Settle();
        store.Ask(view, [sand, none]);
        Settle();
        Require(asked.Count(item => item.Asset == UnrealSand) == 1 && asked.Count(item => item.Asset == "/Game/None.None") == 1, "Each asset is asked for once, also one without a picture.");
        Require(store.Get(none) is null, "An asset without a picture has none.");
        var first = store.Get(sand);
        engines = [];
        store.EnginesChanged();
        store.Ask(view, [sand]);
        Settle();
        Require(ReferenceEquals(store.Get(sand), first), "A picture stays when the engine is gone.");
        engines = [new(Guid.NewGuid(), "Unreal")];
        store.EnginesChanged();
        store.Ask(view, [sand]);
        WaitFor(() => !ReferenceEquals(store.Get(sand), first), "A new connection brings a new picture: the asset may have changed.");
        // An asset with a name in two engines: the second is asked only when the first has no picture.
        var both = new EngineAssetUse("/Game/None.None", [(new("Godot", Guid.NewGuid()), GodotRock)]);
        engines = [new(Guid.NewGuid(), "Unreal"), new(Guid.NewGuid(), "Godot")];
        store.EnginesChanged();
        store.Ask(view, [both]);
        WaitFor(() => store.Get(both) is not null, "The next engine is asked.");
        Require(asked.Contains(("Godot", GodotRock)), "The next engine is asked by its own name.");
        store.Leave(new object());
        store.Ask(view, [rock]);
        WaitFor(() => store.Get(rock) is not null, "Another editor that closes does not take the engines away.");
        store.Leave(source);
        store.Ask(view, [slow]);
        Require(store.Get(rock) is not null, "A picture stays when its editor closes.");
    }

    // The whole way: an engine connects, the cards of the open graph ask it, and it goes again.
    private static void EngineCards(string engine, string? output)
    {
        var main = new MainViewModel();
        main.DisposeAssetBrowser();
        var coordinator = main.AssetBrowser;
        var (peer, project) = (Guid.NewGuid(), new EngineProjectIdentity(engine, Guid.NewGuid()));
        var format = EngineTargets.Require(engine).BindingFormat;
        string Name(string asset) => engine switch { "Unreal" => $"/Game/{asset}.{asset}", "Godot" => $"res://{asset}.tres", _ => new Guid(Encoding.UTF8.GetBytes(asset.PadRight(16))).ToString("D") + ":2100000" };
        var (texture, material, mesh, far) = (Node("EngineTexture", Text("assetPath", "/Game/Other.Other")), Node("EngineMaterial", new NodeParameterSnapshot("materialSchema", "string",
            JsonSerializer.SerializeToElement(RenderNodeSchema.EncodeMaterials([new(0, "/Game/Other.Other", "Other", [])])))), Node("EngineModel", Text("assetPath", "/Game/Other.Other")), Node("EngineTexture", Text("assetPath", "/Game/Other.Other")));
        var draw = Node("DirectDraw") with { ChildGraph = DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin) };
        ResourceIdentityDocument? identities = null;
        foreach (var (node, location, kind, asset) in new[] { (texture, "assetPath", "texture", "Smoke"), (material, "material:0", "material", "Stone"), (mesh, "assetPath", "model", "Rock"), (far, "assetPath", "texture", "Far") })
            identities = EngineResourceBindings.Record(identities, node.Id, [], location, kind, asset, project, new(format, Name(asset)));
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(new GraphSnapshot([texture with { X = 40, Y = 40, Name = "Smoke" }, material with { X = 340, Y = 40, Name = "Stone" }, mesh with { X = 340, Y = 300, Name = "Rock" }, draw with { X = 700, Y = 40 }, far with { X = 90000, Y = 90000, Name = "Far" }],
            [new(material.Id, draw.Id, materialPin, "value"), new(mesh.Id, draw.Id, modelPin, "value")]) { ResourceIdentities = identities });
        var requests = new List<string>();
        var pictures = new Dictionary<string, byte[]> { [Name("Smoke")] = Png(Colors.SlateGray), [Name("Stone")] = Png(Colors.Peru) };
        var pending = 2;
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 1300, Height = 600, Content = view };
        window.Show();
        GraphNodeViewModel Card(GraphNodeSnapshot node) => graph.Nodes.Single(item => item.Id == node.Id);
        CardReference Shown(GraphNodeSnapshot node) => Card(node).References.Single();
        ReferencePictureView Drawn(CardReference item) => view.GetVisualDescendants().OfType<ReferencePictureView>().Single(shown => shown.DataContext == item);
        IEnumerable<Border> Boxes(ReferencePictureView shown) => shown.GetVisualDescendants().OfType<Border>().Where(border => border.IsEffectivelyVisible && border.Background is not null);
        try
        {
            WaitFor(() => graph.Nodes.Count(node => node.References.Count > 0) == 5, "The cards name their assets.");
            Card(draw).ReferencesOpen = true;
            Settle(); // the view first frames the whole graph by itself
            graph.SetSelection([.. graph.Nodes.Where(node => node.Id != far.Id)], []);
            view.FrameSelection();
            graph.SetSelection([], []);
            Settle();
            Require(new[] { texture, material, mesh }.All(node => Card(node) is { HasReferences: false, ShowsReferences: false }), "Without an engine the card of an asset has no row for a picture.");
            Require(Card(draw).References is [{ IsLine: true, HasBox: false }, { IsLine: true, HasBox: false }] && Card(draw).ShowsReferences, "A card that the assets are wired to names each in one line, without a box.");
            Require(Card(draw).References.All(item => Drawn(item) is { Bounds.Height: > 10 and < PictureRow.NameHeight + 1 } line && !Boxes(line).Any()), "A line is as high as its text: " + string.Join(", ", Card(draw).References.Select(item => $"{Drawn(item).Bounds.Height}, {Boxes(Drawn(item)).Count()} boxes")));
            var (low, room, reserved) = (Card(texture).RenderedHeight, GraphFlowLayout.Bounds(Card(texture)).Height, GraphFlowLayout.Bounds(Card(draw)).Height);
            Save(engine + "-before");
            main.PreviewTelemetry.Connect(peer, 3, bytes =>
            {
                using var command = JsonDocument.Parse(bytes.AsMemory(CompiledPreviewProtocol.HeaderSize));
                var root = command.RootElement;
                var (requestId, type) = (root.GetProperty("requestId").GetGuid(), root.GetProperty("type").GetString());
                object response;
                if (type == "resource_identity_project")
                    response = new { type = "resource_identity_result", requestId, operation = root.GetProperty("operation").GetString(), status = "Ready", projectState = "Ready", project = new { engine, projectId = project.ProjectId.ToString("D") } };
                else
                {
                    var path = root.GetProperty("path").GetString()!;
                    requests.Add(path);
                    response = path == Name("Stone") && pending-- > 0 ? new { type = "asset_result", requestId, operation = "thumbnail", path, pending = true }
                        : pictures.TryGetValue(path, out var png) ? new { type = "asset_result", requestId, operation = "thumbnail", path, mime = "image/png", width = 64, height = 64, imageBase64 = Convert.ToBase64String(png) }
                        : new { type = "asset_result", requestId, operation = "thumbnail", error = "No picture." };
                }
                Require(main.PreviewAssets.Receive(peer, JsonSerializer.SerializeToUtf8Bytes(response)), "The answer of the made-up engine was refused.");
                return Task.CompletedTask;
            });
            Require(main.PreviewTelemetry.Receive(peer, JsonSerializer.SerializeToUtf8Bytes(new { type = "hello", version = 1, engine, role = "editor", capabilities = new[] { "assets", "resourceIdentity" }, viewerName = "Made-up engine" })), "The made-up engine was refused.");
            main.RefreshPreviewConnections();
            try { WaitFor(() => Shown(texture).Picture is not null && Shown(material).Picture is not null, $"{engine}: the pictures come to the cards, also one that the engine must draw first."); }
            catch (InvalidOperationException error) { throw new InvalidOperationException($"{error.Message} Connected: {string.Join(", ", coordinator.ConnectedEngines())}. Asked: {string.Join(", ", requests)}."); }
            WaitFor(() => requests.Contains(Name("Rock")), "Every card in view is asked for.");
            Settle();
            Require(Card(texture).ShowsReferences && Card(material).ShowsReferences && !Card(mesh).HasReferences, "Only an asset with a picture has the row.");
            Require(Card(draw).References is [{ Picture: not null, IsLine: false }, { Picture: null, IsLine: true }], "The line stays only where the engine has no picture.");
            Require(Boxes(Drawn(Card(draw).References[0])).Count() == 1 && !Boxes(Drawn(Card(draw).References[1])).Any(), "The box comes with the picture, and only there.");
            Require(Card(texture).RenderedHeight > low && Card(texture).RenderedHeight <= room && Card(draw).RenderedHeight <= reserved && Card(texture).PictureRoom == 0,
                $"The card grows downward, and the layout had left the room: {low} to {Card(texture).RenderedHeight} in {room}, and {Card(draw).RenderedHeight} in {reserved}.");
            Require(Card(mesh).PictureRoom > 0, "The layout leaves the room of a picture that may still come.");
            Require(!requests.Contains(Name("Far")) && !requests.Any(name => name.Contains("Other")) && requests.Count(name => name == Name("Smoke")) == 1 && requests.Count(name => name == Name("Stone")) == 3,
                $"{engine}: one question for each card in view, by the engine's own name: {string.Join(", ", requests)}");
            Save(engine + "-connected");
            main.PreviewAssets.Disconnect(peer);
            main.PreviewTelemetry.Disconnect(peer);
            main.RefreshPreviewConnections();
            Settle();
            Require(coordinator.ConnectedEngines().Count == 0 && Shown(texture).Picture is not null, "A picture stays on the card when the engine is gone.");
            // Folded, it has the button and no picture; another start of the editor must not lose both.
            Card(texture).ReferencesOpen = false;
            Settle();
            Require(Card(texture) is { HasReferences: true, ShowsReferences: false, PictureRoom: 0 }, "A folded card keeps the button that unfolds it.");
            view.DataContext = null;
            Settle();
            view.DataContext = graph;
            WaitFor(() => Shown(texture).Picture is not null && Card(texture) is { HasReferences: true, ShowsReferences: false }, "A picture is there when the graph opens again, also for a folded card.");
        }
        finally
        {
            Card(texture).ReferencesOpen = true;
            Card(draw).ReferencesOpen = false;
            window.Close();
            main.DisposeAssetBrowser();
            main.DisposeStorageFiles();
        }

        void Save(string name)
        {
            if (output is null) return;
            Directory.CreateDirectory(output);
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
            using var bitmap = new RenderTargetBitmap(new PixelSize(1300, 600));
            bitmap.Render(view);
            bitmap.Save(Path.Combine(output, $"engine-assets-{name}.png"), PngBitmapEncoderOptions.Default);
        }
    }
}
