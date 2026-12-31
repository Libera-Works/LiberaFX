using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Crash;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Assets;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Assets;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Windows;

/// <summary>
/// Editor screenshots for the documentation site (docs/site/images/editor): the main window with a new
/// document and with the Fireworks sample, the docked tools, the work panes, startup and every Settings
/// page, in English and Japanese, in the default scheme. Run with an isolated LIBERAFX_DATA_ROOT; nothing else is read.
/// </summary>
internal static class EditorDocumentationCapture
{
    public static void Capture(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute, new documentation capture directory.");
        Directory.CreateDirectory(directory);
        // The repository's samples, not the copy in the build output, which may be older.
        var sample = Path.Combine(FindRepository(), "Editor", "Assets", "Samples",
            (Environment.GetEnvironmentVariable("LFX_DOC_SAMPLE") ?? "CpuFountain") + ".lfxproj");
        var text = LocalizationService.Shared;
        var originalLanguage = text.SelectedLanguage;
        var originalNodeLanguage = text.SelectedNodeLanguage;
        // Each language starts with an empty data folder and a new window, so both pictures show the same state.
        var data = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
        try
        {
            foreach (var language in new[] { "en", "ja" })
            {
                Environment.SetEnvironmentVariable("LIBERAFX_DATA_ROOT", Path.Combine(AppDataDirectory.Root, language));
                Directory.CreateDirectory(AppDataDirectory.Root);
                text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == language);
                CaptureLanguage(directory, sample, language);
                Environment.SetEnvironmentVariable("LIBERAFX_DATA_ROOT", data);
            }
        }
        finally
        {
            Environment.SetEnvironmentVariable("LIBERAFX_DATA_ROOT", data);
            text.SelectedNodeLanguage = originalNodeLanguage;
            text.SelectedLanguage = originalLanguage;
        }
    }

    private static void CaptureLanguage(string directory, string sample, string language)
    {
        var main = new MainViewModel();
        using var crashDrafts = new CrashDraftStore();
        main.SelectedColorScheme = ThemeSettingsService.SmokyQuartz;
        // High enough that the Field cards of a new document are whole.
        var window = new MainWindow { Width = 1440, Height = 960, DataContext = main };
        window.Show();
        GraphDocumentViewModel blank;
        try
        {
            // Main window shots first, before any work pane joins the bottom dock.
            Wait(main.OpenLocalProjectAsync(sample));
            var fireworks = main.ActiveDocument!;
            // The empty document of the start gave its place to the sample.
            main.NewDocumentCommand.Execute(null);
            blank = main.ActiveDocument!;
            main.ActivateDocument(fireworks);
            CaptureMain(fireworks);
            CapturePanes();
        }
        finally
        {
            foreach (var floating in main.Layout.Windows?.ToArray() ?? [])
                floating.Host?.Exit();
            window.Close();
            main.DisposeStorageFiles();
        }

        void CaptureMain(GraphDocumentViewModel fireworks)
        {
            var factory = (DockFactory)main.Layout.Factory!;
            // A new document: the root cards (World Field, Effect Graph, Local Field, World Topology).
            main.ActivateDocument(blank);
            main.ShowDockPanel("Timeline");
            main.ShowDockPanel("Properties");
            (window.Width, window.Height) = (1720, 1200); // all cards whole
            Settle(window);
            Save(window, "new-document");
            (window.Width, window.Height) = (1440, 960);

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
                         ("EngineConnection", "engine-connection") })
                SaveTool(factory, id, name);
            Animate(graph);
            SaveTool(factory, "Curves", null);
            var curves = factory.Tools.OfType<LiberaFx.ViewModels.Panels.CurveEditorViewModel>().Single();
            curves.SelectKey(curves.Curve!.Keys[1].Id);
            Pump(window);
            window.GetVisualDescendants().OfType<Button>().Single(button => button.Name == "CurveFrameAllButton")
                .RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
            SaveTool(factory, "Curves", "f-curve");
            graph.SelectNode(graph.Nodes.Single(node => node.SignalKeys is { Count: > 0 }));
            SaveTool(factory, "Timeline", "timeline");
            window.Height = 1500; // the tree with both branches
            SaveTool(factory, "History", "history");
            window.Height = 960;
            while (graph.History.Undo()) { }
            main.ShowDockPanel("Properties");

            // #229: the root cards and the Draw Stack of ReferenceExplosion (several renderers) and the Local Field screen of
            // FieldParentExplosion (Root and a Spawnable Group), in a taller window so the lists are not cut.
            var (width, height) = (window.Width, window.Height);
            window.Width = 1640; // World, Effect and Local side by side
            window.Height = 1300;
            CaptureScreen("ReferenceExplosion", _ => { }, typeof(EffectOverviewView), "root-cards");
            window.Width = 1440;
            window.Height = 1600;
            CaptureScreen("ReferenceExplosion", graph => graph.ShowDrawOrderOverview(), typeof(DrawStackView), "draw-stack");
            CaptureScreen("FieldParentExplosion", graph => graph.ShowLocalFieldOverview(), typeof(LocalFieldView), "local-field");
            // #247 Quality and LOD of FieldParentExplosion (the root's draws and the Debris Spawnable Group): High gets two
            // LODs (20 / 60 m), the first card stops beyond 60 m, and High's card is selected, so the Inspector shows its
            // LODs. The edits are undone afterwards.
            var lodEdits = 0;
            void OpenQualityLod(GraphWorkspaceViewModel graph)
            {
                graph.ShowQualityLodOverview();
                if (graph.SetLodBands(2, [20, 60])) lodEdits++;
                var first = graph.QualityLodRows().First(row => row.Children.Count > 0).Children[0].Node.Id;
                if (graph.SetLodOn(first, 2, 2, false)) lodEdits++;
                graph.SelectNode(null);
                graph.SelectedQualityLodTier = 2;
            }
            CaptureScreen("FieldParentExplosion", OpenQualityLod, typeof(QualityLodView), "quality-lod");
            CaptureScreen("FieldParentExplosion", OpenQualityLod, typeof(NodePropertiesView), "quality-lod-inspector");
            for (var edited = main.RequireGraph(); lodEdits > 0 && edited.History.Undo(); lodEdits--) { }
            // The Shock wave CPU particle of DistortionShockwave: its Target cards (Framebuffer and the Distortion slot).
            CaptureScreen("DistortionShockwave", graph =>
            {
                graph.EnterLayer(GraphLayer.Effect);
                graph.EnterGraph(graph.Nodes.Single(node => node.Name == "Shock wave"));
            }, typeof(GraphEditorView), "render-targets-flow", trim: false);
            // first-fire.md: Spawn and Update of the layer Flames, wired, with the names of the modules (#466).
            (window.Width, window.Height) = (2300, 1300);
            foreach (var stage in new[] { "Spawn", "Update" })
                CaptureScreen("ReferenceFire", graph =>
                {
                    graph.EnterLayer(GraphLayer.Effect);
                    graph.EnterGraph(graph.Nodes.Single(node => node.Name == "Flames"));
                    graph.EnterGraph(graph.Nodes.Single(node => node.Name == stage));
                }, typeof(GraphEditorView), $"first-fire-{stage.ToLowerInvariant()}", trim: false, frame: true);
            // first-hit.md: the template Simple burst, as the menu makes it.
            (window.Width, window.Height) = (1720, 900); // the bar at the bottom needs one line in both languages
            main.NewFromTemplateCommand.Execute("Burst");
            Settle(window);
            Save(window.GetVisualDescendants().OfType<GraphEditorView>().Single(view => view.IsEffectivelyVisible), "first-hit", false);
            main.CloseActiveDocument(true);
            // fields.md: the World Field graph of FieldSmokeSwirl, the four Fields and their sum.
            (window.Width, window.Height) = (1800, 1330);
            CaptureScreen("FieldSmokeSwirl", graph => graph.EnterLayer(GraphLayer.Field), typeof(GraphEditorView), "field-smoke-swirl");
            window.Width = width;
            window.Height = height;
            main.ActivateDocument(fireworks);
        }

        void CaptureScreen(string sampleName, Action<GraphWorkspaceViewModel> open, Type viewType, string name, bool trim = true, bool frame = false)
        {
            var path = Path.Combine(FindRepository(), "Editor", "Assets", "Samples", sampleName + ".lfxproj");
            var document = main.Documents.FirstOrDefault(item => string.Equals(item.Workspace.ProjectFilePath, path, StringComparison.OrdinalIgnoreCase));
            if (document is null)
            {
                Wait(main.OpenLocalProjectAsync(path));
                document = main.ActiveDocument!;
            }
            else main.ActivateDocument(document);
            var graph = main.RequireGraph();
            graph.ShowRootOverview();
            Settle(window);
            graph.RunAuthoringAction(() => open(graph));
            Settle(window);
            var view = window.GetVisualDescendants().OfType<Control>()
                .FirstOrDefault(control => control.GetType() == viewType && control.IsEffectivelyVisible)
                ?? throw new InvalidOperationException($"{sampleName}: the {viewType.Name} is not visible.");
            if (view is GraphEditorView flow)
                foreach (var scroll in flow.GetVisualDescendants().OfType<ScrollViewer>().Where(item => item.Name == "FlowContent" && item.IsEffectivelyVisible))
                    DocumentationPicture.Fit(window, scroll);
            if (frame) ((GraphEditorView)view).FrameAll();
            Save(view, name, trim);
            graph.ShowRootOverview();
        }

        void CapturePanes()
        {
            var factory = (DockFactory)main.Layout.Factory!;
            // The log in the language of the picture: both languages' shots of the main window have written to it.
            main.Log.Clear();
            var graph = main.RequireGraph();
            graph.ShowRootOverview();
            graph.EnterLayer(GraphLayer.Effect);
            graph.EnterGraph(graph.Nodes.First(node => GraphLayers.IsParticle(node.Definition.Kind)));
            graph.ShowRootOverview();
            Settle(window);
            // null: the pane must open, but no page shows a picture of it.
            foreach (var (id, name) in new[] { ("Content", "content"), ("Log", "log"), ("Chat", "chat"),
                         ("PreviewProfiler", "profiler"), ("PreviewConnections", null),
                         ("LiveGame", "live-game"), ("RevisionHistory", (string?)null), ("Problems", null),
                         ("LocalProjects", (string?)null) })
                SaveTool(factory, id, name);

            // A query keeps file paths of the open documents out of the results.
            Dialog(new AnythingSearchWindow(main), "search",
                dialog => dialog.GetVisualDescendants().OfType<TextBox>().First().Text = "Emission");
            CaptureResourceLists();
            var reports = new CrashReportsWindow(crashDrafts, () => []);
            Dialog(reports, "crash-reports", dialog => DocumentationPicture.Fit(dialog, dialog.GetVisualDescendants().OfType<ScrollViewer>().First()));
            Dialog(new StartupSetupWindow(main, new StartupSetupState(), crashDrafts), "startup");
            // The test host's variable would show the line that says the environment decides (#339); nothing listens here.
            const string loopback = "LIBERAFX_PREVIEW_LOOPBACK_ONLY";
            var listening = Environment.GetEnvironmentVariable(loopback);
            Environment.SetEnvironmentVariable(loopback, null);
            var settings = new SettingsWindow { DataContext = main };
            settings.Show();
            try
            {
                var tabs = settings.FindControl<TabControl>("SettingsTabs")!;
                // The pages in their order: render targets, material parameters, global Game I/O, shared names, node packs, target renderers, quality and
                // LOD, and recovery are null: they must open, but no document shows a picture of them.
                string?[] names = ["appearance", "shortcuts", "undo-history", null, "servers", "projects", null, null, null, null, null, null, null, "inspectors", "extensions"];
                var pages = tabs.Items.OfType<TabItem>().Where(item => item.IsEnabled).ToArray();
                if (pages.Length != names.Length)
                    throw new InvalidOperationException($"Settings has {pages.Length} pages; the capture names {names.Length}.");
                for (var index = 0; index < pages.Length; index++)
                {
                    tabs.SelectedItem = pages[index];
                    if (names[index] is { } name) Save(settings, "settings-" + name);
                }
            }
            finally
            {
                settings.Close();
                Environment.SetEnvironmentVariable(loopback, listening);
            }
        }

        // #221: the same resources in the three forms side by side. The columns with folders stay out of the picture.
        void CaptureResourceLists()
        {
            var resources = main.AssetBrowser.ViewModel.ProjectResources;
            var folder = resources.Folder;
            resources.SourceIndex = 1;
            // Colourful pictures that stay the same at every run.
            resources.Folder = Directory.CreateDirectory(Path.Combine(AppDataDirectory.Root, "Pictures")).FullName;
            foreach (var picture in Directory.GetFiles(Path.Combine(FindRepository(), "docs", "site", "images", "editor"), "noise-*.png"))
                File.Copy(picture, Path.Combine(resources.Folder, Path.GetFileName(picture)));
            Wait(resources.RefreshCommand.ExecuteAsync(null));
            var lists = new Grid { ColumnDefinitions = new("210,372,*"), ColumnSpacing = 14, Margin = new Thickness(12) };
            double[] sizes = [ResourceListViewModel.UsualList, ResourceListViewModel.UsualDetails, ResourceListViewModel.UsualThumbnails];
            for (var column = 0; column < sizes.Length; column++)
            {
                var state = new ResourceListViewModel("documentation-" + column, sizes[column]);
                state.SetColumnWidth(ResourceListColumn.Name, 210);
                state.SetColumnWidth(ResourceListColumn.Kind, 162);
                var list = new ResourceListBox { View = state, ItemsSource = resources.Entries };
                var header = new ResourceListHeader { View = state };
                var bar = new ResourceListBar { DataContext = state, HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Right };
                Grid.SetRow(list, 1);
                Grid.SetRow(bar, 2);
                var part = new Grid { RowDefinitions = new("Auto,*,Auto"), RowSpacing = 4, DataContext = resources, Children = { header, list, bar } };
                Grid.SetColumn(part, column);
                lists.Children.Add(part);
            }
            Dialog(new Window { Content = lists, Width = 1120, Height = 460 }, "resource-lists", dialog =>
            {
                var until = DateTime.UtcNow + TimeSpan.FromSeconds(30);
                while (dialog.GetVisualDescendants().OfType<ResourceThumbnail>().Any(image => image.IsEffectivelyVisible && image.Source is null) &&
                    DateTime.UtcNow < until)
                {
                    Pump(dialog);
                    Thread.Sleep(20);
                }
            });
            resources.Query = "";
            resources.Folder = folder;
            resources.SourceIndex = 0;
        }

        void SaveTool(DockFactory factory, string id, string? name)
        {
            if (!main.ShowDockPanel(id)) throw new InvalidOperationException($"Missing tool: {id}");
            var tool = factory.Tools.Single(item => item.Id == id);
            var host = factory.FindRoot(tool)?.Window?.Host as Window ?? window;
            if (id == "LiveGame") host.Height = 860; // the state at its end whole
            // Layout only: Save settles the window before the shot.
            Pump(host);
            // The outermost visible control showing this tool (tab strip and content).
            var view = host.GetVisualDescendants().OfType<Control>()
                .Where(control => ReferenceEquals(control.DataContext, tool) && control.IsEffectivelyVisible &&
                    control.GetVisualParent() is Control parent && !ReferenceEquals(parent.DataContext, tool))
                .OrderByDescending(control => control.Bounds.Width * control.Bounds.Height).FirstOrDefault();
            if (view is null) throw new InvalidOperationException($"The {id} tool has no visible view.");
            if (name is not null) Save(view, name);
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
        void Save(Control control, string name, bool trim = false)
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
            if (trim) rect = Trimmed(bitmap, rect);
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

    // A screen in a tall window: cut the empty background above, below and to the right of its content, keeping a margin.
    private static PixelRect Trimmed(RenderTargetBitmap bitmap, PixelRect rect)
    {
        var stride = rect.Width * 4;
        var pixels = new byte[stride * rect.Height];
        var handle = System.Runtime.InteropServices.GCHandle.Alloc(pixels, System.Runtime.InteropServices.GCHandleType.Pinned);
        try { bitmap.CopyPixels(rect, handle.AddrOfPinnedObject(), pixels.Length, stride); }
        finally { handle.Free(); }
        // The background is the colour at the bottom-right corner, just inside the scroll bars.
        var corner = ((rect.Height - 24) * rect.Width + rect.Width - 24) * 4;
        int right = 0, bottom = 0, top = rect.Height;
        for (var y = 0; y < rect.Height - 24; y++)
            for (var x = 8; x < rect.Width - 24; x++) // past the pane's left border
            {
                var at = (y * rect.Width + x) * 4;
                var differs = false;
                for (var c = 0; c < 3; c++) differs |= Math.Abs(pixels[at + c] - pixels[corner + c]) > 12;
                if (!differs) continue;
                right = Math.Max(right, x);
                bottom = Math.Max(bottom, y);
                top = Math.Min(top, y);
            }
        const int margin = 24;
        top = Math.Max(0, top - margin);
        return new PixelRect(rect.X, rect.Y + top, Math.Min(rect.Width, right + margin), Math.Min(rect.Height, bottom + margin) - top);
    }

    /// <summary>Edits for the Timeline, the F-Curve and the History: a curve, a Signal with both kinds of keys, and a second branch.</summary>
    private static void Animate(GraphWorkspaceViewModel graph)
    {
        var signal = graph.CreateNode(new("InputSignal"), 60, 620);
        graph.SetParameter(signal, "name", System.Text.Json.JsonSerializer.SerializeToElement("burst"));
        graph.SetSignalKeys(signal, [new(Guid.NewGuid(), .5, SignalTimelineMode.Preview), new(Guid.NewGuid(), 1.5, SignalTimelineMode.Preview),
            new(Guid.NewGuid(), 2.25, SignalTimelineMode.Runtime)], LocalizationService.Shared.Get("Messages.Tool.Timeline"));
        graph.CreateNode(GraphNodeKind.Float, 60, 760);
        graph.CreateNode(GraphNodeKind.FloatX3, 60, 860);
        graph.History.Undo();
        graph.History.Undo();
        var curve = graph.CreateNode(GraphNodeKind.FloatFCurve, 60, 760);
        graph.SetCurve(curve, new([
            new(Guid.NewGuid(), 0, 0, 0, 3, CurveInterpolation.Cubic), new(Guid.NewGuid(), .5, 1, 0, 0, CurveInterpolation.Cubic),
            new(Guid.NewGuid(), 1.5, .6, 0, 0, CurveInterpolation.Cubic), new(Guid.NewGuid(), 2.5, 0, -1, 0, CurveInterpolation.Linear)]),
            LocalizationService.Shared.Get("Messages.Tool.Curves"));
        graph.SelectNode(curve);
    }

    private static void Settle(Window window) => DocumentationPicture.Ready(window);

    private static void Pump(Window window) => DocumentationPicture.Pump(window);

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
