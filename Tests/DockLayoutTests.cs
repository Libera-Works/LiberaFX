using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using Dock.Model.Controls;
using Dock.Model.Core;
using Dock.Model.Mvvm.Controls;
using LiberaFx.Models;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Assets;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Sprite;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

internal static class DockLayoutTests
{
    public static void Run()
    {
        // First of all, while nothing has saved a layout yet: the state of a first start.
        VerifyChatAfterClosedTabs();
        VerifyLastPaneFloats();
        VerifyAuthoringDefault();
        VerifyCloseReopenAndDocuments();
        VerifyTopologyRoundtrip();
        VerifyPresetsAndFailures();
        VerifyGeometryAndMenu();
        VerifyStatusLine();
        VerifyIndependentInspectors();
        VerifyHostedWindowReopening();
        VerifyTabWidth();
    }

    /// <summary>The way of a person: close panes with the cross of their tab, then open another from the Window menu. The chat takes the empty place first and
    /// then a window of its own, which takes the dock beside the documents apart.</summary>
    private static void VerifyChatAfterClosedTabs() => WithWindow((main, factory, window) =>
    {
        foreach (var id in new[] { "Timeline", "Curves" }) CloseByTab(main, factory, window, id);
        ClickWindowMenu("Chat");
        var host = factory.FindRoot(factory.Tools.Single(item => item.Id == "Chat"))?.Window?.Host as Window;
        Check(host is { IsVisible: true }, "Window > AI Chat did not open a window after Timeline and F-Curve were closed.");
        host!.UpdateLayout();
        Check(host.GetVisualDescendants().OfType<ChatWindow>().Any(view => view.Bounds.Width > 200), "The window of the AI Chat is empty.");
        CheckGraph(window, "after the AI Chat opened");
        foreach (var id in new[] { "Timeline", "Curves" })
        {
            ClickWindowMenu(id);
            Check(Walk(main.Layout).Any(item => item.Id == id), $"The Window menu did not open {id} again.");
        }
        CheckGraph(window, "after the closed panes opened again");

        void ClickWindowMenu(string id)
        {
            window.FindControl<MenuItem>("WindowMenu")!.Items.OfType<MenuItem>().Single(item => item.Tag as string == id)
                .RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            Settle(window);
        }
    });

    /// <summary>The last pane of a dock is pulled out into a window of its own, and the dock beside the documents is taken apart.</summary>
    private static void VerifyLastPaneFloats() => WithWindow((main, factory, window) =>
    {
        main.WindowLayouts.Apply("Default");
        Settle(window);
        CloseByTab(main, factory, window, "Timeline");
        var curves = factory.Tools.Single(item => item.Id == "Curves");
        factory.FloatDockable(curves);
        Settle(window);
        Check(factory.FindRoot(curves)?.Window?.Host is Window { IsVisible: true }, "The F-Curve pane did not become a window of its own.");
        CheckGraph(window, "after the last pane of the dock was pulled out");
    });

    private static void CheckGraph(Window window, string when) =>
        Check(window.GetVisualDescendants().OfType<LiberaFx.Views.Graph.GraphEditorView>().Count(view => view.IsEffectivelyVisible && view.Bounds.Width > 200) == 1,
            $"The graph is not shown once {when}.");

    private static void WithWindow(Action<MainViewModel, DockFactory, MainWindow> check)
    {
        var main = new MainViewModel();
        var window = new MainWindow { DataContext = main, Width = 1600, Height = 900 };
        window.Show();
        try
        {
            Settle(window);
            check(main, Factory(main), window);
        }
        finally
        {
            foreach (var floating in main.Layout.Windows?.ToArray() ?? []) floating.Host?.Exit();
            window.Close();
            main.DisposeStorageFiles();
        }
    }

    /// <summary>The tab of a document has room for the star that a change adds to its title.</summary>
    private static void VerifyTabWidth() => WithWindow((main, factory, window) =>
    {
        main.WindowLayouts.Apply("Default");
        Settle(window);
        Measure("at the start");
        main.RequireGraph().CreateNode(GraphNodeKind.Float);
        Settle(window);
        Measure("after a change");
        foreach (var id in new[] { "Timeline", "Curves", "Resources", "History", "EngineConnection" }) CloseByTab(main, factory, window, id);
        Measure("after panes were closed");
        var inspector = factory.Tools.Single(item => item.Id == "Properties");
        factory.SetActiveDockable(inspector);
        factory.SetFocusedDockable((IDock)inspector.Owner!, inspector);
        Settle(window);
        Measure("with the focus in the Inspector");

        void Measure(string when)
        {
            var title = main.ActiveDocument!.Title;
            var texts = window.GetVisualDescendants().OfType<TextBlock>().Where(item => item.IsEffectivelyVisible &&
                item.FindAncestorOfType<Dock.Avalonia.Controls.DocumentTabStripItem>() is not null).ToArray();
            Check(texts.Any(item => item.Text == title && item.Bounds.Width + 0.5 >= item.TextLayout.WidthIncludingTrailingWhitespace),
                $"The tab cuts off the title '{title}' {when}: " + string.Join("; ", texts.Select(item => $"'{item.Text}' {item.Bounds.Width:0.0} of {item.TextLayout.WidthIncludingTrailingWhitespace:0.0}")));
        }
    });

    private static void CloseByTab(MainViewModel main, DockFactory factory, Window window, string id)
    {
        var tool = factory.Tools.Single(item => item.Id == id);
        factory.SetActiveDockable(tool);
        Settle(window);
        // The cross stands in the tab, or in the frame of the pane when the dock shows no tabs.
        var close = window.GetVisualDescendants().OfType<Dock.Avalonia.Controls.ToolTabStripItem>().Where(item => ReferenceEquals(item.DataContext, tool)).Cast<Control>()
            .Concat(window.GetVisualDescendants().OfType<Dock.Avalonia.Controls.ToolChromeControl>().Where(item => item.DataContext is IDock dock && ReferenceEquals(dock.ActiveDockable, tool)))
            .SelectMany(place => place.GetVisualDescendants().OfType<Button>()).FirstOrDefault(item => item.IsEffectivelyVisible && item.Name?.Contains("Close", StringComparison.Ordinal) == true);
        Check(close is not null, $"No cross closes {id}.");
        ((Avalonia.Automation.Provider.IInvokeProvider)new Avalonia.Automation.Peers.ButtonAutomationPeer(close!)).Invoke();
        Settle(window);
        Check(!Walk(main.Layout).Contains(tool), $"The cross of the tab did not close {id}.");
    }

    // Lets the layout, the rendering and the timers run, as between two actions of a person.
    private static void Settle(Window window)
    {
        for (var turn = 0; turn < 12; turn++)
        {
            Dispatcher.UIThread.RunJobs();
            var frame = new DispatcherFrame();
            using var timer = DispatcherTimer.RunOnce(() => frame.Continue = false, TimeSpan.FromMilliseconds(25));
            Dispatcher.UIThread.PushFrame(frame);
        }
    }

    private static void VerifyIndependentInspectors()
    {
        var main = new MainViewModel();
        try
        {
            var factory = Factory(main);
            var inspectors = factory.Tools.OfType<NodePropertiesPaneViewModel>().ToArray();
            Check(inspectors.Length == 4 && inspectors.Skip(1).All(pane => !Walk(main.Layout).Contains(pane)),
                "Additional inspectors must be available without changing the default layout.");
            var graph = main.RequireGraph();
            var first = graph.CreateNode(GraphNodeKind.Float);
            var second = graph.CreateNode(GraphNodeKind.Float);
            graph.SelectNode(first);
            inspectors[0].TogglePin();
            Check(factory.ShowTool("Properties2"), "The second inspector could not be opened.");
            graph.SelectNode(second);
            inspectors[1].TogglePin();
            var firstValue = inspectors[0].Parameters.Single(parameter => parameter.Id == "value");
            var secondValue = inspectors[1].Parameters.Single(parameter => parameter.Id == "value");
            firstValue.ValueText = "12";
            Check(firstValue.ValueText == "12.0" && secondValue.ValueText != "12.0",
                "A locked inspector edited the active selection instead of its own node.");
            graph.SelectNode(first);
            graph.DeleteSelectedNodeCommand.Execute(null);
            Check(!inspectors[0].IsPinned && inspectors[1].IsPinned,
                "Deleting a node did not release only the inspector locked to it.");
        }
        finally { main.DisposeStorageFiles(); }
    }

    private static void Check(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static IEnumerable<IDockable> Walk(IDock dock)
    {
        foreach (var item in dock.VisibleDockables ?? [])
        {
            yield return item;
            if (item is IDock nested)
                foreach (var child in Walk(nested)) yield return child;
        }
    }

    private static DockFactory Factory(MainViewModel main) => (DockFactory)main.Layout.Factory!;

    private static void VerifyAuthoringDefault()
    {
        var main = new MainViewModel();
        try
        {
            var factory = Factory(main);
            var timeline = factory.Tools.Single(t => t.Id == "Timeline");
            var curves = factory.Tools.Single(t => t.Id == "Curves");
            var properties = factory.Tools.Single(t => t.Id == "Properties");
            var resources = factory.Tools.OfType<EditorWorkPaneViewModel>().Single(t => t.Id == "Resources");
            var history = factory.Tools.Single(t => t.Id == "History");
            var chat = factory.Tools.Single(t => t.Id == "Chat");

            void CheckDefault()
            {
                var columns = ((IDock)main.Layout.VisibleDockables!.Single()).VisibleDockables!.OfType<IDock>().ToArray();
                var canvas = (IDock)main.DocumentsDock.Owner!;
                Check(columns.Length == 2 && ReferenceEquals(columns[0], canvas) &&
                      columns[1].Proportion < canvas.Proportion,
                    "The initial graph column must start on the left and have more room than the Inspector/Resources column.");
                Check(timeline.Owner is IToolDock { Alignment: Alignment.Bottom } timelineDock &&
                      curves.Owner is IToolDock { Alignment: Alignment.Bottom } curvesDock &&
                      ReferenceEquals(timelineDock, curvesDock) &&
                      ReferenceEquals(curvesDock.Owner, canvas) &&
                      ReferenceEquals(curvesDock.ActiveDockable, timeline) &&
                      curvesDock.VisibleDockables!.Contains(curves),
                    "Timeline must be the active bottom pane directly below the graph with F-Curve in the same tab group.");
                Check(properties.Owner is IToolDock propertiesDock && resources.Owner is IToolDock resourceDock &&
                      !ReferenceEquals(propertiesDock, resourceDock) && ReferenceEquals(propertiesDock.Owner, resourceDock.Owner) &&
                      ReferenceEquals(propertiesDock.ActiveDockable, properties) &&
                      ReferenceEquals(resourceDock.ActiveDockable, resources) &&
                      resourceDock.VisibleDockables?.IndexOf(history) == 1 &&
                      !Walk(main.Layout).Contains(chat),
                    "Resources must be active below Properties, with History in the same tab group and Chat hidden.");
            }

            CheckDefault();
            Check(resources.View is ProjectResourcesView resourceView &&
                  ReferenceEquals(resourceView.DataContext, main.AssetBrowser.ViewModel.ProjectResources),
                "The default Resources pane must use the active project resource workspace.");
            factory.ShowTool("EngineConnection");
            Check(factory.ShowTool("Chat") && Walk(main.Layout).Contains(chat), "Chat must be available on demand.");
            var withChat = factory.CaptureLayout();
            factory.ApplyLayout(factory.DefaultLayout, showWindows: false);
            CheckDefault();
            factory.ApplyLayout(withChat, showWindows: false);
            Check(Walk(main.Layout).Contains(chat), "Saved layouts with Chat must still restore it.");
        }
        finally
        {
            main.DisposeStorageFiles();
        }
    }

    private static void VerifyCloseReopenAndDocuments()
    {
        var main = new MainViewModel();
        try
        {
            var factory = Factory(main);
            var tools = factory.Tools.ToArray();
            var document = main.ActiveDocument!;
            var history = document.Workspace.History;
            var initialStart = document.Workspace.Nodes.Single();
            Check(initialStart.Definition.Kind.Value == "OnStart" && !history.CanUndo && !document.IsDirty,
                "A new effect needs one initial OnStart, not an undoable edit or unsaved migration.");
            var spawnable = document.Workspace.CreateNode(GraphNodeKind.SpawnableGroup);
            Check(spawnable.ChildGraph!.Nodes.Single().Kind.Value == "OnStart" &&
                  spawnable.ChildGraph.Nodes.Single().Id != initialStart.Id,
                "A new Spawnable template must start with its own local OnStart.");
            var oldEmpty = new GraphWorkspaceViewModel(new UndoRedoManager());
            oldEmpty.InitializeFromSnapshot(new GraphSnapshot([], []));
            Check(oldEmpty.Nodes.Count == 0, "Opening an old empty document must not inject OnStart.");
            var savedTemplate = document.Workspace.CreateSnapshot().Nodes.Single(item => item.Id == spawnable.Id)
                with { ChildGraph = new GraphSnapshot([], []) };
            var oldTemplate = new GraphWorkspaceViewModel(new UndoRedoManager());
            oldTemplate.InitializeFromSnapshot(new GraphSnapshot([savedTemplate], []));
            Check(oldTemplate.Nodes.Single().ChildGraph!.Nodes.Count == 0,
                "Restoring a saved empty Spawnable must not silently add OnStart.");
            Check(history.Undo() && document.Workspace.Nodes.Count == 1 && history.Redo(),
                "Creating a Spawnable and its initial OnStart must be one undoable operation.");
            Check(history.Undo(), "Cannot restore the initial graph after checking Spawnable creation.");
            var node = document.Workspace.CreateNode(GraphNodeKind.Comment);
            var count = document.Workspace.Nodes.Count;
            var initiallyDocked = tools.Intersect(Walk(main.Layout)).ToArray();
            foreach (var tool in tools) ((IFactory)factory).CloseDockable((object)tool);
            Check(initiallyDocked.All(tool => main.Layout.HiddenDockables?.Contains(tool) == true),
                "Native tool close must hide all initially docked tools.");
            foreach (var tool in tools)
            {
                Check(factory.ShowTool(tool.Id) && factory.ShowTool(tool.Id), "Closed tool could not be restored twice.");
                Check(Walk(main.Layout).Count(t => ReferenceEquals(t, tool)) == 1, "Reopen duplicated or lost a tool VM.");
            }
            Check(ReferenceEquals(main.ActiveDocument, document) && ReferenceEquals(main.ActiveGraphProvider.Graph, document.Workspace) &&
                  ReferenceEquals(document.Workspace.History, history) && document.Workspace.Nodes.Contains(node) && document.IsDirty,
                "Tool closing/reopening disturbed the active graph, history or dirty document.");
            // Also recover tools removed by the native remove API, not just hidden ones.
            var catalog = tools.Single(t => t.Id == "NodeList");
            factory.RemoveDockable(catalog, collapse: true);
            Check(factory.ShowTool("NodeList") && Walk(main.Layout).Count(t => ReferenceEquals(t, catalog)) == 1,
                "Removed tool did not recover its collapsed home.");
            main.NewDocumentCommand.Execute(null);
            var second = main.ActiveDocument!;
            Check(second.Workspace.Nodes.Single().Definition.Kind.Value == "OnStart" &&
                  second.Workspace.Nodes.Single().Id != initialStart.Id && !second.Workspace.History.CanUndo,
                "Each new document must own an independent initial OnStart.");
            var documentsDock = main.DocumentsDock;
            var extraDock = new DocumentDock { IsCollapsable = false, VisibleDockables = factory.CreateList<IDockable>(second), ActiveDockable = second };
            documentsDock.VisibleDockables!.Remove(second);
            factory.InitDockable(second, extraDock);
            var documentParent = (IDock)documentsDock.Owner!;
            var split = new ProportionalDock
            {
                Orientation = Orientation.Horizontal,
                VisibleDockables = factory.CreateList<IDockable>(documentsDock, new ProportionalDockSplitter(), extraDock),
                ActiveDockable = extraDock
            };
            var index = documentParent.VisibleDockables!.IndexOf(documentsDock);
            documentParent.VisibleDockables[index] = split;
            factory.InitDockable(split, documentParent);
            factory.ApplyLayout(factory.DefaultLayout, showWindows: false);
            Check(ReferenceEquals(main.DocumentsDock, documentsDock) && Walk(main.Layout).Contains(extraDock) &&
                  ReferenceEquals(main.ActiveDocument, second) && main.Documents.SequenceEqual(new[] { document, second }) &&
                  ReferenceEquals(second.Owner, extraDock), "Default restoration replaced or flattened open split documents.");
            history.Undo();
            Check(document.Workspace.Nodes.Count == count - 1, "Undo history was lost after layout restoration.");
        }
        finally { main.DisposeStorageFiles(); }
    }

    private static void VerifyTopologyRoundtrip()
    {
        var main = new MainViewModel();
        try
        {
            var factory = Factory(main);
            var tools = factory.Tools.ToArray();
            factory.CloseDockable(tools.Single(t => t.Id == "Resources"));
            factory.PinDockable(tools.Single(t => t.Id == "History"));
            var floating = tools.Single(t => t.Id == "EngineConnection");
            factory.FloatDockable(floating);
            var snapshot = factory.CaptureLayout();
            Check(snapshot.Windows.Count == 1 && snapshot.Hidden.Contains("Resources") &&
                  snapshot.Pinned.Values.SelectMany(ids => ids).Contains("History"), "Floating/pinned/hidden topology was not captured.");
            var json = JsonSerializer.Serialize(snapshot);
            Check(!json.Contains("Workspace") && !json.Contains("Nodes") && !json.Contains("AccessToken"),
                "Preset serialized graph contents or credentials.");
            var roundtrip = JsonSerializer.Deserialize<WindowLayoutSnapshot>(json)!;
            factory.ApplyLayout(factory.DefaultLayout, showWindows: false);
            factory.ApplyLayout(roundtrip, showWindows: false);
            var after = factory.CaptureLayout();
            Check(after.Windows.Count == 1 && after.Hidden.SequenceEqual(snapshot.Hidden) &&
                  after.Pinned.Values.SelectMany(ids => ids).SequenceEqual(snapshot.Pinned.Values.SelectMany(ids => ids)),
                "Floating/pinned/hidden topology did not survive roundtrip.");
            Check(factory.ShowTool("EngineConnection") && factory.ShowTool("History") && factory.ShowTool("Resources"),
                "Restored floating/pinned/hidden tool could not be focused.");
            Check(factory.Tools.SequenceEqual(tools), "Roundtrip recreated tools.");
            factory.CloseDockable(tools.Single(t => t.Id == "NodeList"));
            var hiddenLayout = factory.CaptureLayout();
            factory.ApplyLayout(hiddenLayout, showWindows: false);
            factory.ShowTool("NodeList");
            Check(tools.Single(t => t.Id == "NodeList").Owner is IToolDock restoredHome &&
                  restoredHome.VisibleDockables!.Any(t => t.Id == "Properties"), "Hidden pane lost its original tab group on roundtrip.");
            for (var i = 0; i < 30; i++)
                factory.ApplyLayout(factory.CaptureLayout(), showWindows: false);
            WindowLayoutPresetStore.ValidateSnapshot(factory.CaptureLayout());
            // A floating document and its native window must outlive preset changes.
            var document = main.ActiveDocument!;
            factory.FloatDockable(document);
            var documentWindow = main.Layout.Windows!.Single(w => w.Layout is not null && Walk(w.Layout).Contains(document));
            var documentOwner = document.Owner;
            var floatingSnapshot = factory.CaptureLayout();
            factory.ApplyLayout(floatingSnapshot, showWindows: false);
            Check(main.Layout.Windows!.Contains(documentWindow) && ReferenceEquals(document.Owner, documentOwner),
                "Floating document roundtrip replaced its native window or owner.");
            factory.ApplyLayout(factory.DefaultLayout, showWindows: false);
            Check(main.Layout.Windows!.Contains(documentWindow) && ReferenceEquals(document.Owner, documentOwner) &&
                  ReferenceEquals(main.ActiveDocument, document), "Applying a preset closed or redocked a floating document.");
        }
        finally { main.DisposeStorageFiles(); }
    }

    private static void VerifyPresetsAndFailures()
    {
        var directory = Path.Combine(Environment.CurrentDirectory, "build", "window-layout-tests-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(directory);
        var main = new MainViewModel();
        try
        {
            var factory = Factory(main);
            var store = new WindowLayoutPresetStore(Path.Combine(directory, "layouts.json"));
            var vm = new WindowLayoutsViewModel(factory, main, store);
            factory.CloseDockable(factory.Tools.Single(t => t.Id == "NodeList"));
            Check(vm.Create("Editing") && store.Load().Selected == "Editing", "Named preset creation failed.");
            Check(!vm.Create("editing") && !vm.Create("../unsafe") && !vm.Create("Default"), "Unsafe/duplicate/protected names were accepted.");
            Check(vm.Apply("Default") && Walk(main.Layout).Any(t => t.Id == "NodeList"), "Default did not reopen panes.");
            Check(vm.Apply("Editing") && main.Layout.HiddenDockables!.Any(t => t.Id == "NodeList"), "Preset selection did not restore hidden pane.");
            factory.ShowTool("NodeList");
            Check(vm.SaveCurrent("Editing") && !store.Load().Presets[0].Layout.Hidden.Contains("NodeList"), "Preset update did not replace topology.");
            factory.CloseDockable(factory.Tools.Single(t => t.Id == "Curves"));
            Check(vm.SaveWorkspace(), "Last workspace save failed.");
            var startup = new MainViewModel();
            try
            {
                var startupVm = new WindowLayoutsViewModel(Factory(startup), startup, store);
                startupVm.RestoreWorkspace();
                Check(startupVm.ActivePreset == "Editing" && startup.Layout.HiddenDockables!.Any(t => t.Id == "Curves"),
                    "Startup did not restore selected preset and last workspace.");
            }
            finally { startup.DisposeStorageFiles(); }
            Check(vm.Delete("Editing") && store.Load().Presets.Count == 0 && !vm.Delete("Default"), "Preset deletion or Default protection failed.");
            File.WriteAllText(store.Path, "{bad json");
            var corrupt = new WindowLayoutsViewModel(factory, main, store);
            corrupt.RestoreWorkspace();
            Check(!string.IsNullOrWhiteSpace(corrupt.Status) && !corrupt.SaveWorkspace() &&
                  File.ReadAllText(store.Path) == "{bad json", "Corrupt settings crashed startup or were silently overwritten.");
            var failurePath = Path.Combine(directory, "blocked.json");
            Directory.CreateDirectory(failurePath);
            var failureVm = new WindowLayoutsViewModel(factory, main, new WindowLayoutPresetStore(failurePath));
            Check(!failureVm.Create("Blocked") && failureVm.ActivePreset == "Default" &&
                  failureVm.Choices.Count == 1 && !string.IsNullOrWhiteSpace(failureVm.Status) &&
                  !Directory.EnumerateFiles(directory, "*.pending").Any(), "I/O failure changed state or left staging files.");
            var invalid = new WindowLayoutSettings { Version = 2 };
            ExpectInvalid(() => store.Save(invalid));
            var excessive = new WindowLayoutSettings
            {
                Presets = Enumerable.Range(0, 33).Select(i => new WindowLayoutPreset
                    { Name = $"Preset {i}", Layout = factory.DefaultLayout }).ToList()
            };
            ExpectInvalid(() => store.Save(excessive));
            var duplicate = factory.CaptureLayout();
            duplicate.Hidden.Add("NodeList");
            ExpectInvalid(() => WindowLayoutPresetStore.ValidateSnapshot(duplicate));
            var unknown = factory.CaptureLayout();
            unknown.Hidden.Add("UnknownPane");
            ExpectInvalid(() => WindowLayoutPresetStore.ValidateSnapshot(unknown));
        }
        finally
        {
            main.DisposeStorageFiles();
            Directory.Delete(directory, recursive: true);
        }
    }

    private static void VerifyHostedWindowReopening()
    {
        var main = new MainViewModel();
        var window = new MainWindow { DataContext = main, Width = 1100, Height = 750 };
        var factory = Factory(main);
        window.Show();
        Dispatcher.UIThread.RunJobs();
        try
        {
            var document = main.ActiveDocument;
            var tools = factory.Tools.ToArray();
            factory.ApplyLayout(factory.DefaultLayout);
            var sprite = tools.OfType<SpriteEditorPaneViewModel>().Single();
            var timeline = tools.Single(tool => tool.Id == "Timeline");
            Check(factory.ShowTool(sprite.Id), "Sprite editor did not open.");
            Dispatcher.UIThread.RunJobs();
            var spriteHost = factory.FindRoot(sprite)?.Window?.Host as Window;
            spriteHost?.UpdateLayout();
            var spriteView = spriteHost?.GetVisualDescendants().OfType<SpriteEditorView>().SingleOrDefault();
            Check(spriteView is { Bounds.Width: > 700, Bounds.Height: > 400 },
                $"Sprite editor did not have a usable viewport: host={spriteHost?.Bounds}, view={spriteView?.Bounds}.");
            var editor = sprite.Editor;
            factory.MoveDockable((IDock)sprite.Owner!, (IDock)timeline.Owner!, sprite, timeline);
            Check(factory.ShowTool(sprite.Id), "Redocked sprite editor did not reopen.");
            Dispatcher.UIThread.RunJobs();
            Check(factory.FindRoot(sprite) == main.Layout && ReferenceEquals(sprite.Editor, editor),
                "Redocking the sprite editor lost its authoring state or returned it to a floating window.");
            var spriteLayout = factory.CaptureLayout();
            factory.ApplyLayout(factory.DefaultLayout);
            factory.ApplyLayout(spriteLayout);
            Check(factory.FindRoot(sprite) == main.Layout && ReferenceEquals(sprite.Editor, editor),
                "A saved sprite dock location did not survive restoring the preset.");
            factory.ApplyLayout(factory.DefaultLayout);
            foreach (var tool in tools)
            {
                factory.CloseDockable(tool);
            }
            factory.ApplyLayout(factory.CaptureLayout());
            var nodeListItem = window.FindControl<MenuItem>("WindowMenu")!.Items.OfType<MenuItem>()
                .Single(item => item.Tag is "NodeList");
            nodeListItem.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
            Check(window.GetVisualDescendants().OfType<NodeCatalogView>().Any(view => view.IsVisible && view.Bounds.Width > 20),
                "WINDOW > Node List did not show a usable pane after all tool docks collapsed.");
            factory.ApplyLayout(factory.DefaultLayout);
            var floatingTool = tools.Single(t => t.Id == "EngineConnection");
            factory.FloatDockable(floatingTool);
            Dispatcher.UIThread.RunJobs();
            var floatingWindow = main.Layout.Windows!.Single(w => Walk(w.Layout!).Contains(floatingTool));
            Check(floatingWindow.Host is not null, "Native floating tool window did not get a host.");
            var snapshot = factory.CaptureLayout();
            factory.ApplyLayout(factory.DefaultLayout);
            factory.ApplyLayout(snapshot);
            Dispatcher.UIThread.RunJobs();
            Check(main.Layout.Windows!.Single(w => Walk(w.Layout!).Contains(floatingTool)).Host is not null,
                "Restored floating tool window did not get a host.");
            factory.CloseDockable(floatingTool);
            Check(factory.ShowTool(floatingTool.Id), "Closing a floating tool made it impossible to reopen.");
            factory.ApplyLayout(factory.DefaultLayout);
            var historyTool = tools.Single(t => t.Id == "History");
            factory.PinDockable(historyTool);
            factory.ShowTool(historyTool.Id);
            factory.CloseDockable(historyTool);
            Check(factory.ShowTool(historyTool.Id), "Closing a pinned tool made it impossible to reopen.");
            Check(ReferenceEquals(main.ActiveDocument, document), "Hosted layout operations changed the active graph.");
            factory.ApplyLayout(factory.DefaultLayout);
            factory.FloatDockable(document!);
            Dispatcher.UIThread.RunJobs();
            var documentWindow = main.Layout.Windows!.Single(w => Walk(w.Layout!).Contains(document!));
            var documentHost = documentWindow.Host;
            var documentLayout = factory.CaptureLayout();
            factory.ApplyLayout(documentLayout);
            factory.ApplyLayout(factory.DefaultLayout);
            Dispatcher.UIThread.RunJobs();
            Check(main.Layout.Windows!.Contains(documentWindow) && ReferenceEquals(documentWindow.Host, documentHost) &&
                  documentHost is Window { IsVisible: true }, "Preset switching recreated or closed the floating document host.");
        }
        finally
        {
            factory.ApplyLayout(factory.DefaultLayout);
            foreach (var floating in main.Layout.Windows?.ToArray() ?? []) floating.Host?.Exit();
            window.Close();
            main.DisposeStorageFiles();
        }
    }

    private static void ExpectInvalid(Action action)
    {
        try { action(); }
        catch (InvalidDataException) { return; }
        throw new InvalidOperationException("Invalid preset data was accepted.");
    }

    /// <summary>#478: beside the playback tools nothing was left for the status texts.</summary>
    private static void VerifyStatusLine()
    {
        var localization = LocalizationService.Shared;
        var language = localization.SelectedLanguage;
        var main = new MainViewModel();
        var window = new MainWindow { DataContext = main, Width = 1440, Height = 900 };
        window.Show();
        try
        {
            main.WindowLayouts.Create("Status line");
            foreach (var width in new[] { 1440, 1100 })
            {
                foreach (var id in new[] { "en", "ja" })
                {
                    localization.SelectedLanguage = localization.Languages.Single(l => l.Id == id);
                    window.Width = width;
                    Dispatcher.UIThread.RunJobs();
                    window.UpdateLayout();
                    var connection = window.FindControl<Button>("PreviewConnectionsButton")!.Content as string;
                    Check(connection == localization.Get("Connections.Disconnected"), $"The status line stays in the language before: \"{connection}\" ({id}).");
                    foreach (var name in new[] { "FileStatusText", "WindowLayoutStatusText", "PreviewConnectionsButton" })
                    {
                        var control = window.FindControl<Control>(name)!;
                        var left = control.TranslatePoint(default, window)!.Value.X;
                        var words = (control as TextBlock)?.Text;
                        Check(control.IsEffectivelyVisible && control.Bounds.Width > 40 && left >= 0 && left + control.Bounds.Width <= window.Bounds.Width &&
                              words != "" && (control as TextBlock)?.TextLayout.TextLines.Any(line => line.HasCollapsed) != true,
                            $"{name} cannot be read in a window {width} wide ({id}): from {left:F0}, {control.Bounds.Width:F0} wide, \"{words}\".");
                    }
                }
            }
        }
        finally
        {
            localization.SelectedLanguage = language;
            window.Close();
            main.DisposeStorageFiles();
        }
    }

    private static void VerifyGeometryAndMenu()
    {
        var bounds = WindowLayoutGeometry.Clamp(new() { X = 15000, Y = -9000, Width = 3000, Height = 2000, Maximized = true },
            [new PixelRect(-1920, 0, 1920, 1080), new PixelRect(0, 0, 1280, 720)], 1.5);
        Check(bounds.X >= -1920 && bounds.X + bounds.Width * 1.5 <= 1280 &&
              bounds.Y >= 0 && bounds.Y + bounds.Height * 1.5 <= 1080 && bounds.Maximized,
            "Offscreen geometry did not clamp to current monitor work areas.");
        var main = new MainViewModel();
        try
        {
            var window = new MainWindow { DataContext = main };
            var menu = window.FindControl<MenuItem>("WindowMenu")!;
            var inspectors = window.FindControl<MenuItem>("InspectorsMenu")!;
            var slots = inspectors.Items.OfType<MenuItem>().ToArray();
            Check(menu.Items.Contains(inspectors) &&
                  // Localized labels ("Inspector 1" / "インスペクター 1") end with the slot number.
                  slots.Select((item, index) => item.Header?.ToString()?.EndsWith((index + 1).ToString(), StringComparison.Ordinal) == true).All(ok => ok) &&
                  slots.Select(item => item.Tag).SequenceEqual(new[] { "Properties", "Properties2", "Properties3", "Properties4" }),
                "The Window menu must group Inspector slots 1–4 in order.");
            Check(menu.Items.OfType<MenuItem>().Concat(slots).Select(m => m.Tag).OfType<string>().Order().SequenceEqual(
                WindowLayoutPresetStore.PaneIds.Order()), "WINDOW menu does not expose every stable dock pane.");
            slots[1].RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            Check(Walk(main.Layout).Any(tool => tool.Id == "Properties2"), "The Inspector submenu did not open its dock pane.");
            var manager = new WindowLayoutsWindow(main.WindowLayouts);
            Check(manager.FindControl<TextBox>("PresetName") is not null, "Preset manager did not load.");
        }
        finally { main.DisposeStorageFiles(); }
    }
}
