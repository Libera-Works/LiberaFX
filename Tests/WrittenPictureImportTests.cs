using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.Converter.Cpu;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Windows;

/// <summary>
/// #450 written pictures reach the project of the connected engine: the folder that is suggested, the request, the asset that the
/// sprite editor takes. The three engines are played by this test. With a directory it also leaves there what their real tests read:
/// for each engine the project with the sheet, and the package of the sprite.
/// </summary>
internal static class WrittenPictureImportTests
{
    private static readonly (string Engine, string Marker, string Folder, string Asset)[] Engines =
    [
        ("Godot", "project.godot", "LiberaPictures", "res://LiberaPictures/Written_2x2.png"),
        ("Unity", "ProjectSettings/ProjectVersion.txt", "Assets/LiberaPictures", "Assets/LiberaPictures/Written_2x2.png"),
        ("Unreal", "Game.uproject", "LiberaPictures", "/Game/LiberaPictures/Written_2x2.Written_2x2")
    ];

    public static void Run(string? keep = null)
    {
        var root = keep is null ? Directory.CreateTempSubdirectory("liberafx-written-import-").FullName : Directory.CreateDirectory(Path.GetFullPath(keep)).FullName;
        try
        {
            LocalizationService.Shared.SelectedLanguage = LocalizationService.Shared.Languages.Single(item => item.Id == "en");
            VerifyFolders(root);
            foreach (var engine in Engines) GodotPackagePreviewTests.RunWithDispatcher(VerifyAsync(root, engine), TimeSpan.FromMinutes(2));
        }
        finally { if (keep is null) Directory.Delete(root, true); }
        Console.WriteLine("Written pictures import PASS: the project's folder, the request to each engine, the texture of the sprite, refusals.");
    }

    private static string Project(string root, (string Engine, string Marker, string Folder, string Asset) engine)
    {
        var project = Path.Combine(root, engine.Engine.ToLowerInvariant());
        var marker = Path.Combine(project, engine.Marker);
        Directory.CreateDirectory(Path.GetDirectoryName(marker)!);
        if (!File.Exists(marker)) File.WriteAllText(marker, "");
        return project;
    }

    private static void VerifyFolders(string root)
    {
        foreach (var engine in Engines)
        {
            var project = Project(root, engine);
            Require(EngineProjectFile.PicturesFolder(engine.Engine, project.Replace('\\', '/')) == Path.GetFullPath(Path.Combine(project, engine.Folder)), "The pictures' folder of " + engine.Engine);
        }
        // An engine on another computer names a folder that is not here, or that is something else.
        Require(EngineProjectFile.PicturesFolder("Godot", Path.Combine(root, "none")) is null && EngineProjectFile.PicturesFolder("Godot", Path.Combine(root, "unity")) is null &&
            EngineProjectFile.PicturesFolder("Unreal", "game") is null && EngineProjectFile.PicturesFolder("Unreal", @"\\server\game") is null &&
            EngineProjectFile.PicturesFolder(null, null) is null, "Only a project that is here counts.");
    }

    private static async Task VerifyAsync(string root, (string Engine, string Marker, string Folder, string Asset) engine)
    {
        var project = Project(root, engine);
        var main = new MainViewModel();
        try
        {
            var peer = Guid.NewGuid();
            var asked = new List<string>();
            string? refusal = null;
            main.PreviewTelemetry.Connect(peer, 3, bytes =>
            {
                using var command = JsonDocument.Parse(bytes.AsMemory(CompiledPreviewProtocol.HeaderSize));
                if (command.RootElement.GetProperty("type").GetString() != "asset_import") return Task.CompletedTask;
                asked.Add(command.RootElement.GetProperty("file").GetString()!);
                var requestId = command.RootElement.GetProperty("requestId").GetGuid();
                var reply = JsonSerializer.SerializeToUtf8Bytes(new { type = "asset_result", requestId, operation = "import", path = refusal is null ? engine.Asset : null, error = refusal });
                _ = Task.Run(() => main.PreviewAssets.Receive(peer, reply));
                return Task.CompletedTask;
            });
            Require(main.PreviewTelemetry.Receive(peer, JsonSerializer.SerializeToUtf8Bytes(new { type = "hello", version = 1, engine = engine.Engine, role = "editor",
                capabilities = new[] { "assets", "assetImport" }, projectFolder = project.Replace('\\', '/') })), "Hello is taken.");
            main.RefreshPreviewConnections();

            var graph = main.ActiveGraphProvider.Graph;
            var node = graph.CreateNode(new("ProceduralTexture"));
            graph.ApplyProceduralRecipe(node, WritePicturesTests.Moving());
            var effect = graph.CreateSnapshot();
            var source = WritePicturesWindow.Source(graph, node.Id)!;
            var folder = graph.PictureFolder(source, main.PreviewAssets.ProjectPicturesFolder);
            Require(folder == Path.GetFullPath(Path.Combine(project, engine.Folder)), $"{engine.Engine}: the first folder is in its project: {folder}");

            var settings = new PictureSequenceSettings { Name = "Written", Width = 64, Height = 64, Frames = 4, Seconds = 1 };
            Task<PictureWriteResult> Write(string to, PictureSequenceSettings with) => PictureWriting.WriteAsync(effect, new(node.Id, with, to, true), main.PreviewAssets);
            var result = await Write(folder!, settings);
            Require(result.Imported == new ImportedPicture(peer, engine.Engine, engine.Asset) && result.ImportError is null && asked is [var file] &&
                Path.GetFullPath(file) == result.Pictures.Files.Single(), $"{engine.Engine} imports the sheet: {result.ImportError}");
            var editor = main.SpriteEditorPane!.Editor;
            Require(main.OpenPicturesInSpriteEditor(result.Pictures.DescriptionFile) is not null && editor.Catalog.SelectedAsset?.Path == engine.Asset && editor.CanApply,
                $"{engine.Engine}: the sprite editor takes the imported texture: {editor.Catalog.SelectedAsset?.Path} {editor.Status}");
            graph.DeleteNodes([graph.GetNode(node.Id)]); // the sprite alone
            editor.Apply(false);
            var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph.CreateSnapshot()));
            Require(System.Text.Encoding.UTF8.GetString(package).Contains(engine.Asset, StringComparison.Ordinal), $"{engine.Engine}: the package names the texture.");
            await File.WriteAllBytesAsync(Path.Combine(root, $"WrittenPicture.{engine.Engine.ToLowerInvariant()}.lfxp"), package);

            // Single files are for other programs, and a folder outside of the project is the user's own choice.
            asked.Clear();
            Require((await Write(folder!, settings with { Name = "Single", Output = PictureOutput.Files })) is { Imported: null, ImportError: null } &&
                (await Write(Path.Combine(root, "elsewhere"), settings)) is { Imported: null, ImportError: null } && asked.Count == 0, "Nothing else is imported.");
            refusal = "The name is taken.";
            Require((await Write(folder!, settings)) is { Imported: null, ImportError: "The name is taken." } && main.PreviewAssets.Imported(result.Pictures.Files[0]) is null,
                "A refusal is told, and the pictures are written.");
        }
        finally { main.DisposeStorageFiles(); }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
