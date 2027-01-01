using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.Services.Sprite;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Windows;
using Microsoft.Extensions.DependencyInjection;

/// <summary>
/// #425 a Procedural Texture as pictures and back as a sprite: the time and the size of the pictures, the empty tile, the settings
/// on the card, the sprite editor's track, the dark frame, the window and MCP. The editor draws; no engine takes part.
/// </summary>
internal static class WritePicturesTests
{
    public static void Run()
    {
        var root = Directory.CreateTempSubdirectory("liberafx-write-pictures-").FullName;
        try
        {
            // The checks read the English texts.
            LocalizationService.Shared.SelectedLanguage = LocalizationService.Shared.Languages.Single(item => item.Id == "en");
            VerifyTimeAndSize(root);
            VerifyStill(root);
            VerifyEmptyBorder(root);
            GodotPackagePreviewTests.RunWithDispatcher(VerifySpriteEditorAsync(root), TimeSpan.FromMinutes(2));
            GodotPackagePreviewTests.RunWithDispatcher(VerifyWindowAndMcpAsync(root), TimeSpan.FromMinutes(2));
        }
        finally { Directory.Delete(root, true); }
        Console.WriteLine("Write pictures PASS: time and size of a texture's pictures, empty tile, card settings, track, dark frame, window, MCP.");
    }

    private static IEnumerable<GraphNodeSnapshot> Everything(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? Everything(child).Prepend(node) : [node]);

    /// <summary>#450: how long pictures take. Prints; nothing is compared. "Pixel by pixel" is how pictures that are not square were drawn before.</summary>
    public static void Timings()
    {
        var root = Directory.CreateTempSubdirectory("liberafx-write-pictures-").FullName;
        try
        {
            var flame = Everything(BundledSamples.Open("DarkFlame")).First(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralTexture");
            foreach (var (name, texture) in new[] { ("a simple texture that moves", Texture(Moving())), ("the flame texture of a sample", flame) })
            {
                foreach (var (width, height, frames) in new[] { (256, 256, 64), (256, 128, 64), (512, 512, 64), (512, 256, 64), (2048, 2048, 1), (2048, 1024, 1) })
                {
                    var clock = System.Diagnostics.Stopwatch.StartNew();
                    ProceduralPictures.Write(texture, new() { Name = "Time", Width = width, Height = height, Frames = frames, Seconds = 1 }, root, true);
                    var written = clock.Elapsed.TotalSeconds;
                    using var program = new ProceduralPixelEvaluator(Convert.FromBase64String(ProceduralTexturePreview.Key(texture)), new float[ProceduralPixelEvaluator.ParticleValues]);
                    clock.Restart();
                    Parallel.For(0, height / 16, part => program.Draw(width, height, part * 16, 16, .5, new float[width * 16 * 4]));
                    var lines = clock.Elapsed.TotalMilliseconds;
                    clock.Restart();
                    Parallel.For(0, height, y =>
                    {
                        var rgba = new float[4];
                        for (var x = 0; x < width; x++) program.Sample((x + .5f) / width, (y + .5f) / height, .5, rgba);
                    });
                    Console.WriteLine($"{name}, {frames} x {width} x {height}: written in {written:0.00} s; one picture {lines:0.0} ms in lines, {clock.Elapsed.TotalMilliseconds:0.0} ms pixel by pixel");
                }
            }
        }
        finally { Directory.Delete(root, true); }
    }

    private static ProceduralPixelOperation Pixel(uint kind, params float[] values) =>
        ProceduralResourceSchema.CreatePixel(kind, 0) with { InputA = 0, InputB = 0, Values = [.. values, .. new float[12 - values.Length]] };

    // Red is u, green the time, blue 0.5, and the alpha 1 or a round spot that does not reach the edge.
    internal static ProceduralRecipe Moving(bool spot = false) => new()
    {
        Operations =
        [
            Pixel(0), ProceduralResourceSchema.CreatePixel(2, 0), Pixel(1, .5f, .5f, .5f, .5f),
            spot ? Pixel(6, .5f, .5f, 0, .2f, .1f) with { InputA = 1 } : Pixel(1, 1, 1, 1, 1),
            Pixel(42, 3, 4) with { InputA = 1, InputB = 2 }
        ],
        OutputRegister = 5
    };

    private static GraphNodeSnapshot Texture(ProceduralRecipe recipe) => ProceduralPixelGraph.WithRecipe(
        new GraphNodeSnapshot(Guid.NewGuid(), new("ProceduralTexture"), "Spark", 0, 0, "", default), recipe);

    private static void VerifyTimeAndSize(string root)
    {
        var folder = Path.Combine(root, "time");
        var texture = Texture(Moving());
        // 7 pictures and the empty tile on 4 x 2 tiles, the time from 0.1 s over 0.7 s.
        var settings = new PictureSequenceSettings { Name = "Spark", Width = 32, Height = 16, Frames = 7, Seconds = .7, Start = .1, EmptyTile = true };
        var result = ProceduralPictures.Write(texture, settings, folder, false);
        var description = result.Pictures.Description;
        Require(description is { Frames: 7, Gutter: 1, Brightness: 1 } && description.Columns * description.Rows == 8 && !result.Pictures.CutAtEdge && !result.NoAlpha,
            "A picture that fills its tile gets a gutter: " + description);
        var (width, height, pixels) = PictureSequenceTests.Decode(File.ReadAllBytes(result.Pictures.Files.Single()));
        byte[] At(int x, int y) => pixels.AsSpan((y * width + x) * 4, 4).ToArray();
        Require(width == description.Columns * 32 && height == description.Rows * 16, "The sheet has the size of its tiles.");
        for (var frame = 0; frame < 7; frame++)
        {
            int left = frame % description.Columns * 32, top = frame / description.Columns * 16;
            // Frame k of n shows start + k x length / n, exactly.
            var time = PictureSequenceTests.Linear(At(left + 9, top + 8)[1]);
            Require(Math.Abs(time - (.1 + frame * .1)) < .005, $"Frame {frame} shows the time {time:0.000}.");
            Require(At(left + 9, top + 8)[3] == 255 && At(left, top)[3] == 255, "The picture is there up to its edge.");
        }
        var animation = description.Animation();
        Require(animation.Cells.Count == 8 && animation.Frames.Count == 7 && Math.Abs(animation.Fps - 10) < 1e-9 && animation.Frames.All(frame => frame.DurationFrames == 1),
            "Every picture is one frame at the rate of the writing, and the empty tile is a cell without a frame.");
        // The cell holds the whole picture: u runs over all of its 30 pixels and not over the 32 of the tile.
        var cell = animation.CellFor(animation.Frames[1]);
        Require(cell is { Width: 30, Height: 14 } && cell.X % 32 == 1 && cell.Y % 16 == 1, "The cell is cut one pixel inside the tile: " + cell);
        for (var x = 0; x < cell.Width; x++)
            Require(Math.Abs(PictureSequenceTests.Linear(At(cell.X + x, cell.Y + 5)[0]) - (x + .5) / cell.Width) < .005, $"Pixel {x} of the cell shows u = {(x + .5) / cell.Width:0.000}.");
        Require(At(cell.X - 1, cell.Y).SequenceEqual(At(cell.X, cell.Y)) && At(cell.X + 30, cell.Y).SequenceEqual(At(cell.X + 29, cell.Y)), "The gutter repeats the edge.");
        var dark = animation.Cells[7];
        Require(dark.Name == PictureSequenceDescription.DarkCell && Enumerable.Range(0, dark.Width).All(x => At(dark.X + x, dark.Y + 3)[3] == 0), "The empty tile is empty.");

        // A loop: the last frame is one step before the first one comes again.
        var loop = ProceduralPictures.Write(texture, settings with { Name = "Loop", Output = PictureOutput.Files, Frames = 4, Seconds = .4, Start = 0, Loop = true }, folder, false);
        var last = PictureSequenceTests.Decode(File.ReadAllBytes(loop.Pictures.Files[3])).Pixels;
        Require(loop.Pictures.Files.Count == 4 && Math.Abs(PictureSequenceTests.Linear(last[(8 * 32 + 9) * 4 + 1]) - .3) < .005 && loop.Pictures.Description.Gutter == 0,
            "The last of 4 frames in 0.4 s shows 0.3 s, and files need no gutter.");
        // Square pictures are drawn many lines at a time: the same pixels, also in the gutter.
        var square = ProceduralPictures.Write(texture, settings with { Name = "Square", Width = 40, Height = 40, Frames = 2, Seconds = .4, Start = .1 }, folder, false);
        var tiles = PictureSequenceTests.Decode(File.ReadAllBytes(square.Pictures.Files.Single()));
        for (var row = 0; row < 40; row++)
            for (var x = 0; x < 80; x++)
            {
                var at = (row * tiles.Width + x) * 4;
                Require(Math.Abs(PictureSequenceTests.Linear(tiles.Pixels[at]) - (Math.Clamp(x % 40 - 1, 0, 37) + .5) / 38) < .005 &&
                    Math.Abs(PictureSequenceTests.Linear(tiles.Pixels[at + 1]) - (x < 40 ? .1 : .3)) < .005, $"Pixel {x}, {row} of the square pictures.");
            }
        using var cancel = new CancellationTokenSource();
        cancel.Cancel();
        try { ProceduralPictures.Write(texture, settings, Path.Combine(root, "none"), false, cancellation: cancel.Token); throw new InvalidOperationException("A cancel must end the drawing."); }
        catch (OperationCanceledException) { }
        Require(!Directory.Exists(Path.Combine(root, "none")), "A cancel leaves no file.");
    }

    private static void VerifyStill(string root)
    {
        var texture = Texture(new() { Operations = [Pixel(1, 1, .5f, .25f, 1)], OutputRegister = 1 });
        Require(!ProceduralPictures.UsesTime(texture) && ProceduralPictures.UsesTime(Texture(Moving())), "Only a node that reads the time changes with it.");
        var result = ProceduralPictures.Write(texture, new() { Name = "Still", Width = 16, Height = 16, EmptyTile = true }, Path.Combine(root, "still"), false);
        Require(result.Pictures.Description is { Frames: 1, Columns: 1, Rows: 1, Gutter: 0 }, "A picture that does not change with time gives one frame.");
        var data = ProceduralPictures.Write(Texture(new() { Operations = [Pixel(1, 1, -1, 0, 0)], OutputRegister = 1 }), new() { Name = "Data", Width = 16, Height = 16 },
            Path.Combine(root, "still"), false);
        Require(data is { NoAlpha: true, CutValues: false }, "Colours without alpha are reported.");
        var negative = ProceduralPictures.Write(Texture(new() { Operations = [Pixel(1, 1, -1, 0, 1)], OutputRegister = 1 }), new() { Name = "Negative", Width = 16, Height = 16 },
            Path.Combine(root, "still"), false);
        Require(negative is { NoAlpha: false, CutValues: true }, "Values below 0 are reported.");
    }

    private static void VerifyEmptyBorder(string root)
    {
        var result = ProceduralPictures.Write(Texture(Moving(spot: true)), new() { Name = "Spot", Width = 32, Height = 32, Frames = 4, Seconds = .4 }, Path.Combine(root, "spot"), false);
        Require(result.Pictures.Description is { Gutter: 0, Columns: 2, Rows: 2 } && !result.Pictures.CutAtEdge &&
            result.Pictures.Description.Animation() is { Cells.Count: 4 } animation && animation.Cells[0] is { Width: 32, Height: 32 }, "A picture that ends before its tile keeps the whole tile.");
    }

    private static async Task VerifySpriteEditorAsync(string root)
    {
        // The folder of a Godot project, and an editor that is connected: the texture is the user's choice all the same.
        var folder = Directory.CreateDirectory(Path.Combine(root, "godot", "fx")).FullName;
        File.WriteAllText(Path.Combine(root, "godot", "project.godot"), "");
        var main = new MainViewModel();
        try
        {
            var peer = Guid.NewGuid();
            main.PreviewTelemetry.Connect(peer, 3, _ => Task.CompletedTask);
            Require(main.PreviewTelemetry.Receive(peer, """{"type":"hello","version":1,"engine":"Godot","role":"editor","capabilities":["assets"]}"""u8.ToArray()), "Hello is taken.");
            main.RefreshPreviewConnections();
            var texture = Texture(Moving());
            var settings = new PictureSequenceSettings { Name = "Spark", Width = 32, Height = 32, Frames = 3, Seconds = .3, EmptyTile = true };
            string Write(PictureSequenceSettings with, ProceduralRecipe? recipe = null) =>
                ProceduralPictures.Write(recipe is null ? texture : Texture(recipe), with, folder, true).Pictures.DescriptionFile;
            var editor = main.SpriteEditorPane!.Editor;
            Require(main.OpenPicturesInSpriteEditor(Write(settings)) == PictureTrack.New, "The first opening makes a new track.");
            Require(editor.Cells.Count == 4 && editor.Frames.Count == 3 && editor.SequenceFps == "10.0" && editor.SourceBitmap?.PixelSize.Width == 64 &&
                editor.Frames.Select(frame => editor.Cells.ToList().FindIndex(cell => cell.Id == frame.CellId)).SequenceEqual([0, 1, 2]), "The pictures lie on the track in order.");
            Require(editor.Catalog.SelectedAsset is null && !editor.CanApply && editor.Status.Contains("choose it as the texture", StringComparison.Ordinal), "The user chooses the texture: " + editor.Status);
            Require(editor.SelectInitialAsset(peer, new("res://fx/Spark_2x2.png", "Spark_2x2", "texture", "Godot")) && editor.CanApply, "Chosen.");

            // Hand-drawn timing: 2 for two frames, dark for one, then the rest.
            editor.SelectFrame(1);
            editor.SetFrameDuration(2);
            Require(editor.AddDarkFrame() && editor.Frames.Count == 4 && editor.Cells.Count == 4, "The dark frame uses the empty tile.");
            var dark = editor.Cells.Single(cell => cell.Id == editor.Frames[2].CellId);
            Require(dark.Name == PictureSequenceDescription.DarkCell && editor.Frames[2].DurationFrames == 1, "The dark frame follows the selected one.");
            Require(editor.TryBuildData(out var built, true) && ParticleSpriteAnimation.Compile(built, null) is not null, "A Sprite renderer takes the track.");
            var timing = editor.Frames.ToArray();

            // Written again, larger: the timing stays and the cells follow.
            Require(editor.OpenPictures(Write(settings with { Width = 64, Height = 64 }, Moving(spot: true))) == PictureTrack.Kept && editor.Frames.SequenceEqual(timing) &&
                editor.Cells[1] is { X: 64, Y: 0, Width: 64, Height: 64 } && editor.SourceBitmap?.PixelSize.Width == 128, "The same number of pictures keeps the timing.");
            Require(editor.CanApply && editor.Catalog.SelectedAsset?.Path == "res://fx/Spark_2x2.png", "And the texture that was chosen.");
            // The effect: the sprite is made, saved, and its timing is still known when only the effect is there.
            editor.Apply(false);
            var graph = main.ActiveGraphProvider.Graph;
            var sprite = graph.Nodes.SingleOrDefault(node => DirectDrawSchema.IsNode(node.Definition.Kind));
            Require(sprite is not null, "Apply makes a sprite node: " + editor.Status + " " + string.Join(", ", graph.Nodes.Select(node => node.Definition.Kind)));
            Require(DrawJson.SpriteData(graph.CreateSnapshot().Nodes.Single(node => node.Id == sprite!.Id))?.Frames.Count == 4, "Apply makes the sprite: " + editor.Status);
            graph.SelectNode(sprite);
            using (var later = new SpriteEditorViewModel(main))
                Require(later.OpenPictures(Write(settings)) == PictureTrack.Kept && later.Frames.Count == 4 && later.Frames[1].DurationFrames == 2, "The timing of the effect stays as well.");
            Require(editor.TrackFor(Write(settings with { Frames = 4 })) == PictureTrack.Changed && editor.Shows(Path.Combine(folder, "Spark.pictures.json")), "Another number of pictures is noticed.");
            Require(editor.OpenPictures(Path.Combine(folder, "Spark.pictures.json")) == PictureTrack.Changed && editor.Frames.Count == 4 && editor.Status.Contains('3') && editor.Status.Contains('4'),
                "Another number of pictures gives a new track and says so: " + editor.Status);
            Require(editor.TrackFor(Write(settings with { Name = "Other" })) is null, "A track of other pictures is not thrown away silently.");
            // Without an empty tile there is no dark frame, and the editor says how to get one.
            editor.OpenPictures(Write(settings with { Name = "Full", Frames = 4, EmptyTile = false }));
            Require(!editor.AddDarkFrame() && editor.Frames.Count == 4 && editor.Status.Contains("Empty tile", StringComparison.Ordinal), "A full sheet has no place for a dark frame: " + editor.Status);
            await Task.CompletedTask;
        }
        finally { main.DisposeStorageFiles(); }
    }

    private static async Task VerifyWindowAndMcpAsync(string root)
    {
        var folder = Path.Combine(root, "window");
        var main = new MainViewModel();
        try
        {
            var graph = main.ActiveGraphProvider.Graph;
            var node = graph.CreateNode(new("ProceduralTexture"));
            graph.ApplyProceduralRecipe(node, Moving());
            Guid id = node.Id;
            Require(WritePicturesWindow.Source(graph, id) is { } source && !PictureWriting.CanRepeat(source) &&
                WritePicturesWindow.Source(graph, graph.CreateNode(GraphNodeKind.Float).Id) is null, "A texture has pictures, a number has none.");
            var before = graph.CreateSnapshot();
            // The folder is asked for each time. Closing the dialog writes nothing.
            var opened = new List<string?>();
            var answers = new Queue<string?>([null, folder, folder]);
            Task<string?> Pick(string? start) { opened.Add(start); return Task.FromResult(answers.Dequeue()); }
            Directory.CreateDirectory(folder);
            await InWindowAsync(new(graph, id, main, pickFolder: Pick), async window =>
            {
                Click(window, "WritePictures");
                Require(opened.Count == 1 && Button(window, "WritePictures").IsEnabled && !Directory.EnumerateFileSystemEntries(folder).Any(), "A closed dialog writes nothing.");
                Require(!window.GetVisualDescendants().OfType<TextBlock>().Any(text => text.Text?.Contains("fluid", StringComparison.OrdinalIgnoreCase) == true), "The window of a texture does not speak of fluids.");
                Click(window, "WritePictures");
                await Until(() => Button(window, "OpenPictures").IsVisible, window);
                Click(window, "OpenPictures");
            });
            var sheet = Directory.GetFiles(folder, "*.png").Single();
            Require(sheet.EndsWith("_4x4.png", StringComparison.Ordinal) && main.SpriteEditorPane!.Opened is { Frames.Count: 15, Cells.Count: 16 }, "The window writes 15 pictures and an empty tile, and opens them.");
            Require(PictureWriting.CanRepeat(WritePicturesWindow.Source(graph, id)!), "The settings stay with the card.");
            var kept = graph.CreateSnapshot();
            graph.History.Undo();
            Require(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "They are one undo step.");
            graph.History.Redo();
            Require(GraphSnapshot.ContentEquals(kept, JsonSerializer.Deserialize<GraphSnapshot>(JsonSerializer.Serialize(graph.CreateSnapshot()))!), "They are saved.");

            // Again: one click writes the changed picture, and the timing in the sprite editor stays.
            main.SpriteEditorPane!.Opened!.SetFrameDuration(3);
            graph.ApplyProceduralRecipe(graph.GetNode(id), Moving(spot: true));
            var written = File.ReadAllBytes(sheet);
            await InWindowAsync(new(graph, id, main, again: true, pickFolder: Pick), window => Until(() => Button(window, "OpenPictures").IsVisible, window));
            Require(!written.SequenceEqual(File.ReadAllBytes(sheet)) && Directory.GetFiles(folder, "*.png").Length == 1 && main.SpriteEditorPane.Opened.Frames[0].DurationFrames == 3,
                "Again replaces the pictures and keeps the timing.");
            Require(opened.SequenceEqual([null, null, folder]), "The dialog opens where this card was written last, and nowhere of our choice before: " + string.Join(", ", opened.Select(item => item ?? "none")));
            // A copy of the card has the settings, but does not write over the pictures of the first.
            var card = graph.CreateSnapshot().Nodes.Single(item => item.Id == id);
            Require(!PictureWriting.CanRepeat(card with { Id = Guid.NewGuid(), Name = "Copy" }) && PictureWriting.Settings(card with { Id = Guid.NewGuid(), Name = "Copy" }) is { Name: "Copy", Frames: 15 },
                "A copy starts with its own name.");

            using var services = new ServiceCollection().AddSingleton(main).BuildServiceProvider();
            async Task<JsonElement> Mcp(int? frames, bool open) => JsonDocument.Parse(await WritePicturesMcpTools.Write(main.ActiveGraphProvider, main.PreviewAssets, services,
                id.ToString("D"), folder: folder, frames: frames, replace: true, openInSpriteEditor: open)).RootElement;
            foreach (var (wrong, says) in new (string?, string)[] { (null, "folder is missing"), ("Baked", "full path") })
                try
                {
                    await WritePicturesMcpTools.Write(main.ActiveGraphProvider, main.PreviewAssets, services, id.ToString("D"), folder: wrong, replace: true);
                    Require(false, "MCP must ask for the folder.");
                }
                catch (ModelContextProtocol.McpException error) { Require(error.Message.Contains(says, StringComparison.Ordinal), "MCP says what is wrong with the folder: " + error.Message); }
            var answer = await Mcp(null, open: true);
            Require(answer.GetProperty("frames").GetInt32() == 15 && answer.GetProperty("spriteEditorTrack").GetString() == "kept" && answer.GetProperty("files")[0].GetString() == sheet,
                "MCP writes again with the settings of the card: " + answer);
            Require(SpriteAnimationData.Deserialize(answer.GetProperty("spriteData")) is { Cells.Count: 16, Frames.Count: 15 }, "The answer has the sprite's data.");
            Require((await Mcp(8, open: false)).GetProperty("columns").GetInt32() == 3 && PictureWriting.Settings(WritePicturesWindow.Source(graph, id)!).Frames == 8, "What MCP changes stays with the card.");
        }
        finally { main.DisposeStorageFiles(); }
    }

    /// <summary>The pictures of the guide: the sprite editor with a written flame, hand-drawn timing and a dark frame.</summary>
    public static void Capture(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory)) throw new ArgumentException("Supply an absolute, new documentation capture directory.");
        Directory.CreateDirectory(directory);
        _ = new ThemeSettingsService();
        var text = LocalizationService.Shared;
        foreach (var language in new[] { "en", "ja" })
        {
            text.SelectedLanguage = text.Languages.Single(item => item.Id == language);
            var main = new MainViewModel();
            var written = ProceduralPictures.Write(Texture(TestGraphs.Picture("ToonFlame", "Flame picture")), new() { Name = "Flame", Width = 128, Height = 128, Frames = 15, Seconds = 1, EmptyTile = true },
                directory, true);
            var model = new SpriteEditorViewModel(main, loadSelected: false);
            model.OpenPictures(written.Pictures.DescriptionFile);
            model.SelectFrame(1);
            model.SetFrameDuration(2);
            model.AddDarkFrame();
            model.SelectFrame(1);
            var window = new Window { Width = 1380, Height = 860, Content = new LiberaFx.Views.Sprite.SpriteEditorView { DataContext = model } };
            Save(window, Path.Combine(directory, $"written-pictures-{language}.png"), 1380, 860);
            model.Dispose();

            var graph = main.ActiveGraphProvider.Graph;
            var node = graph.CreateNode(new("ProceduralTexture"));
            graph.ApplyProceduralRecipe(node, TestGraphs.Picture("ToonFlame", "Flame picture"));
            Save(new WritePicturesWindow(graph, node.Id, main), Path.Combine(directory, $"write-pictures-window-{language}.png"), 480, 640);
            main.DisposeStorageFiles();
        }
    }

    private static void Save(Window window, string file, int width, int height)
    {
        window.Show();
        try
        {
            for (var turn = 0; turn < 4; turn++) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); }
            using var picture = new RenderTargetBitmap(new Avalonia.PixelSize(width, height));
            picture.Render(window);
            picture.Save(file, PngBitmapEncoderOptions.Default);
        }
        finally { window.Close(); }
    }

    private static async Task InWindowAsync(WritePicturesWindow window, Func<WritePicturesWindow, Task> act)
    {
        window.Show();
        try { window.UpdateLayout(); await act(window); }
        finally { window.Close(); }
    }

    private static Button Button(Window window, string name) => window.GetLogicalButtons().Single(button => button.Name == name);
    private static void Click(Window window, string name) => Button(window, name).RaiseEvent(new RoutedEventArgs(Avalonia.Controls.Button.ClickEvent));

    private static IEnumerable<Button> GetLogicalButtons(this Window window) => Avalonia.LogicalTree.LogicalExtensions.GetLogicalDescendants(window).OfType<Button>();

    private static async Task Until(Func<bool> done, Window window)
    {
        for (var until = DateTime.UtcNow.AddSeconds(60); !done(); await Task.Delay(10))
            if (DateTime.UtcNow > until)
                throw new InvalidOperationException("The window did not finish: " + string.Join(" | ", window.GetVisualDescendants().OfType<TextBlock>().Select(text => text.Text)));
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
