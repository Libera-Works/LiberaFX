using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

// #391 (docs/design/target-renderers.md §3): the project's choice of renderers: the file, the settings page, the card of an effect and MCP.
internal static class TargetRendererTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Target renderers: " + message);
    }

    private static string[] Ids(IEnumerable<TargetRenderer> list) => [.. list.Select(entry => entry.Id)];

    public static void Run(string? captureDirectory = null)
    {
        var root = Path.Combine(AppDataDirectory.Root, "target-renderer-tests");
        if (Directory.Exists(root)) Directory.Delete(root, true);
        try
        {
            SavedList(root);
            NewAndExistingProjects(root);
            Interface(root, captureDirectory);
            FeaturesNobodyChecked();
        }
        finally
        {
            TargetRenderers.Current = [];
            if (Directory.Exists(root)) Directory.Delete(root, true);
        }
        Console.WriteLine("Target renderer tests passed.");
    }

    private static void SavedList(string root)
    {
        Directory.CreateDirectory(root);
        var path = Path.Combine(root, "list.lfxsettings");
        ProjectSettings With(params string[] ids) => ProjectSettings.Empty with { TargetRenderers = [.. ids.Select(id => new TargetRenderer(id))] };
        ProjectSettingsFile.Save(path, With("Godot/forwardPlus", "Atelier/tuna"));
        Require(Ids(ProjectSettingsFile.Load(path).EffectiveTargetRenderers).SequenceEqual(["Godot/forwardPlus", "Atelier/tuna"]), "the list does not come back.");
        using (var saved = JsonDocument.Parse(File.ReadAllText(path)))
            Require(saved.RootElement.GetProperty("targetRenderers")[0].GetProperty("id").GetString() == "Godot/forwardPlus", "an entry is an object with an id.");
        ProjectSettingsFile.Save(path, With());
        Require(!File.ReadAllText(path).Contains("targetRenderers", StringComparison.Ordinal), "a project that checks nothing has no new field.");
        foreach (var (bad, word) in new (ProjectSettings, string)[]
        {
            (With("Godot"), "'Godot'"), (With("Godot/a/b"), "Godot/a/b"), (With("Godot/for ward"), "for ward"), (With("/urp"), "/urp"),
            (With("Unity/urp", "Unity/urp"), "twice"),
            (ProjectSettings.Empty with { TargetRenderers = [new("Unity/urp", 0)] }, "1 (minimal), 2 (reduced) or 3 (full), not 0"), (ProjectSettings.Empty with { TargetRenderers = [new("Unity/urp", 4)] }, "not 4"), (With([null!]), "is not a renderer"),
            (With([.. Enumerable.Range(0, 257).Select(index => $"Made/r{index}")]), "at most 256")
        })
        {
            var message = "";
            try { ProjectSettingsFile.Save(Path.Combine(root, "bad.lfxsettings"), bad); }
            catch (InvalidDataException ex) { message = ex.Message; }
            Require(message.Contains(word, StringComparison.Ordinal), $"must refuse and say '{word}': {message}");
        }
        File.WriteAllText(path, """{ "version": 1, "targetRenderers": [{ "id": "urp" }] }""");
        try { _ = ProjectSettingsFile.Load(path); throw new InvalidOperationException("Target renderers: a file with a wrong id was read."); }
        catch (InvalidDataException) { }
    }

    private static void NewAndExistingProjects(string root)
    {
        // A user who never saved a project setting: nothing is checked after the update.
        var profiles = new TeamProfilesService(Path.Combine(root, "alice", "team-profiles.json"));
        Require(profiles.Active.Settings.EffectiveTargetRenderers.Count == 0 && TargetRenderers.Current.Count == 0, "a project that exists starts with nothing checked.");
        // An existing file without the field: the same.
        var old = Path.Combine(root, "old.lfxsettings");
        File.WriteAllText(old, """{ "version": 1, "owner": "studio" }""");
        Require(profiles.SetProjectSettingsFile(profiles.Active.Id, old) && TargetRenderers.Current.Count == 0, "an existing file starts with nothing checked.");
        // A file that does not exist yet is a new project: the usual renderer of each engine.
        var path = Path.Combine(root, "share", "castle.lfxsettings");
        string[] usual = ["Unreal/deferred", "Unity/urp", "Godot/forwardPlus"];
        Require(profiles.SetProjectSettingsFile(profiles.Active.Id, path) && Ids(TargetRenderers.Current).SequenceEqual(usual) && !File.Exists(path),
            "a new project starts with the usual renderers: " + string.Join(", ", Ids(TargetRenderers.Current)));
        // Saving something else first writes them, so they are the same for everybody.
        Require(profiles.SaveOwner(profiles.Active.Id, "studio") && Ids(ProjectSettingsFile.Load(path).EffectiveTargetRenderers).SequenceEqual(usual), "the first save lost the start: " + profiles.Status);

        // Bob has the file open and adds one; Alice, who has not read it again, removes another. Both stay.
        var bob = new TeamProfilesService(Path.Combine(root, "bob", "team-profiles.json"));
        Require(bob.SetProjectSettingsFile(bob.Active.Id, path), bob.Status);
        Require(bob.SaveTargetRenderers(bob.Active.Id, list => [.. list, new("Atelier/tuna")]), bob.Status);
        Require(profiles.SaveTargetRenderers(profiles.Active.Id, list => [.. list.Where(entry => entry.Id != "Unity/urp")]), profiles.Status);
        Require(Ids(profiles.Active.Settings.EffectiveTargetRenderers).SequenceEqual(["Atelier/tuna", "Godot/forwardPlus", "Unreal/deferred"]),
            "two people's choices do not stay: " + string.Join(", ", Ids(profiles.Active.Settings.EffectiveTargetRenderers)));
        // Nothing checked is a choice too: the file exists now, so the start does not come back.
        Require(profiles.SaveTargetRenderers(profiles.Active.Id, _ => []) && profiles.ReloadProjectSettings() && TargetRenderers.Current.Count == 0, "unchecking everything did not stay.");
    }

    // An engine of one's own that says nothing about most features. Ours have an answer for all of them since each has run in an engine (#391).
    private static void FeaturesNobodyChecked()
    {
        var file = Path.Combine(AppDataDirectory.Root, "LiberaFx", "Engines", "kiln.json");
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        try
        {
            File.WriteAllText(file, """
                { "id": "Kiln", "displayName": "Kiln", "fileSuffix": "kiln", "bindingFormat": "kiln.v1",
                  "coordinates": { "axes": [1, 2, 3], "unitsPerMetre": 1 },
                  "renderers": [ { "id": "clay", "name": "Clay", "engineName": "CLAY", "featureLevel": 1, "features": { "cpuSprites": { "is": "yes", "from": "run" } } } ] }
                """);
            EngineTargets.Reset();
            var open = TargetRenderers.Choices([]).Single(choice => choice.Id == "Kiln/clay").NotChecked;
            Require(open.Count == EngineFeatures.All.Count - 1, $"{open.Count} features of Kiln are not checked, expected all but one.");
            var model = new MainViewModel();
            Require(One(McpRenderers(model), "Kiln/clay").GetProperty("notChecked").GetArrayLength() == open.Count, "MCP does not say what nobody checked.");
            var window = new SettingsWindow { DataContext = model };
            window.SelectPage("TargetRenderersTab");
            window.Show();
            Dispatcher.UIThread.RunJobs();
            var told = LocalizationService.Shared.Get("TargetRenderers.Settings.NotChecked", open.Count, EngineFeatures.All.Count);
            Require(window.FindControl<StackPanel>("TargetRendererRows")!.GetVisualDescendants().OfType<TextBlock>().Any(item => item.Text == told),
                "the number of features that nobody checked is not shown.");
            window.Close();
        }
        finally
        {
            File.Delete(file);
            EngineTargets.Reset();
        }
    }

    private static void Interface(string root, string? captureDirectory)
    {
        var model = new MainViewModel();
        var file = Path.Combine(root, "ui.lfxsettings");
        File.WriteAllText(file, """{ "version": 1, "targetRenderers": [{ "id": "Atelier/tuna" }] }""");
        var profiles = model.TeamProfiles;
        Require(profiles.SetProjectSettingsFile(profiles.Active.Id, file), profiles.Status);
        var opened = "";
        using var pane = new NodePropertiesPaneViewModel(new(model.Graph!)) { Profiles = profiles, OpenSettings = page => opened = page };
        var card = new Window { Content = new NodePropertiesView { DataContext = pane }, Width = 420, Height = 900 };
        card.Show();
        var window = new SettingsWindow { DataContext = model };
        window.SelectPage("TargetRenderersTab");
        window.Show();
        var text = LocalizationService.Shared;
        var language = model.Localization.SelectedLanguage;
        try
        {
            Dispatcher.UIThread.RunJobs();
            Require(window.FindControl<TabControl>("SettingsTabs")!.SelectedItem == window.FindControl<TabItem>("TargetRenderersTab"), "the settings do not open at the page.");
            var rows = window.FindControl<StackPanel>("TargetRendererRows")!;
            CheckBox[] Boxes() => [.. rows.GetVisualDescendants().OfType<CheckBox>()];
            string[] Shown() => [.. rows.GetVisualDescendants().OfType<TextBlock>().Select(item => item.Text ?? "")];
            void Click(string id, bool used)
            {
                var box = Boxes().Single(item => Equals(item.Tag, id));
                box.IsChecked = used;
                box.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                Dispatcher.UIThread.RunJobs();
            }
            string[] Saved() => Ids(ProjectSettingsFile.Load(file).EffectiveTargetRenderers);
            string Card() => card.GetVisualDescendants().OfType<TextBlock>().Single(item => item.Name == "TargetRenderersSummary").Text ?? "";

            Require(Boxes().Length == EngineTargets.Definitions.Sum(engine => engine.Renderers!.Count) + 1 && Boxes().Single(box => box.IsChecked == true).Tag is "Atelier/tuna",
                "every renderer has a box, and one that is not installed is shown.");
            Require(Shown().Contains(text.Get("TargetRenderers.Settings.NotInstalled")), "it does not say that it is not installed.");
            Require(Shown().Count(item => item == text.Get("EngineNote.compatibilityFallback")) == 2, "the note about the fallback is not beside its two renderers.");
            Require(Card() == text.Get("TargetRenderers.Card.OtherEngines"), "the card must say that nothing is checked for its engines: " + Card());

            Click("Godot/compatibility", true);
            Require(Saved().SequenceEqual(["Atelier/tuna", "Godot/compatibility"]) && Card() == text.Get("TargetRenderers.Card.CheckedFor", "Godot Compatibility"), "a click is not saved, or the card does not follow: " + Card());
            Require(Boxes().Single(box => Equals(box.Tag, "Godot/compatibility")).IsFocused, "the keyboard leaves the box.");
            // The level: the definition's until the project chooses another; choosing the definition's again leaves nothing in the file.
            ComboBox Level() => rows.GetVisualDescendants().OfType<ComboBox>().Single();
            int? SavedLevel() => ProjectSettingsFile.Load(file).EffectiveTargetRenderers.Single(entry => entry.Id == "Godot/compatibility").LiberaFeatureLevel;
            Require(Level().SelectedIndex == 0 && SavedLevel() is null && !File.ReadAllText(file).Contains("featureLevel", StringComparison.Ordinal), "a checked renderer does not start with its definition's level.");
            Level().SelectedIndex = 1;
            Dispatcher.UIThread.RunJobs();
            Require(SavedLevel() == 2 && Level().SelectedIndex == 1 && TargetRenderers.For(["Godot"]).Single().LiberaFeatureLevel == 2, "the project's level is not saved.");
            Level().SelectedIndex = 0;
            Dispatcher.UIThread.RunJobs();
            Require(SavedLevel() is null, "the definition's own level is written into the project.");
            Click("Atelier/tuna", false);
            Require(Saved().SequenceEqual(["Godot/compatibility"]) && Boxes().All(box => box.Tag is not "Atelier/tuna"), "one that is not installed cannot be removed.");
            model.Graph!.SetTargetEngine("Godot", false);
            Dispatcher.UIThread.RunJobs();
            Require(Card() == text.Get("TargetRenderers.Card.OtherEngines"), "the card does not follow the effect's engines: " + Card());
            model.Graph!.SetTargetEngine("Godot", true);

            Mcp(model, Saved);
            Require(Card() == text.Get("TargetRenderers.Card.None"), "the card must say that nothing is chosen: " + Card());
            card.GetVisualDescendants().OfType<Button>().Single(item => item.Name == "ChooseRenderersButton").Command!.Execute(null);
            Require(opened == "TargetRenderersTab", "the card's button does not open the page.");

            window.Close();
            window = new SettingsWindow { DataContext = model };
            window.SelectPage("TargetRenderersTab");
            window.Show();
            Require(window.FindControl<TextBlock>("TargetRenderersNone")!.IsVisible, "the page must say that nothing is chosen.");
            Require(profiles.SaveTargetRenderers(profiles.Active.Id, _ => [new("Atelier/tuna"), .. TargetRenderers.NewProject]), profiles.Status);
            window.Close();
            window = new SettingsWindow { DataContext = model };
            window.SelectPage("TargetRenderersTab");
            window.Show();
            foreach (var other in model.Localization.Languages)
            {
                model.Localization.SelectedLanguage = other;
                Dispatcher.UIThread.RunJobs();
                rows = window.FindControl<StackPanel>("TargetRendererRows")!;
                Require(Shown().Contains(text.Get("TargetRenderers.Settings.NotInstalled")) && Card().Contains("Unity URP"), $"the page and the card do not follow the language {other.Id}.");
                if (captureDirectory is null || !(other.Id.StartsWith("en") || other.Id.StartsWith("ja"))) continue;
                Directory.CreateDirectory(captureDirectory);
                card.GetVisualDescendants().OfType<Button>().Single(item => item.Name == "ChooseRenderersButton").BringIntoView();
                Dispatcher.UIThread.RunJobs();
                foreach (var (shown, name) in new (Window, string)[] { (window, "settings-target-renderers"), (card, "card-target-renderers") })
                {
                    shown.UpdateLayout();
                    using var bitmap = new RenderTargetBitmap(new PixelSize((int)shown.Bounds.Width, (int)shown.Bounds.Height));
                    bitmap.Render(shown);
                    bitmap.Save(Path.Combine(captureDirectory, $"{name}-{other.Id[..2]}.png"), PngBitmapEncoderOptions.Default);
                }
            }
        }
        finally
        {
            model.Localization.SelectedLanguage = language;
            window.Close();
            card.Close();
            model.DisposeStorageFiles();
        }
    }

    private static JsonElement McpRenderers(MainViewModel model, string? list = null)
    {
        var task = TargetRendererMcpTools.Renderers(model, list);
        while (!task.IsCompleted) Dispatcher.UIThread.RunJobs();
        return JsonDocument.Parse(task.GetAwaiter().GetResult()).RootElement.GetProperty("renderers");
    }

    private static JsonElement One(JsonElement list, string id) => list.EnumerateArray().Single(item => item.GetProperty("id").GetString() == id);

    private static void Mcp(MainViewModel model, Func<string[]> saved)
    {
        JsonElement Call(string? list = null) => McpRenderers(model, list);
        var compatibility = One(Call(), "Godot/compatibility");
        Require(compatibility.GetProperty("used").GetBoolean() && compatibility.GetProperty("installed").GetBoolean() &&
            compatibility.GetProperty("features").GetProperty("gpuParticles").GetString()!.StartsWith("no", StringComparison.Ordinal), "MCP does not say what a renderer can draw: " + compatibility);
        Require(!One(Call("Unity/urp, Unreal/mobile"), "Godot/compatibility").GetProperty("used").GetBoolean() && saved().SequenceEqual(["Unity/urp", "Unreal/mobile"]), "MCP does not save the list.");
        var moved = One(Call("Unity/urp=1, Unreal/mobile"), "Unity/urp");
        Require(moved.GetProperty("featureLevel").GetInt32() == 1 && moved.GetProperty("defaultFeatureLevel").GetInt32() == 3 && One(Call("Unity/urp"), "Unity/urp").GetProperty("featureLevel").GetInt32() == 1, "MCP does not set a level, or a list without one loses it.");
        try { Call("Unity/urp=4"); throw new InvalidOperationException("Target renderers: MCP saved level 4."); }
        catch (ModelContextProtocol.McpException error) { Require(error.Message.Contains("3 (full)", StringComparison.Ordinal), "the refusal does not help: " + error.Message); }
        try { Call("Unity/upr"); throw new InvalidOperationException("Target renderers: MCP saved a renderer that does not exist."); }
        catch (ModelContextProtocol.McpException error) { Require(error.Message.Contains("Unity/upr", StringComparison.Ordinal) && error.Message.Contains("Unity/urp", StringComparison.Ordinal), "the refusal does not help: " + error.Message); }
        Call("");
        Require(saved().Length == 0, "an empty list does not uncheck everything.");
    }
}
