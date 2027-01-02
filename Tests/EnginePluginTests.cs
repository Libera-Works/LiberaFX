using System.IO.Compression;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Services.EnginePlugins;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Windows;

/// <summary>
/// #365: the plugin goes into made-up projects of the three engines; no engine runs, and the release page is answered in this process.
/// What matters most: nothing of the user is replaced without the question, and what the window shows is what is written.
/// </summary>
internal static class EnginePluginTests
{
    private static readonly PluginEngine[] Engines = [PluginEngine.Unreal, PluginEngine.Unity, PluginEngine.Godot];
    private static string _root = "";

    public static void Run(string? captures)
    {
        _root = Path.Combine(AppDataDirectory.Root, "engine-plugins-test");
        var (handler, programs) = (PluginDownload.Handler, EngineProject.Programs);
        try
        {
            EngineProject.Programs = () => [];
            Projects();
            foreach (var engine in Engines) Updates(engine);
            ByHand();
            OtherInstaller();
            Interrupted();
            Files();
            Links();
            Checkout();
            OpenProjects();
            // The whole way in each language, so that no text is too long for its place.
            var language = LocalizationService.Shared.SelectedLanguage;
            foreach (var id in new[] { "en", "ja" })
            {
                LocalizationService.Shared.SelectedLanguage = LocalizationService.Shared.Languages.Single(item => item.Id == id);
                Window(captures);
            }
            LocalizationService.Shared.SelectedLanguage = language;
            Console.WriteLine("Engine plugins: passed for made-up projects of the three engines.");
        }
        finally { (PluginDownload.Handler, EngineProject.Programs) = (handler, programs); }
    }

    private static void Projects()
    {
        Require(Project(PluginEngine.Unreal) is { Engine: PluginEngine.Unreal, Name: "Game", EngineVersion: "5.9" } unreal && unreal.Target.EndsWith(Path.Combine("Plugins", "LiberaRuntimeForUnreal")), "An Unreal project");
        Require(Project(PluginEngine.Unity) is { Engine: PluginEngine.Unity, EngineVersion: "6000.3.30f1" } unity && unity.Target.EndsWith(Path.Combine("Packages", "works.libera.liberafx")), "A Unity project");
        Require(Project(PluginEngine.Godot) is { Engine: PluginEngine.Godot, Name: "My Game", EngineVersion: "4.8" } godot && godot.Target.EndsWith(Path.Combine("addons", "liberafx")), "A Godot project");
        Refused("NoProject", () => EngineProject.In(Directory.CreateDirectory(Path.Combine(_root, "empty")).FullName));
        Refused("NoFolder", () => EngineProject.In(Path.Combine(_root, "not there")));
        var two = Project(PluginEngine.Unreal);
        Write(two.Folder, "Other.uproject", "{}");
        Refused("NoProject", () => EngineProject.In(two.Folder));
        var source = Project(PluginEngine.Unreal);
        Write(source.Folder, "Game.uproject", """{"EngineAssociation": "{0F0A-11}"}""");
        Require(EngineProject.In(source.Folder).EngineVersion == "", "An engine that was built from source has no version");
        Write(source.Folder, "Game.uproject", "{");
        Refused("ProjectFile", () => EngineProject.In(source.Folder));
    }

    /// <summary>First installation, the same again, an update, and an update over files that the user changed.</summary>
    private static void Updates(PluginEngine engine)
    {
        var project = Project(engine);
        Write(project.Folder, "mine.txt", "mine");
        using var one = Zip(engine, "1.0", ("a.txt", "a1"), ("sub/b.txt", "b1"), ("sub/old/c.txt", "c1"), ("d.txt", "d1"));
        var plan = PluginInstall.Plan(project, one);
        Require(!plan.Installed && plan.New.SequenceEqual(["VERSION.json", "a.txt", "d.txt", "sub/b.txt", "sub/old/c.txt"]) && !Directory.Exists(project.Target), $"{engine}: the plan lists the files and writes nothing");
        Require(PluginInstall.Install(project, one, plan, false) is null, $"{engine}: a first installation replaces nothing");
        plan = PluginInstall.Plan(project, one);
        Require(plan.IsUpToDate && plan.Version == "1.0" && Read(project, "sub/old/c.txt") == "c1", $"{engine}: the same again is nothing to do");
        Require(Directory.GetFileSystemEntries(project.Folder, ".libera*").Length == 0 && File.ReadAllText(Path.Combine(project.Folder, "mine.txt")) == "mine", $"{engine}: nothing is left beside the plugin");

        Write(project.Target, "sub/mine.txt", "made by the user");
        Write(project.Target, "a.txt.meta", "made by the engine");
        using var two = Zip(engine, "2.0", ("a.txt", "a2"), ("sub/b.txt", "b2"), ("d.txt", "d1"), ("e.txt", "e2"));
        plan = PluginInstall.Plan(project, two);
        Require(plan.New.SequenceEqual(["e.txt"]) && plan.Replaced.SequenceEqual(["VERSION.json", "a.txt", "sub/b.txt"]) && plan.Removed.SequenceEqual(["sub/old/c.txt"]) && plan.Yours.Count == 0,
            $"{engine}: an update lists what is new, replaced and removed");
        Write(project.Target, "a.txt", "changed by the user");
        Refused("Changed", () => PluginInstall.Install(project, two, plan, true));
        Require(Read(project, "sub/b.txt") == "b1" && Read(project, "a.txt") == "changed by the user" && !Exists(project, "e.txt"), $"{engine}: a change after the plan stops it before the first file");
        Write(project.Target, "sub/old/c.txt", "changed too");
        Require(PluginInstall.Look(project).Yours.SequenceEqual(["a.txt", "sub/old/c.txt"]), $"{engine}: the changed files are known before the new plugin is there");
        plan = PluginInstall.Plan(project, two);
        Require(plan.Yours.SequenceEqual(["a.txt", "sub/old/c.txt"]), $"{engine}: the changed files are the user's: {string.Join(", ", plan.Yours)}");
        Refused("HasYours", () => PluginInstall.Install(project, two, plan, false));
        Require(Read(project, "sub/b.txt") == "b1", $"{engine}: without the consent nothing is written");
        var backup = PluginInstall.Install(project, two, plan, true)!;
        Require(Path.GetDirectoryName(backup) == project.Folder && File.ReadAllText(Path.Combine(backup, "a.txt")) == "changed by the user" && File.ReadAllText(Path.Combine(backup, "sub/old/c.txt")) == "changed too" &&
            Directory.GetFiles(backup, "*", SearchOption.AllDirectories).Length == 2, $"{engine}: what the user changed is kept");
        Require(Read(project, "a.txt") == "a2" && Read(project, "e.txt") == "e2" && !Directory.Exists(Path.Combine(project.Target, "sub/old")) && Read(project, "sub/mine.txt") == "made by the user" && Read(project, "a.txt.meta") == "made by the engine",
            $"{engine}: the update is complete, and files that no installation wrote stay");
        Require(PluginInstall.Plan(project, two).IsUpToDate, $"{engine}: up to date after the update");
    }

    /// <summary>A plugin that was copied by hand has no list of its files, so each one that differs is asked for.</summary>
    private static void ByHand()
    {
        foreach (var (engine, made) in new[] { (PluginEngine.Unreal, "Intermediate/x.obj"), (PluginEngine.Unity, "a.txt.meta"), (PluginEngine.Godot, "a.gd.uid") })
        {
            var project = Project(engine);
            foreach (var (name, text) in new[] { ("same.txt", "s"), ("a.txt", "old"), ("gone.txt", "old"), (made, "engine") }) Write(project.Target, name, text);
            using var files = Zip(engine, "2.0", ("same.txt", "s"), ("a.txt", "a2"));
            var plan = PluginInstall.Plan(project, files);
            Require(plan is { Installed: true, Version: "", Replaced.Count: 0, Removed.Count: 0 } && plan.Yours.SequenceEqual(["a.txt", "gone.txt"]), $"{engine}: by hand: {string.Join(", ", plan.Yours)}");
            var backup = PluginInstall.Install(project, files, plan, true)!;
            Require(File.Exists(Path.Combine(backup, "gone.txt")) && !Exists(project, "gone.txt") && Read(project, "a.txt") == "a2" && Read(project, made) == "engine", $"{engine}: the old version is gone from the plugin, and kept");
            Write(project.Target, PluginFiles.Manifest, "{ half");
            Write(project.Target, "a.txt", "x");
            Require(PluginInstall.Plan(project, files).Yours.SequenceEqual(["a.txt"]), $"{engine}: a broken list is no permission");
        }
    }

    /// <summary>The list that Install-LiberaRuntimeForUnreal.py writes on Windows.</summary>
    private static void OtherInstaller()
    {
        var project = Project(PluginEngine.Unreal);
        Write(project.Target, "Source/a.cpp", "1");
        Write(project.Target, "b.txt", "1");
        string Hash(string text) => Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(text)));
        var path = Path.Combine("Source", "a.cpp").Replace("\\", "\\\\");
        Write(project.Target, PluginFiles.Manifest, $$"""{"Version": 1, "Plugin": "LiberaRuntimeForUnreal", "Files": [{"Path": "{{path}}", "Hash": "{{Hash("1")}}"}, {"Path": "b.txt", "Hash": "{{Hash("1")}}"}]}""");
        using var files = Zip(PluginEngine.Unreal, "2.0", ("Source/a.cpp", "2"));
        var plan = PluginInstall.Plan(project, files);
        Require(plan.Replaced.SequenceEqual(["Source/a.cpp"]) && plan.Removed.SequenceEqual(["b.txt"]) && plan.Yours.Count == 0, "Its files are updated without a question");
        PluginInstall.Install(project, files, plan, false);
        using var list = JsonDocument.Parse(File.ReadAllText(Path.Combine(project.Target, PluginFiles.Manifest)));
        Require(list.RootElement.GetProperty("Version").GetInt32() == 1 && list.RootElement.GetProperty("Plugin").GetString() == "LiberaRuntimeForUnreal" &&
            list.RootElement.GetProperty("Files").EnumerateArray().Any(file => file.GetProperty("Path").GetString() == Path.Combine("Source", "a.cpp") && file.GetProperty("Hash").GetString() == Hash("2")), "It can read the new list");
    }

    /// <summary>A file that cannot be replaced stops it; after that it goes on where it was.</summary>
    private static void Interrupted()
    {
        if (!OperatingSystem.IsWindows()) return; // elsewhere a file that is open can be replaced
        var project = Project(PluginEngine.Unity);
        using var one = Zip(PluginEngine.Unity, "1.0", ("a.txt", "a1"), ("b.dll", "b1"), ("c.txt", "c1"));
        PluginInstall.Install(project, one, PluginInstall.Plan(project, one), false);
        using var two = Zip(PluginEngine.Unity, "2.0", ("a.txt", "a2"), ("b.dll", "b2"), ("c.txt", "c2"));
        using (new FileStream(Path.Combine(project.Target, "b.dll"), FileMode.Open, FileAccess.Read, FileShare.Read))
        {
            try { PluginInstall.Install(project, two, PluginInstall.Plan(project, two), false); Require(false, "A library in use cannot be replaced"); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
        }
        Require(Directory.GetFileSystemEntries(project.Folder, ".libera*").Length == 0, "What was unpacked is gone");
        var rest = PluginInstall.Plan(project, two);
        Require(rest.Yours.Count == 0 && rest.Replaced.Contains("b.dll"), "Half an update counts nobody's file as the user's: " + string.Join(", ", rest.Yours));
        PluginInstall.Install(project, two, rest, false);
        Require(PluginInstall.Plan(project, two).IsUpToDate && Read(project, "c.txt") == "c2", "The second time completes it");
    }

    /// <summary>Downloads that are not the plugin for this project.</summary>
    private static void Files()
    {
        Refused("BadPath", () => Zip(PluginEngine.Unity, "1", ("../out.txt", "x")));
        Refused("BadPath", () => Zip(PluginEngine.Unity, "1", ("C:/out.txt", "x")));
        Refused("BadPath", () => Zip(PluginEngine.Unity, "1", (@"sub\..\..\out.txt", "x")));
        Refused("NoPlugin", () => Zip(PluginEngine.Unity, "1", ("a.txt", "x"), ("a.txt", "y")));
        Refused("NoPlugin", () => PluginFiles.FromZip(new MemoryStream([1, 2, 3]), "x.zip", Project(PluginEngine.Unity)));
        Refused("NoPlugin", () => PluginFiles.FromZip(new MemoryStream(ZipBytes(PluginEngine.Unity, "1", "", ("a.txt", "x"))), "x.zip", Project(PluginEngine.Godot)));
        Refused("OtherEngineVersion", () => PluginFiles.FromZip(new MemoryStream(ZipBytes(PluginEngine.Unreal, "1", "5.8", ("a.txt", "x"))), "x.zip", Project(PluginEngine.Unreal)));
        using var right = PluginFiles.FromZip(new MemoryStream(ZipBytes(PluginEngine.Unreal, "1", "5.9", ("a.txt", "x"))), "x.zip", Project(PluginEngine.Unreal));
        Require(right.EngineVersion == "5.9" && right.Hashes.Count == 2, "Only the folder of the plugin is used, without the list of an installer");
    }

    private static void Links()
    {
        var checkout = MakeCheckout();
        var source = Path.Combine(checkout, "Plugins", "Unreal", "LiberaRuntimeForUnreal");
        var project = Project(PluginEngine.Unreal);
        Require(PluginInstall.LinkTo(project, checkout) is null && Exists(project, "LiberaRuntimeForUnreal.uplugin"), "The plugin folder shows the sources");
        Require(PluginInstall.Look(project).Link is { } link && PluginInstall.IsLinkTo(link, checkout, project), "The link is seen as one");
        Require(File.ReadAllText(Path.Combine(source, ".libera-core-source-path")) == Path.Combine(checkout, "Core"), "The build finds Core");
        Require(PluginInstall.LinkTo(project, checkout) is null, "Once more is nothing to do");
        using var files = Zip(PluginEngine.Unreal, "1.0", ("a.txt", "x"));
        var before = Directory.GetFiles(source).Length;
        Refused("IsLink", () => PluginInstall.Install(project, files, PluginInstall.Plan(project, files), true));
        var other = MakeCheckout();
        Refused("IsLink", () => PluginInstall.LinkTo(project, other));
        Require(Directory.GetFiles(source).Length == before, "Nothing is written through a link");

        var copied = Project(PluginEngine.Unreal);
        Write(copied.Target, "mine.txt", "mine");
        var backup = PluginInstall.LinkTo(copied, checkout)!;
        Require(File.ReadAllText(Path.Combine(backup, "mine.txt")) == "mine" && Exists(copied, "LiberaRuntimeForUnreal.uplugin"), "The copy that was there is kept");

        var unity = Project(PluginEngine.Unity);
        FolderLink.Create(Path.GetDirectoryName(unity.Target)!, Directory.CreateDirectory(Path.Combine(_root, "elsewhere")).FullName);
        using var package = Zip(PluginEngine.Unity, "1.0", ("a.txt", "x"));
        Refused("IsLink", () => PluginInstall.Plan(unity, package));
        foreach (var made in new[] { project.Target, copied.Target, Path.GetDirectoryName(unity.Target)! }) Directory.Delete(made); // only the link goes
        Require(Directory.GetFiles(source).Length == before, "The sources are still there");
    }

    /// <summary>Unity and Godot from the sources: the list of a release, and the libraries that were built for this computer.</summary>
    private static void Checkout()
    {
        var checkout = MakeCheckout();
        Require(PluginFiles.CheckoutOf(Path.Combine(checkout, "Editor", "bin", "Release")) == checkout && PluginFiles.CheckoutOf(_root) is null, "The sources are found above the program");
        Refused("BuildFirst", () => PluginFiles.FromCheckout(checkout, PluginEngine.Unity, _root));
        Refused("BuildFirst", () => PluginFiles.FromCheckout(checkout, PluginEngine.Godot, _root));
        // The real list, with a made-up library for each that it names.
        var real = GodotPackagePreviewTests.FindRepositoryRoot();
        var program = Directory.CreateDirectory(Path.Combine(_root, "program")).FullName;
        foreach (var name in new[] { "liberafx_native", "liberafx_live_preview", "liberafx_godot", "liberafx_godot.release" })
            File.WriteAllText(Path.Combine(program, OperatingSystem.IsWindows() ? name + ".dll" : "lib" + name + (OperatingSystem.IsMacOS() ? ".dylib" : ".so")), name);
        foreach (var engine in new[] { PluginEngine.Unity, PluginEngine.Godot })
        {
            using var files = PluginFiles.FromCheckout(real, engine, program);
            var names = files.Hashes.Keys.ToArray(); // reads every file: each of the list is there
            string[] wanted = engine == PluginEngine.Godot ? ["plugin.cfg", "liberafx.gdextension", "LICENSE"] : ["package.json", "Runtime/LiberaFx.Unity.asmdef", "LICENSE"];
            Require(wanted.All(names.Contains) && names.Count(name => name.Contains("liberafx_native") || name.Contains("liberafx_live_preview.") || name.StartsWith("bin/", StringComparison.Ordinal)) >= 2, $"{engine}: the plugin of the sources: {names.Length} files");
            Require(!names.Any(name => name.StartsWith("Tests/", StringComparison.Ordinal) || name.StartsWith("Editor/Tests/", StringComparison.Ordinal) || name.StartsWith("src/", StringComparison.Ordinal)), $"{engine}: without tests and C++ sources");
            var project = Project(engine);
            PluginInstall.Install(project, files, PluginInstall.Plan(project, files), false);
            Require(PluginInstall.Plan(project, files).IsUpToDate, $"{engine}: installed from the sources");
        }
    }

    private static void OpenProjects()
    {
        var godot = Project(PluginEngine.Godot);
        using var files = Zip(PluginEngine.Godot, "1", ("a.txt", "x"));
        EngineProject.Programs = () => [("notepad", "My Game"), ("Godot_v4.8", "Other - Godot Engine")];
        Require(!godot.IsOpen(), "Another project, and another program");
        EngineProject.Programs = () => [("Godot_v4.8", "main.tscn - My Game - Godot Engine")];
        Refused("IsOpen", () => PluginInstall.Install(godot, files, PluginInstall.Plan(godot, files), false));
        EngineProject.Programs = () => [];
        if (!OperatingSystem.IsWindows()) return;
        foreach (var (engine, file) in new[] { (PluginEngine.Unity, "Temp/UnityLockfile"), (PluginEngine.Unreal, "Saved/Logs/Game.log") })
        {
            var project = Project(engine);
            Write(project.Folder, file, "");
            Require(!project.IsOpen(), $"{engine}: a file that an engine left is no open project");
            using var held = new FileStream(Path.Combine(project.Folder, file), FileMode.Open, FileAccess.Write, FileShare.Read);
            Require(project.IsOpen(), $"{engine}: the file is held");
            if (engine == PluginEngine.Unreal) Refused("IsOpen", () => PluginInstall.LinkTo(project, MakeCheckout()));
            Require(!Path.Exists(project.Target), $"{engine}: nothing was written");
        }
    }

    private static void Window(string? captures)
    {
        var text = LocalizationService.Shared;
        var requests = new List<string>();
        var zip = ZipBytes(PluginEngine.Unreal, "2.0", "5.9", ("a.txt", "a2"), ("Binaries/Win64/x.dll", "x2"));
        var digest = "sha256:" + Convert.ToHexStringLower(SHA256.HashData(zip));
        const string from = "https://github.com/Libera-Works/LiberaFX/releases/download/v2.0/";
        string Asset(string name, string hash) => $$"""{"name": "{{name}}", "size": {{zip.Length}}, "digest": "{{hash}}", "browser_download_url": "{{from}}{{name}}"}""";
        HttpResponseMessage Answer(HttpRequestMessage request, string hash)
        {
            requests.Add($"{request.RequestUri} {request.Headers}".Trim());
            var address = request.RequestUri!.AbsoluteUri;
            if (address == "https://api.github.com/repos/Libera-Works/LiberaFX/releases/tags/v2.0")
                return new(HttpStatusCode.OK) { Content = new StringContent($$"""{"assets": [{{Asset("LiberaForUnreal-2.0.zip", hash)}}, {{Asset("LiberaForUnreal-2.0-UE5.9-win64.zip", hash)}}]}""") };
            return address.StartsWith(from, StringComparison.Ordinal) ? new(HttpStatusCode.OK) { Content = new ByteArrayContent(zip) } : new(HttpStatusCode.NotFound);
        }
        var project = Project(PluginEngine.Unreal);
        using (var old = Zip(PluginEngine.Unreal, "1.0", ("a.txt", "a1"), ("b.txt", "b1"))) PluginInstall.Install(project, old, PluginInstall.Plan(project, old), false);
        Write(project.Target, "a.txt", "changed by the user");

        var window = new InstallPluginWindow(null, _root, "2.0");
        window.Show();
        try
        {
            T Named<T>(string name) where T : Control => window.GetVisualDescendants().OfType<T>().Single(item => item.Name == name);
            string Said(string name) => Named<TextBlock>(name).Text ?? "";
            string[] Changes() => [.. Named<ListBox>("PluginChanges").ItemsSource!.Cast<string>()];
            var install = Named<Button>("PluginInstall");
            void Wait(Task task) { WaitFor(() => task.IsCompleted); task.GetAwaiter().GetResult(); Dispatcher.UIThread.RunJobs(); }
            void Press(string name) { Named<Button>(name).RaiseEvent(new RoutedEventArgs(Button.ClickEvent)); WaitFor(() => Named<Button>("PluginChoose").IsEnabled); Dispatcher.UIThread.RunJobs(); }
            void Save(string name)
            {
                if (captures is null) return;
                Directory.CreateDirectory(captures);
                window.UpdateLayout();
                Dispatcher.UIThread.RunJobs();
                using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
                bitmap.Render(window);
                bitmap.Save(Path.Combine(captures, $"install-plugin-{name}-{text.SelectedLanguage.Id}.png"), PngBitmapEncoderOptions.Default);
            }

            Require(!install.IsEnabled, "Without a project there is nothing to press");
            Wait(window.OpenAsync(Path.Combine(_root, "empty")));
            Require(Said("PluginMessage").Contains("empty") && !install.IsEnabled, "A folder without a project: " + Said("PluginMessage"));
            Wait(window.OpenAsync(project.Folder));
            Require(Said("PluginEngine") == "Unreal 5.9" && Said("PluginPlace") == project.Target && Said("PluginThere") == "1.0" && Said("PluginSummary") == text.Get("EnginePlugin.YouChanged", 1), "What is there: " + Said("PluginSummary"));
            Require(requests.Count == 0 && Equals(install.Content, text.Get("EnginePlugin.Download")) && install.IsEnabled, "Nothing is asked for before the click");

            PluginDownload.Handler = () => new Server(_ => new(HttpStatusCode.NotFound));
            Press("PluginInstall");
            Require(Said("PluginMessage").Contains("404"), "No such release: " + Said("PluginMessage"));
            PluginDownload.Handler = () => new Server(request => Answer(request, "sha256:00"));
            Press("PluginInstall");
            Require(Said("PluginMessage").Contains("LiberaForUnreal-2.0") && Equals(install.Content, text.Get("EnginePlugin.Download")), "Another file than the published one: " + Said("PluginMessage"));
            requests.Clear();
            PluginDownload.Handler = () => new Server(request => Answer(request, digest));
            Press("PluginInstall");
            var name = OperatingSystem.IsWindows() ? "LiberaForUnreal-2.0-UE5.9-win64.zip" : "LiberaForUnreal-2.0.zip";
            Require(requests.Count == 2 && requests[1].StartsWith(from + name, StringComparison.Ordinal) && requests.All(request => request.EndsWith("User-Agent: LiberaFx/1.0", StringComparison.Ordinal)), "The file for this Unreal, and the request says nothing else: " + string.Join(" | ", requests));
            Require(Read(project, "a.txt") == "changed by the user" && Changes().SequenceEqual([text.Get("EnginePlugin.Yours", "a.txt"), "~ VERSION.json", "− b.txt", "+ Binaries/Win64/x.dll"]), "It shows what it will write: " + string.Join(" | ", Changes()));
            Require(!install.IsEnabled && Equals(install.Content, text.Get("EnginePlugin.Update")), "The changed file needs a consent");
            Save("update");
            Named<CheckBox>("PluginReplaceYours").IsChecked = true;
            Require(install.IsEnabled, "With the consent it can go on");
            Press("PluginInstall");
            Require(Read(project, "a.txt") == "a2" && Read(project, "Binaries/Win64/x.dll") == "x2" && !Exists(project, "b.txt"), "Updated: " + Said("PluginMessage"));
            Require(Said("PluginMessage").StartsWith(text.Get("EnginePlugin.Done.Unreal"), StringComparison.Ordinal) && Said("PluginMessage").Contains(".libera-plugin-backup-") && !install.IsEnabled &&
                Said("PluginThere") == "2.0" && RecentEngineProjects.Load() is [var recent, ..] && recent == project.Folder, "What to do next: " + Said("PluginMessage"));
            Save("done");

            var unity = Project(PluginEngine.Unity);
            var file = Path.Combine(_root, "brought.zip");
            File.WriteAllBytes(file, ZipBytes(PluginEngine.Unity, "3.0", "", ("package.json", "{}")));
            Wait(window.OpenAsync(unity.Folder));
            Require(Said("PluginThere") == text.Get("EnginePlugin.Nothing") && Changes().Length == 0, "Another project starts anew");
            Wait(window.UseFileAsync(file));
            Press("PluginInstall");
            Require(Exists(unity, "package.json") && Said("PluginMessage") == text.Get("EnginePlugin.Done.Unity") && File.Exists(file), "A file that the user brought: " + Said("PluginMessage"));
        }
        finally { window.Close(); }
        Require(!Directory.Exists(Path.Combine(AppDataDirectory.Root, "LiberaFx", "engine-plugins")) || Directory.GetFiles(Path.Combine(AppDataDirectory.Root, "LiberaFx", "engine-plugins")).Length == 0, "The download is deleted");
    }

    // --- Made-up projects, downloads and sources -------------------------------------------------------------------------------------------------
    private static EngineProject Project(PluginEngine engine)
    {
        var folder = Path.Combine(_root, $"{engine}-{Guid.NewGuid().ToString("N")[..8]}");
        switch (engine)
        {
            case PluginEngine.Unreal: Write(folder, "Game.uproject", """{"FileVersion": 3, "EngineAssociation": "5.9"}"""); break;
            case PluginEngine.Unity: Write(folder, "ProjectSettings/ProjectVersion.txt", "m_EditorVersion: 6000.3.30f1\nm_EditorVersionWithRevision: 6000.3.30f1 (0)\n"); break;
            default: Write(folder, "project.godot", "config_version=5\n\n[application]\n\nconfig/name=\"My Game\"\nconfig/features=PackedStringArray(\"4.8\", \"Forward Plus\")\n"); break;
        }
        return EngineProject.In(folder);
    }

    private static PluginFiles Zip(PluginEngine engine, string version, params (string Name, string Text)[] files) =>
        PluginFiles.FromZip(new MemoryStream(ZipBytes(engine, version, "", files)), "made.zip", Project(engine));

    // As a release: the sources and a VERSION.json lie beside the folder of the plugin, and the Unreal one has the list of the installer that made it.
    private static byte[] ZipBytes(PluginEngine engine, string version, string engineVersion, params (string Name, string Text)[] files)
    {
        using var made = new MemoryStream();
        using (var zip = new ZipArchive(made, ZipArchiveMode.Create, true))
        {
            void Add(string name, string text) { using var entry = zip.CreateEntry(name).Open(); entry.Write(Encoding.UTF8.GetBytes(text)); }
            var plugin = engine switch { PluginEngine.Unreal => "LiberaRuntimeForUnreal/", PluginEngine.Unity => "works.libera.liberafx/", _ => "liberafx/" };
            Add("VERSION.json", "{}");
            Add("Source/a.txt", "no part of the plugin");
            Add(plugin + PluginFiles.Manifest, "{}");
            Add(plugin + "VERSION.json", $$"""{"engine": "{{engine}}", "buildVersion": "{{version}}"{{(engineVersion.Length > 0 ? $", \"unrealEngineVersion\": \"{engineVersion}\"" : "")}}}""");
            foreach (var (name, text) in files) Add(plugin + name, text);
        }
        return made.ToArray();
    }

    private static string MakeCheckout()
    {
        var folder = Path.Combine(_root, "checkout-" + Guid.NewGuid().ToString("N")[..8]);
        Write(folder, "Plugins/Unreal/LiberaRuntimeForUnreal/LiberaRuntimeForUnreal.uplugin", "{}");
        Write(folder, "Plugins/Unity/package.json", "{}");
        Write(folder, "Plugins/Godot/plugin.cfg", "");
        Write(folder, "Core/CMakeLists.txt", "");
        Directory.CreateDirectory(Path.Combine(folder, "Tools", "Packaging"));
        File.Copy(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tools/Packaging/copy-ready.json"), Path.Combine(folder, "Tools/Packaging/copy-ready.json"));
        return folder;
    }

    private sealed class Server(Func<HttpRequestMessage, HttpResponseMessage> answer) : HttpMessageHandler
    {
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancel) => Task.FromResult(answer(request));
    }

    private static void Write(string folder, string name, string text)
    {
        var path = Path.Combine(folder, name);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, text);
    }

    private static string Read(EngineProject project, string name) => File.ReadAllText(Path.Combine(project.Target, name));
    private static bool Exists(EngineProject project, string name) => File.Exists(Path.Combine(project.Target, name));

    private static void Refused(string key, Action run)
    {
        try { run(); }
        catch (PluginProblem problem) when (problem.Key == key) { Require(!problem.Message.Contains("EnginePlugin."), "The problem has a text: " + problem.Message); return; }
        throw new InvalidOperationException($"This must be refused with {key}.");
    }

    private static void WaitFor(Func<bool> ready)
    {
        var frame = new DispatcherFrame();
        var limit = DateTime.UtcNow.AddSeconds(20);
        DispatcherTimer.Run(() => frame.Continue = !ready() && DateTime.UtcNow < limit, TimeSpan.FromMilliseconds(20));
        Dispatcher.UIThread.PushFrame(frame);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
