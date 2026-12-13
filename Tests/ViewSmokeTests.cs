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
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

internal static class ViewSmokeTests
{
    public static void VerifyWindowLayoutViews()
    {
        VerifyAboutWindow();
        VerifyUpdateWindow();
        VerifyStartupSetupWindow();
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

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
