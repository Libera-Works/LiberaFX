using System.Reflection;
using Avalonia.Controls;
using Avalonia.LogicalTree;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Conversion;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Crash;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Assets;
using LiberaFx.Views.PointSets;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

/// <summary>
/// Everything that can be open while the language changes follows it (#550): every tool of the dock, every screen of the
/// graphs of <see cref="Samples"/> with the Inspector of every form of node, and the windows that stay open beside Settings.
/// Each is opened and the language is changed; what it says then is compared with an editor made in the new language.
/// A text is stale when it was there before, is there still, and the new editor does not have it.
/// </summary>
internal static class LanguageWindowsTests
{
    // CPU and GPU particles, a fluid of each kind, a picture graph, Point Sets, Fields, a topology, a Spawnable Group, Direct Draw.
    private static readonly string[] Samples = ["CpuFountain", "GpuFireworks", "FluidFire", "WeatherClouds", "ProceduralShockwave",
        "CpuMeshSurface", "CpuTextBurst", "CpuPointSetTopology", "FieldParentExplosion", "FieldNoiseSphere", "GpuRibbonDust", "DirectRubberBand", "SoundSignals"];

    // The language is changed in Settings or in the setup of the first start, and both keep the other windows from being used.
    // So a window that does the same is never open then. A new window belongs here, or among the windows of Dialogs.
    private static readonly string[] Modal = ["AboutWindow", "AnythingSearchWindow", "ColorEditorWindow", "DependenciesWindow",
        "ExportArchiveWindow", "GraphFileComparisonWindow", "GroupExposedEditorWindow", "GroupUpdatesWindow", "HelpWindow",
        "InspectorTrustDialog", "InstallPluginWindow", "LicensesWindow", "PointFileImportWindow", "RecoveryWindow", "ShaderCheckCompilerWindow", "SplashWindow",
        "TextEditorWindow", "UnsavedChangesWindow", "UpdateWindow", "WritePicturesWindow"];

    public static void Run()
    {
        var text = LocalizationService.Shared;
        var (language, nodeLanguage) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            var (english, japanese) = (text.Languages.Single(item => item.Id == "en"), text.Languages.Single(item => item.Id == "ja"));
            text.SelectedNodeLanguage = english;
            // The fonts of this computer, and the project that has its name from the language of its first day.
            var names = new HashSet<string>(ThemeSettingsService.InstalledFontFamilies(), StringComparer.Ordinal);
            var made = new Dictionary<(string Language, string Screen), Dictionary<string, string>>();
            var watch = System.Diagnostics.Stopwatch.StartNew();
            foreach (var each in new[] { japanese, english })
            {
                text.SelectedLanguage = each;
                names.Add(text.Get("Messages.DefaultProject"));
                Tour((name, window) => made[(each.Id, name)] = Words(window));
            }

            var making = watch.Elapsed.TotalSeconds;
            // One editor for all of it: each screen is opened in the language of the screen before, and changes to the other.
            var stale = new Dictionary<string, List<string>>(StringComparer.Ordinal);
            var seen = new HashSet<string>(StringComparer.Ordinal);
            Tour((name, window) =>
            {
                var before = Words(window);
                text.SelectedLanguage = text.SelectedLanguage == english ? japanese : english;
                Pump(window);
                seen.Add(name);
                if (!made.TryGetValue((text.SelectedLanguage.Id, name), out var should)) return;
                foreach (var (word, where) in Words(window).Where(item => (before.ContainsKey(item.Key) || item.Key.StartsWith(Empty, StringComparison.Ordinal)) && !should.ContainsKey(item.Key) && !names.Contains(item.Key)))
                    (stale.TryGetValue(word, out var places) ? places : stale[word] = []).Add($"{name}, {where}");
            });
            if (!seen.SetEquals(made.Keys.Select(key => key.Screen))) throw new InvalidOperationException("The two editors did not show the same screens.");
            // The list of fonts gets longer when a text needs another face, so it is asked once more.
            foreach (var font in ThemeSettingsService.InstalledFontFamilies()) stale.Remove(font);
            if (stale.Count != 0)
                throw new InvalidOperationException($"{stale.Count} text(s) stay in the old language, or a choice is lost:" + Environment.NewLine + string.Join(Environment.NewLine,
                    stale.OrderBy(item => item.Value[0], StringComparer.Ordinal).Select(item => $"  {string.Join(" | ", item.Value.Take(3))} ({item.Value.Count}): {item.Key.ReplaceLineEndings(" / ")}")));
            Console.WriteLine($"Language of the windows: passed; {seen.Count} screens, {making:F0} s to make them twice and {watch.Elapsed.TotalSeconds - making:F0} s to change them.");
        }
        finally
        {
            text.SelectedNodeLanguage = nodeLanguage;
            text.SelectedLanguage = language;
        }
    }

    internal static void Tour(Action<string, Window> show)
    {
        var main = new MainViewModel();
        using var drafts = new CrashDraftStore();
        var window = new MainWindow { Width = 1600, Height = 1000, DataContext = main };
        window.Show();
        try
        {
            // What an earlier sample showed is not shown again.
            var nodes = new HashSet<string>(StringComparer.Ordinal);
            var kinds = new HashSet<string>(StringComparer.Ordinal);
            foreach (var sample in Samples)
            {
                Wait(main.OpenLocalProjectAsync(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", sample + ".lfxproj")));
                Screens(main, window, sample, nodes, kinds, show);
            }
            Tools(main, window, show);
            Dialogs(main, drafts, show);
        }
        finally
        {
            foreach (var floating in main.Layout.Windows?.ToArray() ?? []) floating.Host?.Exit();
            window.Close();
            main.DisposeStorageFiles();
        }
    }

    // The overviews, and each kind of graph once with one node of each kind selected.
    private static void Screens(MainViewModel main, MainWindow window, string sample, HashSet<string> nodes, HashSet<string> kinds, Action<string, Window> show)
    {
        var root = main.RequireGraph();
        main.ShowDockPanel("Properties");
        Pump(window);
        foreach (var part in window.GetVisualDescendants().OfType<Expander>().ToArray()) part.IsExpanded = true;
        foreach (var (name, open) in new (string, Action)[]
                 {
                     ("root", root.ShowRootOverview), ("draw order", root.ShowDrawOrderOverview),
                     ("local field", root.ShowLocalFieldOverview), ("quality", root.ShowQualityLodOverview)
                 })
        {
            open();
            Shown($"{sample}/{name}");
        }
        Walk([], root.CreateSnapshot(), "document");
        root.ShowRootOverview();

        void Walk(Guid[] path, GraphSnapshot graph, string parent)
        {
            foreach (var node in graph.Nodes)
                if (nodes.Add(Form(node)))
                {
                    root.NavigateToNode(path, node.Id);
                    Shown($"{sample}/{parent}/{node.Kind.Value}");
                }
            foreach (var node in graph.Nodes)
                if (node.ChildGraph is { } child && kinds.Add(node.Kind.Value))
                    Walk([.. path, node.Id], child, node.Kind.Value);
        }

        void Shown(string name)
        {
            Pump(window);
            show(name, window);
        }
    }

    // The Inspector and the card of two nodes are alike when their parameters are of the same types and both or neither hold a graph.
    private static string Form(GraphNodeSnapshot node) => node.ChildGraph is not null ? node.Kind.Value :
        (GraphNodeDefinition.Find(node.Kind) is { PixelOperator: null, GeometryOperator: null } ? "" : "picture ") + string.Join(" ", (node.Parameters ?? []).Select(item => item.Type).Distinct().Order(StringComparer.Ordinal));

    private static void Tools(MainViewModel main, MainWindow window, Action<string, Window> show)
    {
        var factory = (DockFactory)main.Layout.Factory!;
        foreach (var id in factory.Tools.Select(tool => tool.Id).ToArray())
        {
            // What was done is written in the language of that time.
            main.Log.Clear();
            if (!main.ShowDockPanel(id)) throw new InvalidOperationException($"The tool {id} cannot be shown.");
            var tool = factory.Tools.Single(item => item.Id == id);
            var host = factory.FindRoot(tool)?.Window?.Host as Window ?? window;
            Pump(host);
            // Its list is read from the disk.
            for (var wait = 0; wait < 500 && host.GetVisualDescendants().OfType<LocalProjectsWindow>().FirstOrDefault() is { } local &&
                 local.FindControl<ListBox>("Projects")!.ItemCount == 0; wait++) { Pump(host); Thread.Sleep(20); }
            Pump(host);
            show("tool " + id, host);
        }
    }

    private static void Dialogs(MainViewModel main, CrashDraftStore drafts, Action<string, Window> show)
    {
        var graph = GraphLayers.Find(BundledSamples.Open("CpuMeshSurface"), GraphLayer.Attribute)!.ChildGraph!;
        var mesh = PointSetViewerWindow.SourceModel(graph, graph.Nodes.First(node => node.Kind.Value == PointSetTable.OutputKind).Id)!;
        var curves = GraphLayers.Find(PointSetGpuTests.Spline(BundledSamples.Open("CpuMeshSurface"),
            PointSetDocumentationCapture.CurveDocumentationKnots, closed: false), GraphLayer.Attribute)!.ChildGraph!;
        var curve = PointSetViewerWindow.SourceModel(curves, curves.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind).Id)!;
        var opened = new HashSet<string>(["MainWindow", .. Modal], StringComparer.Ordinal);
        Show("viewer of points", new PointSetViewerWindow("Mesh", mesh));
        Show("viewer of a curve", new PointSetViewerWindow("Wave", curve, setKnots: _ => { }));
        Show("crash reports", new CrashReportsWindow(drafts, () => []));
        // One line of each kind, so that every heading and its help is there.
        Show("report of a converted file", new ConversionReportWindow("Fire.lfxproj", new(default, 1, new(true,
            [.. Enum.GetValues<ConversionNoteKind>().Select(kind => new ConversionNote(kind, "step", Guid.Empty, "Sparks", "Size"))]))));
        Show("first start", new StartupSetupWindow(main, new StartupSetupState(), drafts));
        Show("settings", new SettingsWindow { DataContext = main });
        var forgotten = typeof(MainWindow).Assembly.GetTypes().Where(type => type.IsSubclassOf(typeof(Window)) && !opened.Contains(type.Name)).ToArray();
        if (forgotten.Length != 0)
            throw new InvalidOperationException("Neither shown here nor named as modal: " + string.Join(", ", forgotten.Select(type => type.Name)));

        void Show(string name, Window dialog)
        {
            opened.Add(dialog.GetType().Name);
            dialog.Show();
            try
            {
                if (dialog is PointSetViewerWindow viewer) Wait(viewer.LoadAsync());
                if (dialog is not SettingsWindow settings || settings.FindControl<TabControl>("SettingsTabs") is not { } tabs) { Pump(dialog); show(name, dialog); return; }
                for (var page = 0; page < tabs.ItemCount; page++)
                {
                    tabs.SelectedIndex = page;
                    Pump(dialog);
                    show($"{name} {page}", dialog);
                }
            }
            finally { dialog.Close(); }
        }
    }

    // A list that shows no choice although it has some: new texts can take the choice away.
    private const string Empty = "(no choice) ";

    // Every text that is shown, with the view that shows it.
    private static Dictionary<string, string> Words(Window window)
    {
        var words = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var control in window.GetSelfAndVisualDescendants().OfType<Control>().Where(control => control.IsEffectivelyVisible))
        {
            // The node list makes only the rows in sight, and how many are follows the height of the texts above. The name has the language of the nodes.
            if (control is not TextBlock { DataContext: NodeCatalogEntryViewModel entry } shown || shown.Text != entry.Name) Add((control as TextBlock)?.Text);
            Add((control as TextBox)?.PlaceholderText);
            Add((control as ContentControl)?.Content as string);
            Add((control as Window)?.Title);
            Add(ToolTip.GetTip(control) is { } tip ? tip as string ?? string.Join(" / ", ((tip as Control)?.GetSelfAndLogicalDescendants() ?? []).OfType<TextBlock>().Select(part => part.Text)) : null);
            Add(Avalonia.Automation.AutomationProperties.GetName(control));
            Add(Avalonia.Automation.AutomationProperties.GetHelpText(control));
            if (control is ComboBox { SelectedIndex: < 0, ItemCount: > 0 }) Add(Empty + Place(control));
            if (control is ComboBox box) foreach (var item in box.Items) Add(item is ContentControl choice ? choice.Content as string : item as string);

            // A figure has no language: the bar has another height in each, and with it the zoom at which a graph opens is another.
            void Add(string? word) { if (word is not null && word.Any(char.IsLetter)) words.TryAdd(word, Place(control)); }
        }
        return words;
    }

    private static string Place(Control control) => string.Join(" < ", control.GetSelfAndVisualAncestors().Where(item =>
        item == control || item is UserControl or Window || item is Control { Name.Length: > 0 }).Take(5).Select(item => item is Control { Name.Length: > 0 } named ? named.Name : item.GetType().Name));

    private static void Wait(Task task)
    {
        while (!task.IsCompleted) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
        task.GetAwaiter().GetResult();
    }

    private static void Pump(Window window)
    {
        for (var pass = 0; pass < 3; pass++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }
}
