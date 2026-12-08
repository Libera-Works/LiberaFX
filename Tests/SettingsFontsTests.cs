using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Windows;

// Settings: Rider-style category list, search, Fonts page (editor and comment fonts) and per-comment overrides.
internal static class SettingsFontsTests
{
    public static void Run(string? captureDirectory = null)
    {
        var model = new MainViewModel();
        var settings = new SettingsWindow { DataContext = model };
        var text = LocalizationService.Shared;
        var resources = Application.Current!.Resources;
        try
        {
            settings.Show();
            Dispatcher.UIThread.RunJobs();
            var tabs = settings.FindControl<TabControl>("SettingsTabs")!;
            Require(tabs.TabStripPlacement == Avalonia.Controls.Dock.Left, "Settings categories are listed on the left.");
            var pages = tabs.Items.OfType<TabItem>().ToArray();
            var fonts = pages.Single(page => Equals(page.Header, text.Get("Editor.Fonts")));
            var plugins = pages.Single(page => page.Classes.Contains("settings-group"));
            Require(!plugins.IsEnabled && pages.Count(page => page.Classes.Contains("settings-child")) == 2,
                "Plugins is a group label above Inspectors and Extensions.");
            Require(pages.Any(page => Equals(page.Header, text.Get("History.Settings"))),
                "History is a top-level category.");

            tabs.SelectedItem = fonts;
            Dispatcher.UIThread.RunJobs();
            Capture(settings, captureDirectory, "settings-fonts");
            model.SelectedFontSize = 18;
            Dispatcher.UIThread.RunJobs();
            Require(Equals(resources["EditorBodyFontSize"], 18d) && Equals(resources["EditorTitleFontSize"], 20d) &&
                Equals(resources["EditorTinyFontSize"], 14d) && settings.FontSize == 18,
                "The editor font size drives the body/title/tiny size resources and the windows.");
            var family = model.FontFamilies.Skip(1).FirstOrDefault();
            if (family is not null)
            {
                model.SelectedFontFamily = family;
                Dispatcher.UIThread.RunJobs();
                Require(resources["EditorFontFamily"] is FontFamily applied && applied.Name == family &&
                    settings.FontFamily.Name == family && resources["EditorCommentFontFamily"] is FontFamily comment && comment.Name == family,
                    "The editor font applies to windows and is the comment default.");
            }
            model.SelectedCommentFontSize = 21;
            Dispatcher.UIThread.RunJobs();
            Require(Equals(resources["EditorCommentFontSize"], 21d), "The comment font size is a resource.");
            VerifyCommentOverride();

            settings.FindControl<TextBox>("SettingsSearchBox")!.Text = text.Get("Editor.CommentFont");
            Dispatcher.UIThread.RunJobs();
            Require(fonts.IsVisible && ReferenceEquals(tabs.SelectedItem, fonts) &&
                pages.Where(page => !ReferenceEquals(page, fonts)).All(page => !page.IsVisible),
                "Search keeps only categories whose page mentions the query.");
            settings.FindControl<TextBox>("SettingsSearchBox")!.Text = text.Get("Extensions.Title");
            Dispatcher.UIThread.RunJobs();
            Require(plugins.IsVisible && !fonts.IsVisible, "A group label stays while one of its pages matches.");
            settings.FindControl<TextBox>("SettingsSearchBox")!.Text = "";
            Dispatcher.UIThread.RunJobs();
            Require(pages.All(page => page.IsVisible), "Clearing the search shows every category.");

            tabs.SelectedItem = fonts;
            Dispatcher.UIThread.RunJobs();
            Capture(settings, captureDirectory, "settings-fonts-large");
            model.ResetFonts();
            Dispatcher.UIThread.RunJobs();
            Require(model.SelectedFontSize == ThemeSettings.DefaultFontSize && model.SelectedFontFamily == "" &&
                Equals(resources["EditorBodyFontSize"], ThemeSettings.DefaultFontSize), "Reset restores the default fonts.");
        }
        finally
        {
            model.ResetFonts();
            if (settings.IsVisible) settings.Close();
            model.DisposeStorageFiles();
        }
        Console.WriteLine("Settings categories, search, editor/comment fonts and per-comment font overrides passed.");
    }

    private static void VerifyCommentOverride()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var comment = graph.CreateNode(GraphNodeKind.Comment, 80, 80);
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 900, Height = 600, Content = view };
        window.Show();
        try
        {
            Dispatcher.UIThread.RunJobs();
            var node = view.GetVisualDescendants().OfType<GraphNodeView>().Single(item => item.DataContext == comment);
            var source = node.FindControl<TextBox>("CommentSource")!;
            Require(source.FontSize == 21, "A comment without its own size uses the Settings comment size.");
            graph.SetParameter(comment, "fontSize", System.Text.Json.JsonSerializer.SerializeToElement(30d));
            graph.SetParameter(comment, "fontFamily", System.Text.Json.JsonSerializer.SerializeToElement("Courier New"));
            Dispatcher.UIThread.RunJobs();
            Require(source.FontSize == 30 && source.FontFamily.Name == "Courier New", "A comment's own font and size win.");
            graph.SetParameter(comment, "fontSize", System.Text.Json.JsonSerializer.SerializeToElement(0d));
            graph.SetParameter(comment, "fontFamily", System.Text.Json.JsonSerializer.SerializeToElement(""));
            Dispatcher.UIThread.RunJobs();
            Require(source.FontSize == 21 && Equals(source.FontFamily, Application.Current!.Resources["EditorCommentFontFamily"]),
                "Clearing a comment's font returns to the Settings comment font.");
        }
        finally { window.Close(); }
    }

    private static void Capture(Window window, string? directory, string name)
    {
        if (directory is null) return;
        Directory.CreateDirectory(directory);
        window.UpdateLayout();
        using var bitmap = new RenderTargetBitmap(new PixelSize(
            (int)Math.Ceiling(window.Bounds.Width), (int)Math.Ceiling(window.Bounds.Height)));
        bitmap.Render(window);
        bitmap.Save(Path.Combine(directory, name + ".png"));
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
