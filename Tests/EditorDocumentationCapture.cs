using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Crash;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Windows;

/// <summary>
/// Editor screenshots for the documentation site (docs/site/images/editor): the main window with a new
/// document and with the Fireworks sample, the docked tools, the work panes, startup and every Settings
/// page, in English and Japanese, LiberaDark. Run with an isolated LIBERAFX_DATA_ROOT; nothing else is read.
/// </summary>
internal static class EditorDocumentationCapture
{
    public static void Capture(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute, new documentation capture directory.");
        Directory.CreateDirectory(directory);
        // The repository's samples, not the copy in the build output, which may be older.
        var sample = Path.Combine(FindRepository(), "Assets", "Samples",
            (Environment.GetEnvironmentVariable("LFX_DOC_SAMPLE") ?? "CpuFountain") + ".lfxproj");
        var text = LocalizationService.Shared;
        var originalLanguage = text.SelectedLanguage;
        var originalNodeLanguage = text.SelectedNodeLanguage;
        var main = new MainViewModel();
        using var crashDrafts = new CrashDraftStore();
        main.SelectedColorScheme = "LiberaDark";
        var window = new MainWindow { Width = 1440, Height = 900, DataContext = main };
        window.Show();
        var blank = main.ActiveDocument ?? throw new InvalidOperationException("The editor started without a document.");
        string language = "en";
        try
        {
            // Main window shots first, before any work pane joins the bottom dock.
            Wait(main.OpenLocalProjectAsync(sample));
            var fireworks = main.ActiveDocument!;
            foreach (var id in Languages()) CaptureMain(fireworks);
            foreach (var id in Languages()) CapturePanes();
        }
        finally
        {
            foreach (var floating in main.Layout.Windows?.ToArray() ?? [])
                floating.Host?.Exit();
            window.Close();
            main.DisposeStorageFiles();
            text.SelectedNodeLanguage = originalNodeLanguage;
            text.SelectedLanguage = originalLanguage;
        }

        IEnumerable<string> Languages()
        {
            foreach (var id in new[] { "en", "ja" })
            {
                language = id;
                text.SelectedLanguage = text.Languages.Single(item => item.Id == id);
                text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == id);
                yield return id;
            }
        }

        void CaptureMain(GraphDocumentViewModel fireworks)
        {
            var factory = (DockFactory)main.Layout.Factory!;
            // A new document: the root cards (World Field, Effect Graph, Local Field, World Topology).
            main.ActivateDocument(blank);
            main.ShowDockPanel("Timeline");
            main.ShowDockPanel("Properties");
            Settle(window);
            Save(window, "new-document");

            // The Fireworks sample's Effect Graph with Launch selected: the whole window, then the graph alone.
            main.ActivateDocument(fireworks);
            var graph = main.RequireGraph();
            graph.NavigateToGraph(0);
            Settle(window);
            if (!graph.EnterLayer(GraphLayer.Effect))
                throw new InvalidOperationException("Fireworks has no Effect Graph.");
            var launch = graph.Nodes.FirstOrDefault(node => node.Name == "Launch") ?? graph.Nodes.FirstOrDefault(node => node.Definition.Kind.ToString().Contains("Particle")) ?? graph.Nodes.First();
            graph.SelectNode(launch);
            Settle(window);
            window.GetVisualDescendants().OfType<GraphEditorView>().First(view => view.IsEffectivelyVisible).FrameAll();
            Save(window, "workspace");
            Save(window.GetVisualDescendants().OfType<GraphEditorView>().First(view => view.IsEffectivelyVisible), "workspace-graph");

            foreach (var (id, name) in new[] { ("Properties", "inspector"), ("Outliner", "outliner"), ("NodeList", "node-list"),
                         ("History", "history"), ("EngineConnection", "engine-connection"), ("Timeline", "timeline"),
                         ("Curves", "f-curve") })
                SaveTool(factory, id, name);
            main.ShowDockPanel("Properties");
        }

        void CapturePanes()
        {
            var factory = (DockFactory)main.Layout.Factory!;
            foreach (var (id, name) in new[] { ("Content", "content"), ("Log", "log"), ("Chat", "chat"),
                         ("PreviewProfiler", "profiler"), ("PreviewConnections", "preview-connections"),
                         ("LiveGame", "live-game"), ("RevisionHistory", "revision-history"), ("Problems", "problems"),
                         ("LocalProjects", "local-projects") })
                SaveTool(factory, id, name);

            // A query keeps file paths of the open documents out of the results.
            Dialog(new AnythingSearchWindow(main), "search",
                dialog => dialog.GetVisualDescendants().OfType<TextBox>().First().Text = "Emission");
            Dialog(new CrashReportsWindow(crashDrafts, () => []), "crash-reports");
            Dialog(new StartupSetupWindow(main, new StartupSetupState(), crashDrafts), "startup");
            var settings = new SettingsWindow { DataContext = main };
            settings.Show();
            try
            {
                var tabs = settings.FindControl<TabControl>("SettingsTabs")!;
                string[] names = ["appearance", "fonts", "shortcuts", "undo-history", "servers", "projects", "render-targets", "inspectors", "extensions"];
                var pages = tabs.Items.OfType<TabItem>().Where(item => item.IsEnabled).ToArray();
                if (pages.Length != names.Length)
                    throw new InvalidOperationException($"Settings has {pages.Length} pages; the capture names {names.Length}.");
                for (var index = 0; index < pages.Length; index++)
                {
                    tabs.SelectedItem = pages[index];
                    Save(settings, "settings-" + names[index]);
                }
            }
            finally { settings.Close(); }
        }

        void SaveTool(DockFactory factory, string id, string name)
        {
            if (!main.ShowDockPanel(id)) throw new InvalidOperationException($"Missing tool: {id}");
            var tool = factory.Tools.Single(item => item.Id == id);
            var host = factory.FindRoot(tool)?.Window?.Host as Window ?? window;
            // Layout only: Save settles the window before the shot.
            Pump(host);
            // The outermost visible control showing this tool (tab strip and content).
            var view = host.GetVisualDescendants().OfType<Control>()
                .Where(control => ReferenceEquals(control.DataContext, tool) && control.IsEffectivelyVisible &&
                    control.GetVisualParent() is Control parent && !ReferenceEquals(parent.DataContext, tool))
                .OrderByDescending(control => control.Bounds.Width * control.Bounds.Height).FirstOrDefault();
            if (view is null) throw new InvalidOperationException($"The {id} tool has no visible view.");
            Save(view, name);
        }

        void Dialog(Window dialog, string name, Action<Window>? prepare = null)
        {
            dialog.Show();
            Pump(dialog);
            prepare?.Invoke(dialog);
            try { Save(dialog, name); }
            finally { dialog.Close(); }
        }

        // Renders the whole window, then crops to the control, so text keeps its window background.
        void Save(Control control, string name)
        {
            var top = control as Window ?? TopLevel.GetTopLevel(control) as Window ?? window;
            Settle(top);
            var full = new PixelSize((int)Math.Ceiling(top.Bounds.Width), (int)Math.Ceiling(top.Bounds.Height));
            using var bitmap = new RenderTargetBitmap(full);
            bitmap.Render(top);
            var origin = control.TranslatePoint(default, top) ?? default;
            var rect = new PixelRect((int)Math.Floor(origin.X), (int)Math.Floor(origin.Y),
                (int)Math.Ceiling(control.Bounds.Width), (int)Math.Ceiling(control.Bounds.Height)).Intersect(new PixelRect(full));
            if (rect.Width <= 0 || rect.Height <= 0) throw new InvalidOperationException($"{name} has no visible area.");
            var path = Path.Combine(directory, $"{name}-{language}.png");
            if (rect.Size == full)
            {
                bitmap.Save(path, PngBitmapEncoderOptions.Default);
                return;
            }
            using var cropped = new WriteableBitmap(rect.Size, new Vector(96, 96), PixelFormat.Bgra8888, AlphaFormat.Premul);
            using (var target = cropped.Lock())
                bitmap.CopyPixels(rect, target.Address, target.RowBytes * rect.Height, target.RowBytes);
            cropped.Save(path, PngBitmapEncoderOptions.Default);
        }
    }

    // Lets transitions (root cards fade in) finish before a shot. Save calls it once per shot; the steps before a
    // Save only pump layout, so a shot waits once, not twice.
    private static void Settle(Window window)
    {
        var until = DateTime.UtcNow + TimeSpan.FromMilliseconds(700);
        while (DateTime.UtcNow < until)
        {
            Pump(window);
            Thread.Sleep(30);
        }
        Pump(window);
    }

    private static void Pump(Window window)
    {
        for (var pass = 0; pass < 3; pass++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }

    private static void Wait(Task task)
    {
        if (!task.IsCompleted)
        {
            var frame = new DispatcherFrame();
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(60));
            using var registration = timeout.Token.Register(() => Dispatcher.UIThread.Post(() => frame.Continue = false));
            _ = task.ContinueWith(_ => Dispatcher.UIThread.Post(() => frame.Continue = false), TaskScheduler.Default);
            Dispatcher.UIThread.PushFrame(frame);
        }
        if (!task.IsCompleted) throw new TimeoutException("Opening the documentation sample timed out.");
        task.GetAwaiter().GetResult();
    }

    private static string FindRepository()
    {
        foreach (var start in new[] { Environment.CurrentDirectory, AppContext.BaseDirectory })
            for (var directory = new DirectoryInfo(start); directory is not null; directory = directory.Parent)
                if (File.Exists(Path.Combine(directory.FullName, "LiberaFx.slnx"))) return directory.FullName;
        throw new DirectoryNotFoundException("Run the documentation capture from inside the repository.");
    }
}
