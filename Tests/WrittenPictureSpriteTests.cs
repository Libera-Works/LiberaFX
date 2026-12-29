using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;

/// <summary>
/// #450 a written sheet becomes a sprite: the sprite editor takes its tiles, and the user chooses the texture, also when the sheet
/// lies in the project of the connected engine. With a directory it leaves there what the tests of Godot and Unity read: the
/// sheet, and for each engine the package of the sprite. Their texture lies at a path with a space and Japanese letters.
/// </summary>
internal static class WrittenPictureSpriteTests
{
    private static readonly (string Engine, string Asset)[] Engines =
        [("Godot", "res://書いた絵/Written 2x2.res"), ("Unity", "Assets/書いた絵/Written 2x2.png")];

    public static void Run(string? keep = null)
    {
        var root = keep is null ? Directory.CreateTempSubdirectory("liberafx-written-sprite-").FullName : Directory.CreateDirectory(Path.GetFullPath(keep)).FullName;
        try
        {
            LocalizationService.Shared.SelectedLanguage = LocalizationService.Shared.Languages.Single(item => item.Id == "en");
            foreach (var engine in Engines) GodotPackagePreviewTests.RunWithDispatcher(VerifyAsync(root, engine.Engine, engine.Asset), TimeSpan.FromMinutes(2));
        }
        finally { if (keep is null) Directory.Delete(root, true); }
        Console.WriteLine("Written picture as a sprite PASS: its tiles, the texture chosen by hand, the packages for the engines.");
    }

    private static async Task VerifyAsync(string root, string engine, string asset)
    {
        // The folder is a project of this engine: that must change nothing.
        await File.WriteAllTextAsync(Path.Combine(root, "project.godot"), "");
        var main = new MainViewModel();
        try
        {
            var peer = Guid.NewGuid();
            var asked = 0;
            main.PreviewTelemetry.Connect(peer, 3, _ => { Interlocked.Increment(ref asked); return Task.CompletedTask; });
            Require(main.PreviewTelemetry.Receive(peer, JsonSerializer.SerializeToUtf8Bytes(new { type = "hello", version = 1, engine, role = "editor", capabilities = new[] { "assets" } })), "Hello is taken.");
            main.RefreshPreviewConnections();
            var graph = main.ActiveGraphProvider.Graph;
            var node = graph.CreateNode(new("ProceduralTexture"));
            graph.ApplyProceduralRecipe(node, WritePicturesTests.Moving());
            asked = 0;
            var result = await PictureWriting.WriteAsync(graph.CreateSnapshot(),
                new(node.Id, new() { Name = "Written", Width = 64, Height = 64, Frames = 4, Seconds = 1 }, root, true), main.PreviewAssets);
            Require(Path.GetFileName(result.Pictures.Files.Single()) == "Written_2x2.png" && asked == 0, "The sheet is written, and no engine is asked for anything.");
            var editor = main.SpriteEditorPane!.Editor;
            Require(main.OpenPicturesInSpriteEditor(result.Pictures.DescriptionFile) == LiberaFx.ViewModels.Panels.PictureTrack.New && editor.Cells.Count == 4 &&
                editor.Catalog.SelectedAsset is null && !editor.CanApply && editor.Status.Contains("Import the PNG", StringComparison.Ordinal), "The user imports the sheet and chooses it: " + editor.Status);
            Require(editor.SelectInitialAsset(peer, new(asset, "Written 2x2", "texture", engine)) && editor.CanApply, "The texture is chosen by hand.");
            graph.DeleteNodes([graph.GetNode(node.Id)]); // the sprite alone
            editor.Apply(false);
            var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph.CreateSnapshot()));
            Require(package.AsSpan().IndexOf(Encoding.UTF8.GetBytes(asset)) >= 0, $"{engine}: the package names the texture.");
            await File.WriteAllBytesAsync(Path.Combine(root, $"WrittenPicture.{engine.ToLowerInvariant()}.lfxp"), package);
        }
        finally { main.DisposeStorageFiles(); }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
