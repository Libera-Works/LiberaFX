using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Conversion;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

// #564: a file of an earlier version in the editor: opening, the Undo history, saving with the original beside it, and a node that cannot be converted.
internal static class ConversionOpeningTests
{
    private const int Edits = 320;

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Opening an old file: " + message);
    }

    /// <summary>Float cards whose name starts with "old" are the old form. The value 13 cannot be converted.</summary>
    internal sealed class NameStep(bool repaired = false) : IConversionStep
    {
        public string Id => "names";
        public string Title => "The name is a new one.";
        public bool IsOldForm(JsonObject node) => (string?)node["Kind"] == "Float" && ((string?)node["Name"])?.StartsWith("old", StringComparison.Ordinal) == true;

        public void Convert(GraphLevel level, JsonObject node)
        {
            if (!repaired && (double)node["Parameters"]![0]!["Value"]! == 13) throw new CouldNotConvertException("Thirteen is gone.");
            node["Name"] = "new" + ((string)node["Name"]!)[3..];
        }
    }

    public static void Run(string? pictures)
    {
        var directory = Path.Combine(Path.GetTempPath(), "liberafx-old-file-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(directory);
        var before = FileConversion.Chain;
        try
        {
            LongHistory(directory);
            Moved(directory);
            Sealed(directory, pictures);
            Module();
            Paste();
        }
        finally
        {
            FileConversion.Chain = before;
            Directory.Delete(directory, true);
        }
        Console.WriteLine("Opening an old file: the graph, the Undo history, the original beside it and a sealed card passed.");
    }

    private static void Steps(params IConversionStep[] steps) => FileConversion.Chain = new([], steps);

    private static JsonElement Value(double value) => JsonSerializer.SerializeToElement(value);

    private static (string Name, double Value) Read(GraphWorkspaceViewModel graph, Guid id)
    {
        var node = graph.CreateSnapshot().Nodes.Single(item => item.Id == id);
        return (node.Name, node.Parameters!.Single(item => item.Id == "value").Value.GetDouble());
    }

    internal static T Wait<T>(Task<T> task)
    {
        while (!task.IsCompleted) { Avalonia.Threading.Dispatcher.UIThread.RunJobs(); Thread.Sleep(1); }
        return task.GetAwaiter().GetResult();
    }

    private static void LongHistory(string directory)
    {
        Steps();
        var path = Path.Combine(directory, "Long.lfxproj");
        var author = new MainViewModel();
        var graph = author.RequireGraph();
        var node = graph.CreateNode(GraphNodeKind.Float);
        graph.RenameNode(node, "old number");
        var steps = new Dictionary<double, Guid>();
        for (var index = 0; index < Edits; index++)
        {
            graph.SetParameter(graph.GetNode(node.Id), "value", Value(1000 + index));
            steps[1000 + index] = graph.History.CurrentNodeId;
        }
        graph.History.SetPinned(steps[1040], true);
        Require(graph.History.NavigateTo(steps[1100]), "the fixture has no branch.");
        graph.SetParameter(graph.GetNode(node.Id), "value", Value(5000));
        steps[5000] = graph.History.CurrentNodeId;
        Require(graph.History.NavigateTo(steps[1000 + Edits - 1]), "the fixture does not come back.");
        var count = graph.History.CreateSnapshot().Entries.Count;
        Wait(author.SaveLocalProjectAsync(path, overwrite: true));
        var original = File.ReadAllBytes(path);
        var blocks = Blocks(original);

        Steps(new NameStep());
        var clock = Stopwatch.StartNew();
        var main = new MainViewModel();
        var shown = 0;
        main.ShowConversionReport = _ => shown++;
        var document = Wait(main.OpenLocalProjectAsync(path));
        Console.WriteLine($"An old file with {count} undo steps opens in {clock.ElapsedMilliseconds} ms.");
        var opened = document.Workspace;
        Require(shown == 1 && document.IsDirty && document.Converted is { FromVersion: 1 } report && report.Result.Notes.Single() is { Kind: ConversionNoteKind.Changed, Path: "old number" }, "the report is not there, or the document does not count as changed.");
        Require(Read(opened, node.Id) == ("new number", 1000 + Edits - 1), "the graph is not converted.");
        Require(document.HistoryNote is null && opened.History.CreateSnapshot().Entries.Count == count, "undo steps are missing.");
        Require(File.ReadAllBytes(path).SequenceEqual(original), "opening changed the file.");
        Walk(opened, "after opening");
        using (var pane = new HistoryPaneViewModel(main.ActiveGraphProvider))
        {
            Avalonia.Threading.Dispatcher.UIThread.RunJobs();
            Require(pane.StateCount == count && pane.PinnedEntries.Count == 1 && pane.Entries.Count > 0, "the History panel does not show the old steps.");
        }

        // Saving keeps the original once, and the old blocks go into the new file as they are.
        var kept = Path.Combine(directory, "Long.v1.lfxproj~");
        Wait(main.SaveLocalProjectAsync(path, overwrite: true));
        var saved = File.ReadAllBytes(path);
        Require(File.ReadAllBytes(kept).SequenceEqual(original) && !document.IsDirty && document.Converted is null, "the original is not beside the saved file.");
        Require(blocks.All(Blocks(saved).Contains), "an old block was written in another form.");
        opened.SetParameter(opened.GetNode(node.Id), "value", Value(7000));
        steps[7000] = opened.History.CurrentNodeId;
        Wait(main.SaveLocalProjectAsync(path, overwrite: true));
        Require(File.ReadAllBytes(kept).SequenceEqual(original), "a later save wrote over the original.");

        var again = new MainViewModel { ShowConversionReport = _ => shown++ };
        var reopened = Wait(again.OpenLocalProjectAsync(path));
        Require(shown == 1 && !reopened.IsDirty && reopened.Converted is null, "a saved file is converted again.");
        Walk(reopened.Workspace, "after saving");
        Wait(again.SaveLocalProjectAsync(Path.Combine(directory, "Copy.lfxproj"), overwrite: false));
        Require(!File.Exists(Path.Combine(directory, "Copy.v1.lfxproj~")), "a copy at another place has no original.");
        foreach (var each in new[] { author, main, again }) each.DisposeStorageFiles();

        // Far back, into a branch, to a pinned step, and home again; each time by way of an old block.
        void Walk(GraphWorkspaceViewModel workspace, string when)
        {
            var home = workspace.History.CurrentNodeId;
            var at = Read(workspace, node.Id);
            foreach (var value in new double[] { 1000, 5000, 1040, 1000 + Edits - 2, 1200 })
            {
                Require(workspace.History.NavigateTo(steps[value]), $"{when}: the step with {value} cannot be reached.");
                Require(Read(workspace, node.Id) == ("new number", value), $"{when}: the step with {value} is {Read(workspace, node.Id)}.");
                Require(workspace.History.GetDisplayItems().Count > 0, "the panel shows nothing.");
            }
            Require(workspace.History.Undo() && Read(workspace, node.Id) == ("new number", 1199) && workspace.History.Redo() && Read(workspace, node.Id).Value == 1200, $"{when}: undo and redo between two old steps.");
            Require(workspace.History.CreateSnapshot().Entries.Single(entry => entry.Id == steps[1040]).IsPinned, $"{when}: the pin is gone.");
            Require(workspace.History.NavigateTo(home) && Read(workspace, node.Id) == at, $"{when}: the way back.");
        }
    }

    private static HashSet<string> Blocks(byte[] file) =>
        JsonNode.Parse(file)!["history"]!["Archives"]!.AsArray().Select(block => (string)block!["Data"]!).ToHashSet();

    private static void Sealed(string directory, string? pictures)
    {
        Steps();
        var path = Path.Combine(directory, "Sealed.lfxproj");
        var author = new MainViewModel();
        var node = author.RequireGraph().CreateNode(GraphNodeKind.Float);
        author.RequireGraph().SetParameter(node, "value", Value(13));
        author.RequireGraph().RenameNode(node, "old thirteen");
        Wait(author.SaveLocalProjectAsync(path, overwrite: true));

        Steps(new NameStep());
        var main = new MainViewModel();
        var answer = JsonNode.Parse(Wait(Task.Run(() => ProjectFileMcpTools.Open(main, path))))!;
        Require((int)answer["converted"]!["fromVersion"]! == 1 && (string?)answer["converted"]!["lines"]![0]!["text"] == "Thirteen is gone.", "MCP does not name the node: " + answer);
        var document = main.ActiveDocument!;
        var card = document.Workspace.GetNode(node.Id);
        Require(card.IsUnknownNode && card.UnknownNodeText.Contains("Thirteen is gone.", StringComparison.Ordinal) && card.Name == "old thirteen" && !card.OriginalNodeName.StartsWith(SealedNode.KindPrefix, StringComparison.Ordinal) && card.UnknownNodeHelp.Length > 0, "the card does not say why: " + card.UnknownNodeText);
        try { UnknownNodes.RequireNone(document.Workspace.CreateSnapshot()); Require(false, "a sealed card can be exported."); }
        catch (InvalidDataException ex) { Require(ex.Message.Contains("'old thirteen' (version 1): Thirteen is gone.", StringComparison.Ordinal), ex.Message); }
        if (pictures is not null) Pictures(document, card, pictures);
        Wait(main.SaveLocalProjectAsync(path, overwrite: true));
        Require(JsonNode.Parse(File.ReadAllBytes(path))!["dependencies"]!["CustomNodes"]!.AsArray().Count == 0, "a sealed card is listed as a missing custom node.");
        var again = new MainViewModel();
        Require(!Wait(again.OpenLocalProjectAsync(path)).IsDirty, "a card that stays closed marks the project as changed.");
        Steps(new NameStep(repaired: true));
        var repaired = new MainViewModel();
        var opened = Wait(repaired.OpenLocalProjectAsync(path));
        Require(opened.IsDirty && Read(opened.Workspace, node.Id) == ("new thirteen", 13), "the repaired step does not open the card.");
        foreach (var each in new[] { author, main, again, repaired }) each.DisposeStorageFiles();
    }

    // Save as into another folder changes the path of an Effect node in every state, so the old blocks are converted then, with their count on show.
    private static void Moved(string directory)
    {
        Steps();
        var author = new MainViewModel();
        author.RequireGraph().CreateNode(GraphNodeKind.Float);
        var child = Path.Combine(directory, "Child.lfxproj");
        Wait(author.SaveLocalProjectAsync(child, overwrite: true));
        var parent = new MainViewModel();
        var graph = parent.RequireGraph();
        var path = Path.Combine(directory, "Parent.lfxproj");
        Wait(parent.SaveLocalProjectAsync(path, overwrite: true));
        graph.AddEffectNode(child, 0, 0);
        var node = graph.CreateNode(GraphNodeKind.Float);
        graph.RenameNode(node, "old number");
        var steps = new List<Guid>();
        for (var index = 0; index < Edits; index++)
        {
            graph.SetParameter(graph.GetNode(node.Id), "value", Value(index));
            steps.Add(graph.History.CurrentNodeId);
        }
        Wait(parent.SaveLocalProjectAsync(path, overwrite: true));

        Steps(new NameStep());
        var main = new MainViewModel();
        var document = Wait(main.OpenLocalProjectAsync(path));
        var said = new HashSet<string>();
        main.PropertyChanged += (_, change) => { if (change.PropertyName == nameof(MainViewModel.FileStatus)) said.Add(main.FileStatus ?? ""); };
        var below = Directory.CreateDirectory(Path.Combine(directory, "below")).FullName;
        Wait(main.SaveLocalProjectAsync(Path.Combine(below, "Parent.lfxproj"), overwrite: false));
        Require(said.Count(text => text.Contains("100", StringComparison.Ordinal)) > 0 && said.Count > 10, "the conversion of the history does not say how far it is: " + string.Join(" | ", said.Take(5)));
        Require(!main.FileStatus!.Contains("...", StringComparison.Ordinal) && !main.FileStatus.Contains('…'), "the count stays after the save: " + main.FileStatus);
        var again = new MainViewModel();
        var reopened = Wait(again.OpenLocalProjectAsync(Path.Combine(below, "Parent.lfxproj")));
        foreach (var workspace in new[] { document.Workspace, reopened.Workspace })
            foreach (var index in new[] { 3, 150 })
            {
                Require(workspace.History.NavigateTo(steps[index]) && Read(workspace, node.Id) == ("new number", index), "a step is lost after the move.");
                Require(workspace.CreateSnapshot().Nodes.Select(EffectNodeSchema.Read).OfType<EffectNodeSchema.Link>().Single().Path == "../Child.lfxproj", "an old state has the path from before the move.");
            }
        foreach (var each in new[] { author, parent, main, again }) each.DisposeStorageFiles();
    }

    private static void Paste()
    {
        Steps();
        var definition = GraphNodeDefinition.Find(GraphNodeKind.Float)!;
        GraphSnapshot Nodes(string name, double value) => new([new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, Parameters: [new("value", "float", Value(value))])], []);
        var (old, bad) = (GraphClipboard.Write(Nodes("old part", 1)), GraphClipboard.Write(Nodes("old part", 13)));
        Require(GraphClipboard.Read("something else", out _) is null && GraphClipboard.Read(old, out _)!.Nodes.Single().Name == "old part", "today's nodes are changed.");
        Refuses(old.Replace("GRAPH-1", "GRAPH-2", StringComparison.Ordinal), "newer version");
        // No file holds this card, so none comes in by pasting either.
        Refuses(GraphClipboard.Write(new([new(Guid.NewGuid(), LiberaFx.Services.Gpu.GpuParticleEditorService.Kind, "Sparks", 0, 0, "Float", GraphPortCategory.Parameter)], [])), "earlier preview");
        Steps(new NameStep());
        Require(GraphClipboard.Read(old, out var toCheck)!.Nodes.Single().Name == "new part" && toCheck.Count == 0, "pasted nodes were not converted.");
        Refuses(bad, "Thirteen is gone.");
        FileConversion.Chain = new([new NameStep()], []);
        Require(GraphClipboard.Read(old, out _)!.Nodes.Single().Name == "new part" && GraphClipboard.Read(GraphClipboard.Write(Nodes("old part", 1), 2), out _)!.Nodes.Single().Name == "old part", "the version on the clipboard does not decide.");

        static void Refuses(string text, string reason)
        {
            try { GraphClipboard.Read(text, out _); }
            catch (InvalidDataException ex) when (ex.Message.Contains(reason, StringComparison.Ordinal)) { return; }
            throw new InvalidOperationException("Opening an old file: the clipboard is not refused with: " + reason);
        }
    }

    private static void Pictures(GraphDocumentViewModel document, GraphNodeViewModel card, string folder)
    {
        Directory.CreateDirectory(folder);
        var text = LocalizationService.Shared;
        var before = text.SelectedLanguage;
        var notes = document.Converted!.Result.Notes.Append(new(ConversionNoteKind.PleaseCheck, "names", card.Id, "Sparks / Speed", "The value is a new one here. Look whether the speed is as before."))
            .Append(new(ConversionNoteKind.Changed, "names", card.Id, "Sparks / Size", "The name is a new one.")).ToArray();
        foreach (var language in new[] { "en", "ja" })
        {
            text.SelectedLanguage = text.Languages.Single(item => item.Id == language);
            Save(new ConversionReportWindow("Fire.lfxproj", document.Converted with { Result = new(true, notes) }), $"report-{language}.png");
            Save(new Avalonia.Controls.Window { Width = 420, Height = 260, Content = new Views.Graph.GraphNodeView { DataContext = card, Margin = new(20) } }, $"card-{language}.png");
        }
        text.SelectedLanguage = before;

        void Save(Avalonia.Controls.Window window, string name)
        {
            window.Show();
            Avalonia.Threading.Dispatcher.UIThread.RunJobs();
            using var bitmap = new Avalonia.Media.Imaging.RenderTargetBitmap(new((int)window.Width, (int)window.Height));
            bitmap.Render(window);
            bitmap.Save(Path.Combine(folder, name), Avalonia.Media.Imaging.PngBitmapEncoderOptions.Default);
            window.Close();
        }
    }

    private static void Module()
    {
        Steps();
        var definition = GraphNodeDefinition.Find(GraphNodeKind.Float)!;
        var graph = new GraphSnapshot([new(Guid.NewGuid(), definition.Kind, "old part", 0, 0, definition.PortType, definition.PortCategory, Parameters: [new("value", "float", Value(1))])], []);
        var bytes = GroupAssetLibrary.SerializeAsset(new GroupAsset(1, Guid.NewGuid(), "Module", 1, false, graph));
        Steps(new NameStep());
        Require(GroupAssetLibrary.ReadAsset(new MemoryStream(bytes)).Graph.Nodes.Single().Name == "new part", "a module was not converted.");
    }
}
