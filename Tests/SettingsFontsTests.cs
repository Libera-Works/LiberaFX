using Avalonia;
using Avalonia.Controls;
using Avalonia.LogicalTree;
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

// Settings: Rider-style category list with the Project and Plugins groups, search, the fonts on the Appearance page and per-comment overrides.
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
            var fonts = settings.FindControl<TabItem>("AppearanceTab")!;
            Require(pages[0] == fonts && pages.All(page => !Equals(page.Header, text.Get("Editor.Fonts"))), "The fonts are a part of the Appearance page.");
            var project = settings.FindControl<TabItem>("ProjectGroup")!;
            var plugins = settings.FindControl<TabItem>("PluginsGroup")!;
            // The pages of this PC, then the active project's, then the plug-ins.
            string[] Under(TabItem group) => [.. pages.SkipWhile(page => page != group).Skip(1).TakeWhile(page => page.Classes.Contains("settings-child")).Select(page => page.Header?.ToString() ?? "")];
            string[] Titles(params string[] keys) => [.. keys.Select(key => text.Get(key))];
            Require(pages.Where(page => page.Classes.Contains("settings-group")).SequenceEqual([project, plugins]) && !project.IsEnabled && !plugins.IsEnabled,
                "Project and Plugins are group labels, not pages.");
            Require(pages.TakeWhile(page => page != project).All(page => !page.Classes.Contains("settings-child")), "The pages of this PC are in no group.");
            Require(Under(project).SequenceEqual(Titles("Editor.Projects", "RenderTarget.Settings.Title", "MaterialParameters.Settings.Title", "GlobalGameIo.Settings.Title", "PointSet.SharedNames.Title", "NodePacks.Settings.Title", "TargetRenderers.Settings.Title", "QualityLod.Settings.Title")),
                "The project's pages are under Project: " + string.Join(", ", Under(project)));
            Require(Under(plugins).SequenceEqual(Titles("Editor.Inspectors", "Extensions.Title")), "The plug-ins' pages are under Plugins: " + string.Join(", ", Under(plugins)));
            Require(pages.Any(page => Equals(page.Header, text.Get("History.Settings"))),
                "History is a top-level category.");

            tabs.SelectedItem = fonts;
            Dispatcher.UIThread.RunJobs();
            Pictures(settings, model, captureDirectory);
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
            Require(plugins.IsVisible && !project.IsVisible && !fonts.IsVisible, "A group label stays while one of its pages matches, and goes with the last one.");
            settings.FindControl<TextBox>("SettingsSearchBox")!.Text = text.Get("RenderTarget.Settings.Title");
            Dispatcher.UIThread.RunJobs();
            Require(project.IsVisible && !plugins.IsVisible && ReferenceEquals(tabs.SelectedItem, settings.FindControl<TabItem>("RenderTargetsTab")), "The same for Project.");
            foreach (var word in new[] { text.Get("Editor.Fonts"), text.Get("Editor.Fonts")[..^1].ToLowerInvariant() })
            {
                settings.FindControl<TextBox>("SettingsSearchBox")!.Text = word;
                Dispatcher.UIThread.RunJobs();
                Require(fonts.IsVisible && ReferenceEquals(tabs.SelectedItem, fonts), $"'{word}' finds the fonts on the Appearance page.");
            }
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
            var source = node.Part<TextBox>("CommentSource")!;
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

    // Every group and the long Appearance page, in both languages: the normal size, and the smallest one at the top and scrolled to the fonts.
    private static void Pictures(SettingsWindow settings, MainViewModel model, string? directory)
    {
        var tabs = settings.FindControl<TabControl>("SettingsTabs")!;
        var appearance = settings.FindControl<TabItem>("AppearanceTab")!;
        var page = (ScrollViewer)appearance.Content!;
        var language = model.Localization.SelectedLanguage;
        var (width, height) = (settings.Width, settings.Height);
        try
        {
            foreach (var id in new[] { "en", "ja" })
            {
                model.Localization.SelectedLanguage = model.Localization.Languages.Single(item => item.Id.StartsWith(id));
                foreach (var (tab, name) in new[] { (settings.FindControl<TabItem>("RenderTargetsTab")!, "settings-groups"), (appearance, "settings-appearance") })
                {
                    tabs.SelectedItem = tab;
                    Dispatcher.UIThread.RunJobs();
                    Capture(settings, directory, $"{name}-{id}");
                }
                FollowsLanguage(settings, model);
                (settings.Width, settings.Height) = (settings.MinWidth, settings.MinHeight);
                Dispatcher.UIThread.RunJobs();
                Require(page.Extent.Width <= page.Viewport.Width + 0.5, "At the smallest size nothing of the page is cut off at the side.");
                Capture(settings, directory, $"settings-appearance-small-{id}");
                page.Offset = new(0, page.Extent.Height);
                Dispatcher.UIThread.RunJobs();
                var reset = settings.GetVisualDescendants().OfType<Button>().Single(button => Equals(button.Content, LocalizationService.Shared.Get("Editor.ResetFonts")));
                var end = reset.TranslatePoint(new(0, reset.Bounds.Height), page)!.Value.Y;
                Require(end > 0 && end <= page.Viewport.Height, $"The end of the page can be reached at the smallest size ({end}, {page.Viewport.Height}).");
                Capture(settings, directory, $"settings-appearance-small-end-{id}");
                page.Offset = default;
                var targets = settings.FindControl<TabItem>("RenderTargetsTab")!;
                tabs.SelectedItem = targets;
                Dispatcher.UIThread.RunJobs();
                var list = settings.FindControl<StackPanel>("RenderTargetRows")!;
                Require(list.GetVisualDescendants().OfType<Control>().Where(item => item is TextBox or ComboBox or CheckBox or Button).All(item =>
                    item.TranslatePoint(new(item.Bounds.Width, 0), list)!.Value.X <= list.Bounds.Width + 0.5), "A slot's fields fit at the smallest size.");
                tabs.SelectedItem = appearance;
                (settings.Width, settings.Height) = (width, height);
                Dispatcher.UIThread.RunJobs();
            }
        }
        finally
        {
            model.Localization.SelectedLanguage = language;
            tabs.SelectedItem = appearance;
            Dispatcher.UIThread.RunJobs();
        }
    }

    // The window stays open while the language changes: the rows made in code follow, what is typed stays, and the saved values are the same.
    private static void FollowsLanguage(SettingsWindow settings, MainViewModel model)
    {
        var text = LocalizationService.Shared;
        settings.FindControl<TabControl>("SettingsTabs")!.SelectedItem = settings.FindControl<TabItem>("RenderTargetsTab");
        Dispatcher.UIThread.RunJobs();
        var rows = settings.FindControl<StackPanel>("RenderTargetRows")!;
        string[] shown = [.. rows.GetVisualDescendants().OfType<TextBlock>().Where(item => item.IsEffectivelyVisible).Select(item => item.Text ?? "")];
        foreach (var key in new[] { "Settings.Name", "Settings.Blend", "Settings.DepthTest", "Settings.Consumer", "Settings.Clear", "Settings.ClearMode", "Settings.ChannelLabel",
                     "Settings.Signed", "Settings.Remove", "Blend.Add", "ClearMode.EveryFrame", "Consumer.builtin:distortion-composite" })
            Require(shown.Contains(text.Get("RenderTarget." + key)) && text.Get("RenderTarget." + key) != "RenderTarget." + key, $"{key} is not shown in {text.SelectedLanguage.Id}: {string.Join(" | ", shown)}");
        foreach (var (name, key) in new[] { ("RenderTargetsProject", "RenderTarget"), ("MaterialParametersProject", "MaterialParameters"), ("GlobalGameIoProject", "GlobalGameIo"), ("NodePacksProject", "NodePacks"), ("TargetRenderersProject", "TargetRenderers"), ("QualityLevelsProject", "QualityLod") })
            Require(settings.FindControl<TextBlock>(name)!.Text == text.Get(key + ".Settings.Project", model.TeamProfiles.Active.Name), name + " follows the language.");
        Require(settings.FindControl<TextBlock>("SharedNamesProject")!.Text == text.Get("PointSet.SharedNames.Project", model.TeamProfiles.Active.Name), "The shared names follow the language.");
        Require(Equals(settings.GetLogicalDescendants().OfType<CheckBox>().Single(item => item.Name == "QualityTierUsed0").Content, text.Get("QualityLod.Settings.Used")), "So do the quality tiers.");

        var name1 = rows.GetVisualDescendants().OfType<TextBox>().First();
        var before = model.TeamProfiles.Active.EffectiveRenderTargetSlots;
        name1.Text = "Typed";
        var language = model.Localization.SelectedLanguage;
        model.Localization.SelectedLanguage = model.Localization.Languages.First(item => item != language);
        model.Localization.SelectedLanguage = language;
        Dispatcher.UIThread.RunJobs();
        Require(rows.GetVisualDescendants().OfType<TextBox>().First().Text == "Typed", "A change of the language keeps what is typed.");
        name1.Text = before[0].Name;
        settings.FindControl<Button>("SaveRenderTargetsButton")!.RaiseEvent(new Avalonia.Interactivity.RoutedEventArgs(Button.ClickEvent));
        Dispatcher.UIThread.RunJobs();
        Require(RenderTargets.SerializeSlots(model.TeamProfiles.Active.EffectiveRenderTargetSlots) == RenderTargets.SerializeSlots(before), "The saved values do not depend on the language.");
        settings.FindControl<TabControl>("SettingsTabs")!.SelectedItem = settings.FindControl<TabItem>("AppearanceTab");
        Dispatcher.UIThread.RunJobs();
    }

    private static void Capture(Window window, string? directory, string name)
    {
        if (directory is null) return;
        Directory.CreateDirectory(directory);
        window.UpdateLayout();
        using var bitmap = new RenderTargetBitmap(new PixelSize(
            (int)Math.Ceiling(window.Bounds.Width), (int)Math.Ceiling(window.Bounds.Height)));
        bitmap.Render(window);
        bitmap.Save(Path.Combine(directory, name + ".png"), Avalonia.Media.Imaging.PngBitmapEncoderOptions.Default);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
