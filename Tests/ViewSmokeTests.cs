using System;
using System.IO;
using System.Linq;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Crash;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Timeline;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

internal static class ViewSmokeTests
{
    public static void VerifyWindowLayoutViews()
    {
        VerifyAboutWindow();
        VerifyUpdateWindow();
        VerifyStartupSetupWindow();
        VerifyColorEditorWindow();
        VerifyHelpWindow();
        VerifyUnsavedChangesWindow();
        VerifySplashWindow();
        VerifyPreviewViews();
    }

    public static void VerifyAboutWindow()
    {
        var about = new AboutWindow();
        try
        {
            about.Show();
            Dispatcher.UIThread.RunJobs();
            Require(about.IsVisible, "AboutWindow did not become visible.");
            var version = about.FindControl<TextBlock>("VersionText")?.Text;
            Require(!string.IsNullOrWhiteSpace(version), "AboutWindow version text was empty.");

            var closeButton = about.GetVisualDescendants().OfType<IconButton>().Single();
            closeButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Require(!about.IsVisible, "AboutWindow close button did not close the window.");
        }
        finally
        {
            if (about.IsVisible) about.Close();
        }
    }

    public static void VerifyUpdateWindow()
    {
        var settingsPath = Path.Combine(Path.GetTempPath(), $"libera-update-ui-{Guid.NewGuid():N}.json");
        var service = new AppUpdateService(settingsPath);
        var info = new AppUpdateInfo(
            "v99.0.0",
            "99.0.0",
            "Smoke test release notes",
            "https://example.invalid/releases/v99.0.0",
            null,
            null,
            false,
            true,
            false);

        UpdateWindow? first = null;
        UpdateWindow? second = null;
        try
        {
            first = new UpdateWindow(service, info);
            first.Show();
            Dispatcher.UIThread.RunJobs();
            Require(first.IsVisible, "UpdateWindow did not become visible.");
            Require(first.FindControl<TextBlock>("ReleaseNotesText")?.Text == "Smoke test release notes",
                "UpdateWindow did not render preloaded release notes.");

            var autoCheck = first.FindControl<CheckBox>("AutoCheckBox")!;
            autoCheck.IsChecked = false;
            Dispatcher.UIThread.RunJobs();
            Require(!service.AutoCheckUpdates, "UpdateWindow auto-check toggle did not update service.");

            var skipButton = first.FindControl<Button>("SkipButton")!;
            Require(skipButton.IsVisible && first.FindControl<Button>("UpdateButton")!.IsVisible,
                "UpdateWindow action buttons were not visible for an available update.");
            skipButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Require(service.SkippedVersion == "99.0.0" && !first.IsVisible,
                "UpdateWindow Skip button did not record skipped version and close.");

            second = new UpdateWindow(service, info);
            second.Show();
            Dispatcher.UIThread.RunJobs();
            var laterButton = second.FindControl<Button>("LaterButton")!;
            laterButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Require(!second.IsVisible, "UpdateWindow Later button did not close the window.");
        }
        finally
        {
            if (first?.IsVisible == true) first.Close();
            if (second?.IsVisible == true) second.Close();
            if (File.Exists(settingsPath)) File.Delete(settingsPath);
        }
    }

    public static void VerifyStartupSetupWindow()
    {
        var main = new MainViewModel();
        var originalLanguage = LocalizationService.Shared.SelectedLanguage;
        var originalScheme = main.SelectedColorScheme;
        using var drafts = new CrashDraftStore();
        var state = new StartupSetupState();
        var window = new StartupSetupWindow(main, state, drafts);
        try
        {
            window.Show();
            Dispatcher.UIThread.RunJobs();
            Require(window.IsVisible, "StartupSetupWindow did not become visible.");

            var languagePicker = window.FindControl<ComboBox>("LanguagePicker")!;
            var otherLanguage = main.Localization.Languages.FirstOrDefault(l => l.Id != originalLanguage.Id);
            if (otherLanguage is not null && languagePicker.IsEnabled)
            {
                languagePicker.SelectedItem = otherLanguage;
                Dispatcher.UIThread.RunJobs();
                Require(main.Localization.SelectedLanguage.Id == otherLanguage.Id,
                    "StartupSetupWindow language selection did not update localization.");
            }

            var schemePicker = window.FindControl<ComboBox>("ColorSchemePicker")!;
            var otherScheme = main.ColorSchemes.FirstOrDefault(s => !string.Equals(s, originalScheme, StringComparison.Ordinal));
            if (otherScheme is not null)
            {
                schemePicker.SelectedItem = otherScheme;
                Dispatcher.UIThread.RunJobs();
                Require(string.Equals(main.SelectedColorScheme, otherScheme, StringComparison.Ordinal),
                    "StartupSetupWindow color scheme selection did not update MainViewModel.");
            }

            var continueButton = window.FindControl<Button>("ContinueButton")!;
            continueButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Require(!window.IsVisible, "StartupSetupWindow Continue button did not close the window.");
        }
        finally
        {
            if (window.IsVisible) window.Close();
            LocalizationService.Shared.SelectedLanguage = originalLanguage;
            main.SelectedColorScheme = originalScheme;
            main.DisposeStorageFiles();
        }
    }

    public static void VerifyProblemsWindow()
    {
        static GraphNodeSnapshot MakeNode(GraphNodeKind kind)
        {
            var definition = GraphNodeDefinition.All.Single(item => item.Kind == kind);
            return new(Guid.NewGuid(), kind, definition.Name, 0, 0,
                definition.PortType, definition.PortCategory);
        }

        var vec2 = MakeNode(GraphNodeKind.FloatX2);
        var vec3 = MakeNode(GraphNodeKind.FloatX3);
        var add = MakeNode(GraphNodeKind.Add);
        var snapshot = new GraphSnapshot([vec2, vec3, add], [new(vec2.Id, add.Id, "a"), new(vec3.Id, add.Id, "b")]);

        var emptyHistory = new UndoRedoManager();
        var emptyWorkspace = new GraphWorkspaceViewModel(emptyHistory);
        var problemHistory = new UndoRedoManager();
        var problemWorkspace = new GraphWorkspaceViewModel(problemHistory);
        problemWorkspace.InitializeFromSnapshot(snapshot);
        Require(problemWorkspace.HasTypeProblems && problemWorkspace.TypeProblems.Count > 0,
            "Expected mismatched graph to report type problems.");

        var problemsView = new ProblemsWindow();
        var host = new Window { Width = 420, Height = 320, Content = problemsView };
        try
        {
            problemsView.DataContext = emptyWorkspace;
            host.Show();
            Dispatcher.UIThread.RunJobs();
            var emptyButtons = problemsView.GetVisualDescendants().OfType<Button>().ToArray();
            Require(emptyButtons.Length == 0, "ProblemsWindow should not show problem buttons when there are no problems.");

            problemsView.DataContext = problemWorkspace;
            Dispatcher.UIThread.RunJobs();
            var problemButton = problemsView.GetVisualDescendants().OfType<Button>().FirstOrDefault();
            Require(problemButton is not null, "ProblemsWindow did not render any problem button.");
            Require(problemButton!.Command is not null && problemButton.Command.CanExecute(problemButton.CommandParameter),
                "ProblemsWindow problem button command was not bound or executable.");
            problemButton.Command!.Execute(problemButton.CommandParameter);
            Dispatcher.UIThread.RunJobs();
            Require(problemWorkspace.SelectedNode?.Id == add.Id,
                "Clicking a problem button in ProblemsWindow did not select the problem node.");
        }
        finally
        {
            if (host.IsVisible) host.Close();
        }
    }

    public static void VerifyOutlinerView()
    {
        var main = new MainViewModel();
        var outlinerVm = new OutlinerViewModel(main.ActiveGraphProvider, main.PreviewVisibility);
        var outlinerView = new OutlinerView { DataContext = outlinerVm };
        var host = new Window { Width = 360, Height = 480, Content = outlinerView };
        try
        {
            host.Show();
            Dispatcher.UIThread.RunJobs();
            Require(outlinerVm.Nodes.Count > 0, "OutlinerView did not populate nodes from the starter graph.");

            var renderOnlyToggle = outlinerView.GetVisualDescendants()
                .OfType<ToggleButton>()
                .First(toggle => toggle.Content is not null);
            renderOnlyToggle.IsChecked = true;
            Dispatcher.UIThread.RunJobs();
            Require(outlinerVm.ShowOnlyRenderNodes, "OutlinerView render-only toggle did not update ViewModel.");
            renderOnlyToggle.IsChecked = false;
            Dispatcher.UIThread.RunJobs();

            var searchBox = outlinerView.GetVisualDescendants().OfType<TextBox>().Single();
            var firstNodeName = outlinerVm.Nodes[0].Name;
            searchBox.Text = firstNodeName;
            Dispatcher.UIThread.RunJobs();
            Require(outlinerVm.Nodes.Count >= 1, "OutlinerView search filtered out the matching node.");
            searchBox.Text = string.Empty;
            Dispatcher.UIThread.RunJobs();

            var tree = outlinerView.GetVisualDescendants().OfType<TreeView>().Single();
            tree.SelectedItem = outlinerVm.Nodes[0];
            Dispatcher.UIThread.RunJobs();
            Require(outlinerVm.SelectedNode == outlinerVm.Nodes[0],
                "Selecting an item in OutlinerView TreeView did not update SelectedNode.");
        }
        finally
        {
            if (host.IsVisible) host.Close();
            main.DisposeStorageFiles();
        }
    }

    public static void VerifyColorEditorWindow()
    {
        var first = new ColorEditorWindow(new RgbaColor(0.2, 0.4, 0.8, 1.0));
        var second = new ColorEditorWindow(new RgbaColor(0.9, 0.3, 0.1, 1.0));
        try
        {
            first.Show();
            Dispatcher.UIThread.RunJobs();
            Require(first.IsVisible, "ColorEditorWindow did not become visible.");
            Require(first.FindControl<UeColorPickerView>("Picker") is not null
                && first.GetVisualDescendants().OfType<UeColorWheel>().Any()
                && first.FindControl<ColorSwatch>("CurrentSwatch") is not null,
                "ColorEditorWindow did not construct UeColorPickerView, UeColorWheel, and ColorSwatch.");

            var addFavorite = first.GetVisualDescendants().OfType<IconButton>().First(b => b.Icon.ToString() == "Add");
            addFavorite.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();

            var cancelButton = first.GetVisualDescendants().OfType<Button>()
                .First(b => b.MinWidth == 80 && !b.IsDefault);
            cancelButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Require(!first.IsVisible, "ColorEditorWindow Cancel button did not close the window.");

            second.Show();
            Dispatcher.UIThread.RunJobs();
            var acceptButton = second.GetVisualDescendants().OfType<Button>().First(b => b.IsDefault);
            acceptButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Require(!second.IsVisible, "ColorEditorWindow OK button did not close the window.");
        }
        finally
        {
            if (first.IsVisible) first.Close();
            if (second.IsVisible) second.Close();
        }
    }

    public static void VerifyHelpWindow()
    {
        var help = new HelpWindow();
        try
        {
            help.Show();
            Dispatcher.UIThread.RunJobs();
            Require(help.IsVisible, "HelpWindow did not become visible.");
            var closeButton = help.GetVisualDescendants().OfType<IconButton>().Single();
            closeButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Require(!help.IsVisible, "HelpWindow Close button did not close the window.");
        }
        finally
        {
            if (help.IsVisible) help.Close();
        }
    }

    public static void VerifyUnsavedChangesWindow()
    {
        var first = new UnsavedChangesWindow();
        var second = new UnsavedChangesWindow();
        try
        {
            first.Show();
            Dispatcher.UIThread.RunJobs();
            Require(first.IsVisible, "UnsavedChangesWindow did not become visible.");
            var cancelButton = first.GetVisualDescendants().OfType<Button>().First(b => b.IsCancel);
            cancelButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Require(!first.IsVisible, "UnsavedChangesWindow Cancel button did not close the window.");

            second.Show();
            Dispatcher.UIThread.RunJobs();
            var discardButton = second.GetVisualDescendants().OfType<Button>()
                .First(b => !b.IsDefault && !b.IsCancel);
            discardButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
            Require(!second.IsVisible, "UnsavedChangesWindow Discard button did not close the window.");
            _ = UnsavedChangesChoice.Cancel;
        }
        finally
        {
            if (first.IsVisible) first.Close();
            if (second.IsVisible) second.Close();
        }
    }

    public static void VerifySplashWindow()
    {
        var splash = new SplashWindow();
        try
        {
            splash.Show();
            Dispatcher.UIThread.RunJobs();
            Require(splash.IsVisible && splash.GetVisualDescendants().OfType<SplashArtwork>().Any(),
                "SplashWindow did not display SplashArtwork.");
        }
        finally
        {
            if (splash.IsVisible) splash.Close();
        }
    }

    public static void VerifyPreviewViews()
    {
        var main = new MainViewModel();
        var pane = new PreviewPaneView { DataContext = new PreviewPaneViewModel(main) };
        var paneHost = new Window { Width = 380, Height = 520, Content = pane };
        var connections = new PreviewConnectionsWindow { DataContext = main };
        var connHost = new Window { Width = 640, Height = 480, Content = connections };
        try
        {
            paneHost.Show();
            Dispatcher.UIThread.RunJobs();
            var debugDrawCheck = pane.GetVisualDescendants().OfType<CheckBox>().First();
            var initial = main.IncludePreviewDebugDraw;
            debugDrawCheck.IsChecked = !initial;
            Dispatcher.UIThread.RunJobs();
            Require(main.IncludePreviewDebugDraw != initial, "PreviewPaneView checkbox did not update IncludePreviewDebugDraw.");

            connHost.Show();
            Dispatcher.UIThread.RunJobs();
            var reconnect = connections.FindControl<IconButton>("ReconnectButton")!;
            reconnect.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Dispatcher.UIThread.RunJobs();
        }
        finally
        {
            if (connHost.IsVisible) connHost.Close();
            if (paneHost.IsVisible) paneHost.Close();
            main.DisposeStorageFiles();
        }
    }

    public static void VerifyHistoryView()
    {
        var main = new MainViewModel();
        var factory = (DockFactory)main.Layout!.Factory!;
        var historyVm = factory.Tools.OfType<HistoryPaneViewModel>().First();
        var view = new HistoryView { DataContext = historyVm };
        var host = new Window { Width = 380, Height = 480, Content = view };
        try
        {
            host.Show();
            Dispatcher.UIThread.RunJobs();
            var pinButton = view.GetVisualDescendants().OfType<IconButton>().First(b => b.Icon.ToString() == "Pin");
            Require(pinButton.Command is not null && pinButton.Command.CanExecute(pinButton.CommandParameter),
                "HistoryView pin button command was not executable.");
            pinButton.Command!.Execute(pinButton.CommandParameter);
            Dispatcher.UIThread.RunJobs();
            Require(historyVm.HasPinnedEntries, "HistoryView pin button did not pin the current entry.");

            var unpinButton = view.GetVisualDescendants().OfType<IconButton>().First(b => b.Icon.ToString() == "Close");
            unpinButton.Command!.Execute(unpinButton.CommandParameter);
            Dispatcher.UIThread.RunJobs();
            Require(!historyVm.HasPinnedEntries, "HistoryView unpin button did not unpin the entry.");
        }
        finally
        {
            if (host.IsVisible) host.Close();
            main.DisposeStorageFiles();
        }
    }

    public static void VerifyTagPickerView()
    {
        var applied = new List<string>();
        var vm = new TagPickerViewModel(LiberaTagRegistry.Empty, ["Fx.Fire"], tags =>
        {
            applied.Clear();
            applied.AddRange(tags);
        });
        var view = new TagPickerView { DataContext = vm };
        var host = new Window { Width = 340, Height = 440, Content = view };
        try
        {
            host.Show();
            Dispatcher.UIThread.RunJobs();
            var textBoxes = view.GetVisualDescendants().OfType<TextBox>().ToArray();
            Require(textBoxes.Length == 2, "TagPickerView expected search and add-tag TextBoxes.");
            textBoxes[0].Text = "Fire";
            Dispatcher.UIThread.RunJobs();
            textBoxes[0].Text = string.Empty;
            Dispatcher.UIThread.RunJobs();

            var addButton = view.GetVisualDescendants().OfType<Button>().Last();
            Require(addButton.Command is not null, "TagPickerView AddTag button command was null.");
        }
        finally
        {
            if (host.IsVisible) host.Close();
        }
    }

    public static void VerifyParticleTopologyEditorView()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(ParticleSamples.CreateAuthored("CpuRibbonGlow"));
        var cpuNode = graph.Nodes.First(n => ParticleTopology.IsContainer(n.Definition.Kind));
        var view = new ParticleTopologyEditorView(graph, cpuNode.Id);
        var host = new Window { Width = 420, Height = 360, Content = view };
        try
        {
            host.Show();
            Dispatcher.UIThread.RunJobs();
            var topologyCombo = view.GetVisualDescendants().OfType<ComboBox>().FirstOrDefault(c => c.Name == "TopologyMode");
            Require(topologyCombo is not null && topologyCombo.ItemCount > 0,
                "ParticleTopologyEditorView did not render TopologyMode ComboBox.");
        }
        finally
        {
            if (host.IsVisible) host.Close();
        }
    }

    public static void VerifyTimelineViews()
    {
        var playback = new EditorPlayback();
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var provider = new ActiveGraphProvider(graph);
        var curveVm = new CurveEditorViewModel(provider, playback);
        var transport = new PlaybackTransport { DataContext = playback, ShowFrameTools = true };
        var colorBar = new CurveColorBar { DataContext = curveVm, Height = 16 };
        var panel = new StackPanel { Children = { transport, colorBar } };
        var host = new Window { Width = 800, Height = 200, Content = panel };
        try
        {
            host.Show();
            Dispatcher.UIThread.RunJobs();
            var stopButton = transport.GetVisualDescendants().OfType<IconButton>().First(b => b.Icon.ToString() == "Stop");
            stopButton.Command!.Execute(stopButton.CommandParameter);
            Dispatcher.UIThread.RunJobs();
        }
        finally
        {
            if (host.IsVisible) host.Close();
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
