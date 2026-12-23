using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Dependencies;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

// #218: the editor's side of shared Point Set names (#201): Settings ▸ Project ▸ Shared Names adds, renames, groups and deletes,
// and an External Points card picks a name from the list (--shared-names-ui [capture folder]).
internal static class SharedPointNameUiTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Shared names of the editor: " + message);
    }

    private static string T(string key, params object[] values) => LocalizationService.Shared.Get("PointSet.SharedNames." + key, values);
    private static IReadOnlyList<SharedPointName> List => SharedPointNames.Current;
    private static SharedPointName Entry(string name) => SharedPointNames.FindName(name) ?? throw new InvalidOperationException("Shared names of the editor: no " + name);

    public static void Run(string? captures)
    {
        Edits();
        var folder = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT") ?? Path.GetTempPath(), "shared-names-ui-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(folder);
        var main = new MainViewModel();
        try
        {
            Require(main.TeamProfiles.SetProjectSettingsFile(main.TeamProfiles.Active.Id, Path.Combine(folder, "project.lfxsettings")), "a settings file: " + main.TeamProfiles.Status);
            Settings(main, captures);
        }
        finally
        {
            main.DisposeStorageFiles();
            SharedPointNames.ResetCurrent();
            Directory.Delete(folder, true);
        }
        Console.WriteLine("PASS shared Point Set names of the editor");
    }

    private static void Edits()
    {
        SharedPointName a = new(Guid.NewGuid(), "A/P", []), b = new(Guid.NewGuid(), "B/P", []), c = new(Guid.NewGuid(), "C/P", []);
        SharedPointName ab = new(Guid.NewGuid(), "AB", [], [a.Id, b.Id]);
        SharedPointName[] list = [a, b, c, ab];
        var heat = SharedPointNames.ParseAttributes("Heat");
        var changed = SharedPointNames.WithAttributes(list, ab.Id, heat);
        SharedPointNames.Validate(changed);
        Require(changed.Count(item => item.Attributes.Count == 1) == 3 && changed[2].Attributes.Count == 0, "the attributes of a group go to its names, and to no other");
        try { SharedPointNames.Without(list, a.Id); Require(false, "a name in a group cannot go"); }
        catch (InvalidDataException ex) { Require(ex.Message.Contains("AB"), "the group is named: " + ex.Message); }
        Require(SharedPointNames.Without(list, ab.Id).Count == 3, "a group can go");
    }

    private static void Settings(MainViewModel main, string? captures)
    {
        var settings = new SettingsWindow { DataContext = main, Width = 1180, Height = 860 };
        try
        {
            settings.Show();
            settings.FindControl<TabControl>("SettingsTabs")!.SelectedItem = settings.FindControl<TabItem>("SharedNamesTab");
            Jobs(settings);
            string? Told() => settings.FindControl<TextBlock>("SharedNameError")!.Text;
            TextBox Box(string name) => settings.FindControl<TextBox>(name)!;
            WrapPanel Row(string name) => settings.FindControl<StackPanel>("SharedNameRows")!.Children.OfType<WrapPanel>().Single(row => row.Tag is SharedPointName entry && entry.Name == name);
            void Type(string row, int field, string text)
            {
                var box = Row(row).Children.OfType<TextBox>().ElementAt(field);
                box.Text = text;
                box.RaiseEvent(new KeyEventArgs { RoutedEvent = InputElement.KeyDownEvent, Key = Key.Enter });
                Jobs(settings);
            }
            void Add(string name, string attributes)
            {
                Box("SharedNameName").Text = name;
                Box("SharedNameAttributes").Text = attributes;
                Click(settings, settings.FindControl<Button>("AddSharedNameButton")!);
            }
            CheckBox[] Members(Button button) => ((StackPanel)((ScrollViewer)((Flyout)button.Flyout!).Content!).Content!).Children.OfType<CheckBox>().ToArray();
            CheckBox Member(Button button, string name) => Members(button).Single(box => ((SharedPointName)box.Tag!).Name == name);

            // #367: the converted names have one type.
            Add("Hero/Arrows", "Velocity:Float");
            Require(List.Count == 0 && Told()!.Contains("'Velocity'"), "a converted name with another type is refused: " + Told());
            Add("Hero/Arrows", "Velocity, Heat:Float");
            Require(List is [{ Name: "Hero/Arrows", Attributes: [{ Type: "Float3" }, _] }] && Told() == "" && Box("SharedNameName").Text == "", "the name is added, and the compiler has it: " + Told());
            Require(Row("Hero/Arrows").Children.OfType<TextBox>().Last().Text == "Velocity:Float3, Heat:Float", "the row has the attributes");
            Require(settings.FindControl<TextBlock>("SharedNamesFixed")!.Text!.Contains("Velocity"), "the page says which names are converted");

            Add("SM_Chandelier_A/Candles", "Flame");
            Add("SM_Chandelier_B/Candles", "Flame");
            var fresh = (Button)settings.FindControl<Border>("SharedNameMembersHost")!.Child!;
            Member(fresh, "SM_Chandelier_A/Candles").IsChecked = true;
            Require(!Member(fresh, "Hero/Arrows").IsEnabled && Member(fresh, "SM_Chandelier_B/Candles").IsEnabled && !Box("SharedNameAttributes").IsEnabled,
                "only names with the same attributes go together, and the group takes them");
            Member(fresh, "SM_Chandelier_B/Candles").IsChecked = true;
            Add("Castle/Candles", "");
            Require(Entry("Castle/Candles") is { Members.Count: 2, Attributes: [{ Name: "Flame" }] }, "a group is added: " + Told());
            Require(Row("SM_Chandelier_A/Candles").Children.OfType<TextBox>().Last().IsReadOnly, "the group sets the attributes of its names");
            Type("Castle/Candles", 1, "Flame, Tint:Float3");
            Require(Entry("SM_Chandelier_B/Candles").Attributes.Count == 2 && Entry("Hero/Arrows").Attributes[0].Name == "Velocity" && Told() == "", "a change on the group changes its names: " + Told());

            // MCP works on the same list.
            JsonElement Mcp(string? id = null, string? name = null, string? attributes = null)
            {
                var call = SharedPointMcpTools.Names(main, "set", id: id, name: name, attributes: attributes);
                Pump(call);
                return JsonDocument.Parse(call.Result).RootElement;
            }
            string[] Changed(JsonElement answer) => answer.GetProperty("changed").EnumerateArray().Select(item => item.GetProperty("name").GetString()!).Order(StringComparer.Ordinal).ToArray();
            Require(Changed(Mcp(name: "FX_Torch/Embers", attributes: "Size")) is ["FX_Torch/Embers"], "MCP adds one entry");
            string[] tied = ["Castle/Candles", "SM_Chandelier_A/Candles", "SM_Chandelier_B/Candles"];
            var castle = Entry("Castle/Candles").Id.ToString("D");
            Require(Changed(Mcp(castle, attributes: "Flame, Age")).SequenceEqual(tied) && tied.All(name => Entry(name).Attributes is [_, { Name: "Age" }]),
                "MCP changes the attributes of a group and its names together, and names them all");
            try { Mcp(Entry("SM_Chandelier_A/Candles").Id.ToString("D"), attributes: "Flame"); Require(false, "a name in a group cannot change alone"); }
            catch (ModelContextProtocol.McpException ex) { Require(ex.Message.Contains("Castle/Candles"), "the group is named: " + ex.Message); }
            Require(Changed(Mcp(castle, attributes: "Flame, Tint:Float3")).SequenceEqual(tied), "and back");
            Jobs(settings);
            Card(main, captures);

            Pump(main.RefreshDependenciesAsync());
            settings.FindControl<TabControl>("SettingsTabs")!.SelectedIndex = 0;
            Jobs(settings);
            settings.FindControl<TabControl>("SettingsTabs")!.SelectedItem = settings.FindControl<TabItem>("SharedNamesTab");
            Pump(main.RefreshDependenciesAsync());
            Jobs(settings);
            string Uses(string name) => Row(name).Children.OfType<TextBlock>().Single().Text ?? "";
            Require(Uses("Castle/Candles") == T("Readers", 1) || Uses("Castle/Candles") == T("ReadersAtLeast", 1), "the page counts the effects: " + Uses("Castle/Candles"));
            Require(Uses("SM_Chandelier_A/Candles") == Uses("Castle/Candles"), "a name read through a group is counted: " + Uses("SM_Chandelier_A/Candles"));
            Languages(captures, "settings-shared-names", settings);
            if (captures is not null)
            {
                var group = Row("Castle/Candles").Children.OfType<Button>().First();
                group.Flyout!.ShowAt(group);
                Jobs(settings);
                Popup(captures, "settings-shared-names-group", Members(group)[0]);
                group.Flyout.Hide();
                Jobs(settings);
            }

            // A rename reaches the card of the open effect, which is not changed by it.
            Type("Castle/Candles", 0, "Keep/Candles");
            var choice = Choice(main);
            Require(choice.StringChoice == Entry("Keep/Candles").Id.ToString("D") && choice.StringChoices.Single(item => item.Value == choice.StringChoice).Name.StartsWith("Keep/Candles", StringComparison.Ordinal),
                "the card follows the rename");
            Type("Keep/Candles", 0, "Hero/Arrows");
            Require(Told()!.Contains("Hero/Arrows") && SharedPointNames.FindName("Keep/Candles") is not null, "a used name is refused: " + Told());

            Button Delete(string name) => Row(name).Children.OfType<Button>().Last();
            Click(settings, Delete("SM_Chandelier_A/Candles"));
            Require(Told()!.Contains("Keep/Candles") && List.Count == 5, "a name in a group is not deleted: " + Told());
            var delete = Delete("Keep/Candles");
            Click(settings, delete);
            Require(List.Count == 5 && Equals(delete.Content, T("DeleteRead", 1)), "the first click asks and says who reads it: " + delete.Content);
            Click(settings, delete);
            Require(List.Count == 4 && Told() == "", "the second deletes: " + Told());
            choice = Choice(main);
            Require(choice.StringChoices.Any(item => item.Value == choice.StringChoice && item.Name == T("Unregistered", "Castle/Candles")), "the card says that its name is not in the list");
        }
        finally { settings.Close(); }
    }

    private static GraphNodeViewModel Reader(MainViewModel main) => main.Graph!.Nodes.Single(node => node.Definition.Kind.Value == PointSetTable.ExternalPointsKind);

    private static NodeParameterEditorViewModel Choice(MainViewModel main) =>
        Reader(main).InlineParameters.Single(parameter => parameter.Id == SharedPointCard.IdParameter);

    // The card: From = Shared name, then a name of the list.
    private static void Card(MainViewModel main, string? captures)
    {
        var graph = main.Graph!;
        Require(graph.EnterLayer(GraphLayer.Attribute), "the Attribute Graph opens");
        var reader = graph.CreateNode(new GraphNodeKind(PointSetTable.ExternalPointsKind));
        graph.SelectNode(reader);
        Require(!Choice(main).IsEnabled, "a slot needs no shared name");
        Require(reader.InlineParameters.All(parameter => parameter.Id != SharedPointCard.NameParameter), "the name last seen has no field");
        string[] library = ["library", "libraryName", "libraryOutput", "libraryLoad"];
        bool Usable(string id) => Reader(main).InlineParameters.Single(parameter => parameter.Id == id).CanEditValue;
        graph.SetParameter(reader, "source", JsonSerializer.SerializeToElement("library"));
        Require(library.All(Usable) && !Usable(SharedPointCard.IdParameter), "a library has the library's fields and no shared name");
        graph.SetParameter(reader, "source", JsonSerializer.SerializeToElement("shared"));
        Require(!library.Any(Usable) && Usable(SharedPointCard.IdParameter), "a shared name needs no library");
        using var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
        var window = new Window { Content = new NodePropertiesView { DataContext = pane }, Width = 460, Height = 700 };
        try
        {
            window.Show();
            Jobs(window);
            ComboBox Combo() => window.GetVisualDescendants().OfType<ComboBox>().Single(box => box.DataContext is NodeParameterEditorViewModel { Id: SharedPointCard.IdParameter });
            string[] Shown() => Combo().ItemsSource!.Cast<NodeParameterChoice>().Select(item => item.Name).ToArray();
            Require(Combo().IsEffectivelyEnabled && Shown().Length == 6 && Shown().Contains("FX_Torch/Embers") && Shown().Contains("Castle/Candles " + T("Group")),
                "the drop-down has the project's names: " + string.Join(", ", Shown()));
            // Undo and Redo build the cards again.
            string Held(string id) => Reader(main).Parameters?.FirstOrDefault(item => item.Id == id)?.Value.GetString() ?? "";
            var combo = Combo();
            combo.SelectedItem = combo.ItemsSource!.Cast<NodeParameterChoice>().Single(item => item.Name.StartsWith("Castle/Candles", StringComparison.Ordinal));
            Jobs(window);
            Require(Held("shared") == Entry("Castle/Candles").Id.ToString("D") && Held("sharedName") == "Castle/Candles", "the choice sets the id and the name");
            graph.History.Undo();
            Jobs(window);
            Require(Held("shared") == "" && Held("sharedName") == "", "one Undo takes both back");
            graph.History.Redo();
            graph.SelectNode(Reader(main));
            Jobs(window);
            Require(Held("shared").Length > 0 && ((NodeParameterChoice?)Combo().SelectedItem)?.Name.StartsWith("Castle/Candles", StringComparison.Ordinal) == true, "Redo brings the choice back");
            Languages(captures, "inspector-external-points", window);
            if (captures is null) return;
            combo = Combo();
            combo.IsDropDownOpen = true;
            Jobs(window);
            Popup(captures, "inspector-external-points-list", combo.ContainerFromIndex(0));
            combo.IsDropDownOpen = false;
        }
        finally { window.Close(); }
    }

    private static void Jobs(Window window)
    {
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
    }

    private static void Click(Window window, Button button)
    {
        button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Jobs(window);
    }

    private static void Pump(Task task)
    {
        var until = DateTime.UtcNow.AddSeconds(30);
        while (!task.IsCompleted && DateTime.UtcNow < until)
        {
            Dispatcher.UIThread.RunJobs();
            Thread.Sleep(1);
        }
        Dispatcher.UIThread.RunJobs();
        Require(task.IsCompleted, "a task ended in time");
        task.GetAwaiter().GetResult();
    }

    // A drop-down has a window of its own.
    private static void Popup(string directory, string name, Control? inside)
    {
        var top = inside is null ? null : TopLevel.GetTopLevel(inside);
        Require(top is not null, "the drop-down is open: " + name);
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)Math.Ceiling(top!.ClientSize.Width), (int)Math.Ceiling(top.ClientSize.Height)));
        bitmap.Render(top);
        bitmap.Save(Path.Combine(directory, name + ".png"), PngBitmapEncoderOptions.Default);
    }

    // The same window in both languages.
    private static void Languages(string? directory, string name, Window window)
    {
        if (directory is null) return;
        Directory.CreateDirectory(directory);
        var before = LocalizationService.Shared.SelectedLanguage;
        foreach (var language in new[] { "en", "ja" })
        {
            LocalizationService.Shared.SelectedLanguage = LocalizationService.Shared.Languages.Single(item => item.Id == language);
            Jobs(window);
            using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
            bitmap.Render(window);
            bitmap.Save(Path.Combine(directory, $"{name}.{language}.png"), PngBitmapEncoderOptions.Default);
        }
        LocalizationService.Shared.SelectedLanguage = before;
        Jobs(window);
    }
}
