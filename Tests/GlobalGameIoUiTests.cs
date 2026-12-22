using System.Text.Json;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

// #290: the editor's side of Global Game I/O: a card becomes global, its provisional name, Register in project, a rename in
// Settings that reaches the open effects, how many effects use an entry, and MCP (--global-game-io-ui [capture folder]).
internal static class GlobalGameIoUiTests
{
    private static void Require(bool condition, string message) => GlobalGameIoTests.Require(condition, message);
    private static string T(string key, params object[] values) => LocalizationService.Shared.Get("GlobalGameIo." + key, values);
    private static JsonElement J<TValue>(TValue value) => JsonSerializer.SerializeToElement(value);

    public static void Run(string? captures)
    {
        var folder = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!, "globals-ui-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(folder);
        var main = new MainViewModel();
        try
        {
            Require(main.TeamProfiles.SetProjectSettingsFile(main.TeamProfiles.Active.Id, Path.Combine(folder, "project.lfxsettings")), "a settings file: " + main.TeamProfiles.Status);
            Require(main.TeamProfiles.SaveGlobalGameIo(main.TeamProfiles.Active.Id, settings => settings with
            {
                GlobalGameIo =
                [
                    new(Guid.NewGuid(), "WindDirection", GlobalGameIo.InputProperty, "Vector3", GlobalGameIo.Value(2, [1, 0, 0]), "Where the wind blows"),
                    new(Guid.NewGuid(), "TimeOfDay", GlobalGameIo.InputProperty, "Float", GlobalGameIo.Value(0, [12]), "Hours, 0 to 24"),
                    new(Guid.NewGuid(), "Lightning", GlobalGameIo.InputSignal, null, null, "The storm strikes"),
                    new(Guid.NewGuid(), "PlaySound", GlobalGameIo.OutputSignal, "Float", null, "Name of the sound, strength as the value")
                ]
            }), "the list: " + main.TeamProfiles.Status);
            var other = Path.Combine(folder, "other.lfxproj");
            GlobalGameIoTests.WriteProject(other, new([GlobalGameIoTests.Named("InputProperty", "Snowfall", 0)], []) { AssetId = Guid.NewGuid() });
            Card(main, captures);
            Groups(main);
            Preview(main);
            Page(main, other, captures);
            Mcp(main);
        }
        finally
        {
            main.DisposeStorageFiles();
            GlobalGameIo.ResetCurrent();
            Directory.Delete(folder, true);
        }
        Console.WriteLine("PASS Global Game I/O in the editor");
    }

    private static GlobalGameIoCard? Of(GraphNodeViewModel node) => node.GlobalCard;

    private static void Card(MainViewModel main, string? captures)
    {
        var graph = main.RequireGraph();
        var node = graph.CreateNode(new GraphNodeKind("InputProperty"));
        GraphNodeViewModel? second = null;
        // Undo and Redo may build the cards again.
        void Step(Func<bool> step)
        {
            step();
            Dispatcher.UIThread.RunJobs();
            node = graph.Nodes.Single(item => item.Id == node.Id);
            if (second is not null) second = graph.Nodes.FirstOrDefault(item => item.Id == second.Id);
        }
        graph.SetParameter(node, "name", J("Snow fall"));
        Require(!node.IsGlobalGameIo, "a new card belongs to its effect");
        graph.SetParameter(node, "scope", J("Global"));
        Require(node.IsGlobalGameIo && Of(node) is { IsProvisional: true, Name: "Snow_fall" } && node.IsGlobalProvisional, "scope Global keeps the name as a provisional one: " + Of(node));
        Step(graph.History.Undo);
        Require(!node.IsGlobalGameIo && node.Parameters!.Any(item => item.Id == "name" && item.Value.GetString() == "Snow fall"), "Undo takes back the scope and the name together");
        Step(graph.History.Redo);
        graph.UseGlobalName(node, "winddirection");
        Require(Of(node) is { IsProvisional: false, Name: "WindDirection", Type: 2 }, "a typed name that is in the list is that entry, with its type");
        try { graph.SetParameter(node, "valueType", J(0)); Require(Of(node)!.Type == 2, "the type of a registered global stays"); }
        catch (InvalidDataException) { }
        graph.UseGlobalName(node, "WindDirecton");
        var pane = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph));
        graph.SelectNode(node);
        var view = new NodePropertiesView { DataContext = pane };
        var window = new Window { Content = view, Width = 460, Height = 760 };
        var cards = new Window { Width = 620, Height = 200 };
        try
        {
            window.Show();
            Jobs(window);
            GlobalGameIoCardView View() => view.GetVisualDescendants().OfType<GlobalGameIoCardView>().Single();
            Button Button(string text) => View().GetVisualDescendants().OfType<Button>().Single(button => Equals(button.Content, text));
            var rows = View().GetVisualDescendants().OfType<ListBoxItem>().Select(item => item.Content?.ToString() ?? "").ToArray();
            Require(rows.Length == 2 && rows[0].StartsWith("TimeOfDay", StringComparison.Ordinal) && rows[1].StartsWith("WindDirection", StringComparison.Ordinal), "the picker shows the inputs of this kind: " + string.Join(" | ", rows));
            Languages(captures, "card-provisional", window);
            Click(window, Button("WindDirection"));
            Require(Of(node) is { IsProvisional: false, Name: "WindDirection" }, "the close name takes the entry");
            var search = View().GetVisualDescendants().OfType<TextBox>().Single();
            search.Text = "hours";
            Jobs(window);
            Require(View().GetVisualDescendants().OfType<ListBoxItem>().Single().Content!.ToString()!.StartsWith("TimeOfDay", StringComparison.Ordinal), "the search reads names and notes");
            search.Text = "Snowfall";
            Jobs(window);
            Click(window, Button(T("UseName", "Snowfall")));
            Require(Of(node) is { IsProvisional: true, Name: "Snowfall" }, "a new name is provisional");
            graph.SetParameter(node, "valueType", J(0));
            Require(Of(node) is { Type: 0, Initial.Count: 1 }, "a provisional name's type is the card's to choose");
            // A second card with the same name: Register in project gives both the id.
            second = graph.CreateNode(new GraphNodeKind("InputProperty"));
            graph.UseGlobalName(second, "Snowfall");
            graph.SetParameter(second, "valueType", J(Of(node)!.Type));
            graph.SelectNode(node);
            Jobs(window);
            Click(window, Button(T("Register")));
            var entry = GlobalGameIo.FindName(false, "Snowfall");
            Require(entry is not null && Of(node)!.Id == entry.Id && Of(second!)!.Id == entry.Id, "Register in project writes the list and gives every card of the name its id");
            Step(graph.History.Undo);
            Require(GlobalGameIo.FindName(false, "Snowfall")?.Id == entry!.Id, "Undo does not take the name out of the project's list");
            Step(graph.History.Redo);
            graph.SelectNode(node);
            Jobs(window);
            Languages(captures, "card-registered", window);

            var signal = graph.CreateNode(new GraphNodeKind("OutputSignal"));
            graph.UseGlobalName(signal, "PlayMusic");
            graph.UseGlobalName(second!, "WindDirection");
            var panel = new StackPanel { Orientation = Avalonia.Layout.Orientation.Horizontal, Spacing = 20, Margin = new Thickness(12) };
            foreach (var shown in new[] { second, signal }) panel.Children.Add(new GraphNodeView { DataContext = shown, VerticalAlignment = Avalonia.Layout.VerticalAlignment.Top });
            cards.Content = panel;
            cards.Show();
            Jobs(cards);
            var texts = cards.GetVisualDescendants().OfType<TextBlock>().Select(text => text.Text).ToArray();
            Require(texts.Contains(T("Card", "WindDirection")) && texts.Contains(T("Card.Provisional", "PlayMusic")), "the cards say which global they are: " + string.Join(" | ", texts));
            Languages(captures, "graph-cards", cards);
        }
        finally
        {
            cards.Close();
            window.Close();
            pane.Dispose();
        }
    }

    // #369: a card in a group two levels down takes the entry a card at the root registers, and the other way round.
    private static void Groups(MainViewModel main)
    {
        var graph = main.RequireGraph();
        var atRoot = graph.CreateNode(new GraphNodeKind("InputProperty")).Id;
        var outer = graph.CreateNode(GraphNodeKind.SpawnableGroup).Id;
        Require(graph.EnterGraph(graph.GetNode(outer)), "the group opens");
        var inner = graph.CreateNode(GraphNodeKind.GraphGroup).Id;
        Require(graph.EnterGraph(graph.GetNode(inner)), "the group in the group opens");
        var card = graph.CreateNode(new GraphNodeKind("InputProperty")).Id;
        graph.UseGlobalName(graph.GetNode(card), "FogDepth");
        graph.SetParameter(graph.GetNode(card), "valueType", J(0));
        graph.NavigateToGraph(0);
        graph.UseGlobalName(graph.GetNode(atRoot), "FogDepth");
        graph.SetParameter(graph.GetNode(atRoot), "valueType", J(0));
        graph.RegisterGlobal(graph.GetNode(atRoot));
        var entry = GlobalGameIo.FindName(false, "FogDepth");
        Require(entry is not null && Of(graph.GetNode(atRoot))!.Id == entry.Id, "the root's card is registered");
        Require(graph.EnterGraph(graph.GetNode(outer)) && graph.EnterGraph(graph.GetNode(inner)) &&
            Of(graph.GetNode(card)) is { IsProvisional: false } nested && nested.Id == entry!.Id, "the card two groups down takes the id as well");
        var late = graph.CreateNode(new GraphNodeKind("InputProperty")).Id;
        graph.UseGlobalName(graph.GetNode(late), "FogDepth");
        Require(Of(graph.GetNode(late))!.Id == entry!.Id, "a card placed in the group finds the entry");
        graph.NavigateToGraph(0);
    }

    // A change of the list is no edit of the effect: the running preview is told, but not of a change that does not reach it.
    private static void Preview(MainViewModel main)
    {
        var graph = main.RequireGraph();
        var node = graph.CreateNode(new GraphNodeKind("InputProperty"));
        graph.UseGlobalName(node, "TimeOfDay");
        var refreshed = 0;
        void Count(object? sender, EventArgs e) => refreshed++;
        void Save(string name, Func<GlobalGameIoEntry, GlobalGameIoEntry> change) => Require(main.TeamProfiles.SaveGlobalGameIo(main.TeamProfiles.Active.Id, settings =>
            settings with { GlobalGameIo = settings.EffectiveGlobalGameIo.Select(entry => entry.Name == name ? change(entry) : entry).ToArray() }), "the list: " + main.TeamProfiles.Status);
        graph.PreviewRefreshRequested += Count;
        try
        {
            Save("Lightning", entry => entry with { Note = "Another note" });
            Require(refreshed == 0, "a note does not restart the preview");
            Save("TimeOfDay", entry => entry with { Initial = GlobalGameIo.Value(0, [18]) });
            Require(refreshed == 1 && Of(graph.GetNode(node.Id))!.Initial.SequenceEqual([18]), "a new initial value reaches the running preview: " + refreshed);
            Save("TimeOfDay", entry => entry with { Initial = GlobalGameIo.Value(0, [12]) });
        }
        finally { graph.PreviewRefreshRequested -= Count; }
    }

    private static void Page(MainViewModel main, string other, string? captures)
    {
        // Snowfall was registered after this file was written: opening it finds the entry.
        var opened = Pump(main.OpenLocalProjectAsync(other));
        var card = opened.Workspace.Nodes.Single(item => item.IsGlobalGameIo);
        var snowfall = GlobalGameIo.FindName(false, "Snowfall")!;
        Require(Of(card)!.Id == snowfall.Id && !opened.IsDirty, $"another effect takes the id when it is opened, and is not changed by it: {Of(card)}, list {snowfall}, changed {opened.IsDirty}");
        Pump(main.RefreshDependenciesAsync());
        var settings = new SettingsWindow { DataContext = main, Width = 1180, Height = 860 };
        try
        {
            settings.Show();
            settings.FindControl<TabControl>("SettingsTabs")!.SelectedItem = settings.FindControl<TabItem>("GlobalGameIoTab");
            Jobs(settings);
            Pump(main.RefreshDependenciesAsync());
            Jobs(settings);
            WrapPanel Row(string name) => settings.FindControl<StackPanel>("GlobalGameIoRows")!.Children.OfType<WrapPanel>().Single(row => row.Tag is GlobalGameIoEntry entry && entry.Name == name);
            Require(Row("Snowfall").Children.OfType<TextBlock>().Any(text => text.Text == T("Settings.Uses", 2) || text.Text == T("Settings.UsesAtLeast", 2)),
                "the page counts the effects of an entry: " + string.Join(" | ", Row("Snowfall").Children.OfType<TextBlock>().Select(text => text.Text)));
            Languages(captures, "settings-list", settings);
            // A rename reaches the open effect without an edit of it.
            var name = Row("Snowfall").Children.OfType<TextBox>().First();
            name.Text = "SnowAmount";
            name.RaiseEvent(new KeyEventArgs { RoutedEvent = Avalonia.Input.InputElement.KeyDownEvent, Key = Key.Enter });
            Jobs(settings);
            Require(GlobalGameIo.Find(snowfall.Id)?.Name == "SnowAmount" && Of(opened.Workspace.Nodes.Single(item => item.IsGlobalGameIo)) is { Name: "SnowAmount" } && !opened.IsDirty,
                "a rename reaches the open effects and does not change them");
            var error = settings.FindControl<TextBlock>("GlobalGameIoError")!;
            name = Row("SnowAmount").Children.OfType<TextBox>().First();
            name.Text = "WindDirection";
            name.RaiseEvent(new KeyEventArgs { RoutedEvent = Avalonia.Input.InputElement.KeyDownEvent, Key = Key.Enter });
            Jobs(settings);
            Require(GlobalGameIo.Find(snowfall.Id)?.Name == "SnowAmount" && error.Text!.Contains("WindDirection"), "a used name is refused: " + error.Text);
            settings.FindControl<ComboBox>("GlobalGameIoKind")!.SelectedIndex = 1;
            settings.FindControl<TextBox>("GlobalGameIoName")!.Text = "Quake";
            Click(settings, settings.FindControl<Button>("AddGlobalGameIoButton")!);
            Require(GlobalGameIo.FindName(false, "Quake") is { IsSignal: true, Type: null } && error.Text == "", "Add writes an entry: " + error.Text);
            var delete = Row("Quake").Children.OfType<Button>().Single();
            Click(settings, delete);
            Require(GlobalGameIo.FindName(false, "Quake") is not null, "the first click asks");
            Click(settings, delete);
            Require(GlobalGameIo.FindName(false, "Quake") is null, "the second deletes");
            // A folder for a plugin: the files are written with the list.
            var folder = settings.FindControl<StackPanel>("GlobalGameIoFolders")!.GetVisualDescendants().OfType<TextBox>().Single(box => AutomationProperties.GetName(box) == "C");
            folder.Text = "game";
            folder.RaiseEvent(new KeyEventArgs { RoutedEvent = Avalonia.Input.InputElement.KeyDownEvent, Key = Key.Enter });
            Jobs(settings);
            var file = Path.Combine(Path.GetDirectoryName(other)!, "game", "libera_globals.h");
            Require(File.Exists(file) && File.ReadAllText(file).Contains("LiberaGlobalSet_SnowAmount"), "the editor writes the files into the project's folder: " + main.TeamProfiles.Status);
        }
        finally { settings.Close(); }
    }


    private static void Mcp(MainViewModel main)
    {
        JsonElement Call(string action = "list", string? id = null, string? name = null, string? kind = null, string? type = null, string? initial = null, bool confirm = false) =>
            JsonDocument.Parse(Pump(GlobalGameIoMcpTools.Globals(main, action, id, name, kind, type, initial, null, confirm))).RootElement;
        void Refused(string label, Func<JsonElement> call)
        {
            try { call(); }
            catch (ModelContextProtocol.McpException) { return; }
            throw new InvalidOperationException("Global Game I/O MCP: " + label + " must be refused.");
        }
        var added = Call("set", name: "Rain", kind: "inputProperty", type: "Vector2", initial: "1, 2").GetProperty("saved");
        var id = added.GetProperty("id").GetString();
        Require(added.GetProperty("initial")[1].GetDouble() == 2, "MCP adds an entry");
        Require(Call("set", id, "Rainfall").GetProperty("saved").GetProperty("name").GetString() == "Rainfall" && GlobalGameIo.FindName(false, "Rainfall")!.InitialLanes().SequenceEqual([1, 2]), "MCP renames and keeps the rest");
        Refused("a used name", () => Call("set", id, "WindDirection"));
        Refused("another kind", () => Call("set", id, kind: "inputSignal"));
        Refused("a new entry without a kind", () => Call("set", name: "Other"));
        Refused("a value of another width", () => Call("set", id, initial: "1, 2, 3"));
        Refused("an unknown id", () => Call("remove", Guid.NewGuid().ToString("D")));
        Require(Call("remove", id).GetProperty("removed").GetBoolean() && GlobalGameIo.FindName(false, "Rainfall") is null, "an entry no effect uses is removed");
        var used = GlobalGameIo.FindName(false, "SnowAmount")!.Id.ToString("D");
        Require(!Call("remove", used).GetProperty("removed").GetBoolean() && Call("remove", used, confirm: true).GetProperty("removed").GetBoolean(), "an entry in use needs confirm");
        Require(Call().GetProperty("globals").EnumerateArray().Any(item => item.GetProperty("name").GetString() == "WindDirection" && item.GetProperty("users").GetArrayLength() > 0), "the list names the effects that use an entry");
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

    private static T2 Pump<T2>(Task<T2> task)
    {
        Pump((Task)task);
        return task.Result;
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
