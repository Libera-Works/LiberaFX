using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO.Compression;
using System.Buffers.Binary;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using ModelContextProtocol;

/// <summary>#417: the undo history in a project file: only what changed, compressed, with check values, and the three choices
/// for what is saved. With a file of states (one JSON object a line: id, parent, name, state) it measures that history.</summary>
internal static class UndoHistoryFileTests
{
    private static readonly JsonSerializerOptions Json = new() { Converters = { new JsonStringEnumConverter() } };

    public static void Run(string? replay)
    {
        if (replay is not null) { Replay(replay); return; }
        var (user, project) = (UndoHistoryPreferences.MaximumSavedEntries, UndoHistoryPreferences.ProjectMaximumSavedEntries);
        try
        {
            UndoHistoryPreferences.MaximumSavedEntries = 0;
            UndoHistoryPreferences.ProjectMaximumSavedEntries = null;
            ChangesGiveTheStateBack();
            LongHistoryComesBack();
            DamageIsLeftOut();
            Choices();
            ProjectSetting();
            FilesOnDisk();
        }
        finally { (UndoHistoryPreferences.MaximumSavedEntries, UndoHistoryPreferences.ProjectMaximumSavedEntries) = (user, project); }
        Console.WriteLine("Undo history in the project file: every state comes back, damage is left out, the three choices and the project's priority passed.");
    }

    // ---- a history that uses everything a state can change --------------------------------------------------------------

    private static NodeParameterSnapshot Number(double value) => new("value", "float", JsonSerializer.SerializeToElement(value));

    private static GraphNodeSnapshot Float(string name, double x, double value) =>
        new(Guid.NewGuid(), GraphNodeKind.Float, name, x, 0, "Float", GraphPortCategory.Parameter, Parameters: [Number(value)]);

    private static GraphNodeSnapshot Group(string name, GraphSnapshot child)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind == GraphNodeKind.GraphGroup);
        return new(Guid.NewGuid(), definition.Kind, name, 0, 100, definition.PortType, definition.PortCategory, ChildGraph: child);
    }

    private static GraphSnapshot Start() => new([Float("a", 0, 1), Float("b", 10, 2),
        Group("outer", new([Float("c", 0, 3), Group("inner", new([Float("d", 0, 4)], []))], []))], []);

    private static GraphSnapshot Edit(GraphSnapshot graph, Random random, int step)
    {
        var nodes = graph.Nodes.ToList();
        var place = random.Next(nodes.Count);
        switch (random.Next(9))
        {
            case 0: nodes.Insert(place, Float($"new {step}", step, step * 0.5)); break;
            case 1 when nodes.Count > 3 && nodes[place].ChildGraph is null: nodes.RemoveAt(place); break;
            case 2: nodes[place] = nodes[place] with { Name = $"name \u706b {step}", X = step }; break;
            case 3: nodes.Reverse(); break;
            case 4: return graph with { WarmupTime = step % 7, GameTags = [$"tag{step % 3}"], TargetEngines = step % 2 == 0 ? null : ["Godot"] };
            case 5: return graph with { Connections = [.. graph.Connections.TakeLast(5), new(nodes[place].Id, nodes[^1].Id, "a", $"p{step}")] };
            case 6: return graph with { Connections = graph.Connections.Skip(1).ToArray() };
            default:
                if (nodes[place].ChildGraph is { } child) nodes[place] = nodes[place] with { ChildGraph = Edit(child, random, step) };
                else nodes[place] = nodes[place] with { Parameters = [Number(step), new("text", "string", JsonSerializer.SerializeToElement($"v{step}"))] };
                break;
        }
        return graph with { Nodes = nodes };
    }

    private static string Text(GraphSnapshot state) => JsonSerializer.Serialize(state, Json);
    // As the editor makes a state: new objects each time, whatever did not change too.
    private static GraphSnapshot Fresh(GraphSnapshot state) => JsonSerializer.Deserialize<GraphSnapshot>(Text(state), Json)!;

    private static void ChangesGiveTheStateBack()
    {
        var random = new Random(417);
        var before = Start();
        for (var step = 0; step < 600; step++)
        {
            var next = Fresh(Edit(before, random, step));
            var shared = GraphSharing.Share(before, next);
            Require(Text(shared) == Text(next), $"Step {step}: sharing changed the state.");
            Require(ReferenceEquals(GraphSharing.Share(before, Fresh(before)), before), $"Step {step}: an equal state is the same object.");
            var written = JsonSerializer.Deserialize<GraphChange>(JsonSerializer.Serialize(GraphChange.Between(before, shared), Json), Json)!;
            Require(Text(written.Apply(before)) == Text(next), $"Step {step}: the change does not give the state back.");
            before = shared;
        }
        var whole = new GraphSnapshot([Float("n", 0, 1)], []);
        var one = whole with { Nodes = [whole.Nodes[0] with { Parameters = [new("value", "float", JsonDocument.Parse("1.0").RootElement)] }] };
        Require(Text(GraphSharing.Share(whole, one)) == Text(one), "1 and 1.0 are different texts and must stay so.");
    }

    private static (UndoRedoManager History, Dictionary<Guid, string> States, Func<GraphSnapshot> Current) Build(int steps, int seed = 5)
    {
        var random = new Random(seed);
        var current = Start();
        var history = new UndoRedoManager();
        var publish = new ConcurrentQueue<Action>(); // the block is put in on this thread, as in the editor
        history.Configure(() => Fresh(current), state => current = state, publish.Enqueue);
        var states = new Dictionary<Guid, string> { [history.CurrentNodeId] = Text(current) };
        for (var step = 1; step <= steps; step++)
        {
            var next = Edit(current, random, step);
            history.Execute(new Change($"Edit {step}", () => current = next));
            states[history.CurrentNodeId] = Text(current);
            if (step > 640 && step % 35 == 0) history.SetPinned(history.CurrentNodeId, true);
            if (step > 640 && step % 60 == 0) // a branch from an older state, with its own name
            {
                var ids = states.Keys.ToArray();
                history.NavigateTo(ids[^random.Next(5, 60)]);
            }
        }
        Task closing;
        do
        {
            closing = history.PendingCompressionTask;
            closing.GetAwaiter().GetResult();
            while (publish.TryDequeue(out var action)) action();
        }
        while (!ReferenceEquals(closing, history.PendingCompressionTask));
        return (history, states, () => current);
    }

    private static UndoRedoHistorySnapshot Written(UndoRedoHistorySnapshot history) =>
        JsonSerializer.Deserialize<UndoRedoHistorySnapshot>(JsonSerializer.SerializeToUtf8Bytes(history.Pack(), Json), Json)!;

    private static void LongHistoryComesBack()
    {
        foreach (var seed in new[] { 5, 6 })
        {
            var (history, states, current) = Build(1100, seed);
            using var _ = history;
            Require(history.GetStats() is { CompressedEntries: >= 200, PinnedEntries: >= 10 } &&
                    history.GetItems().Select(item => item.BranchName).Distinct().Count() > 3, "The history needs closed blocks, pins and branches.");
            // The current entry at the end, in the middle of a closed block, and on a branch.
            foreach (var at in new[] { history.CurrentNodeId, history.CreateSnapshot().Entries.First(entry => entry.ArchiveIndex == 120).Id, states.Keys.ElementAt(700) })
            {
                Require(history.NavigateTo(at), "The entry is there.");
                var saved = history.CreateSnapshot(forSaving: true);
                var text = JsonSerializer.Serialize(saved.Pack(), Json);
                Require(!text.Contains("\"State\"") && !text.Contains("\"Nodes\""), "No state stands in the file as text.");
                var opened = Written(saved).Open(current(), out var lost);
                Require(lost == 0, "Nothing is lost.");
                var second = GraphSnapshotOf(current);
                using var loaded = new UndoRedoManager();
                loaded.Configure(() => second, state => second = state);
                loaded.LoadSnapshot(opened);
                Require(loaded.CurrentNodeId == at && loaded.TimelineRevisionId == history.TimelineRevisionId, "The same place in the same history.");
                Require(loaded.GetItems().SequenceEqual(history.GetItems()), "Names, branches, pins and parents are the same.");
                Require((loaded.GetStats().ArchiveCount, loaded.GetStats().CompressedEntries, loaded.GetStats().PinnedEntries) ==
                        (history.GetStats().ArchiveCount, history.GetStats().CompressedEntries, history.GetStats().PinnedEntries), "The same entries are in closed blocks.");
                foreach (var item in loaded.GetItems())
                    Require(loaded.NavigateTo(item.Id) && Text(second) == states[item.Id], $"{item.Description}: the state is not identical.");
                loaded.NavigateTo(at);
                foreach (var editor in new[] { history, loaded }) { editor.NavigateTo(at); editor.Undo(); editor.Undo(); editor.Redo(); }
                Require(loaded.CurrentNodeId == history.CurrentNodeId && Text(second) == Text(current()), "Undo and Redo go the same way.");
            }
        }
    }

    private static GraphSnapshot GraphSnapshotOf(Func<GraphSnapshot> current) => current();

    // ---- damage ---------------------------------------------------------------------------------------------------------

    // Changes a byte inside the state at an index, and leaves its check value.
    private static UndoHistoryArchive Damage(UndoHistoryArchive block, int index)
    {
        using var plain = new MemoryStream();
        using (var reader = new BrotliStream(new MemoryStream(block.Data), CompressionMode.Decompress)) reader.CopyTo(plain);
        var bytes = plain.ToArray();
        var place = 0;
        for (var skipped = 0; skipped < index; skipped++) place += 13 + BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(place + 1));
        bytes[place + 13] ^= 1;
        using var packed = new MemoryStream();
        using (var writer = new BrotliStream(packed, CompressionLevel.Fastest, leaveOpen: true)) writer.Write(bytes);
        return block with { Data = packed.ToArray() };
    }

    private static void DamageIsLeftOut()
    {
        var (history, states, current) = Build(1100);
        using var _ = history;
        var written = Written(history.CreateSnapshot(forSaving: true));
        var closed = written.Archives.First(block => !block.Recent);
        var inside = written.Entries.Where(entry => entry.ArchiveId == closed.Id).OrderBy(entry => entry.ArchiveIndex).ToArray();

        UndoRedoHistorySnapshot Check(UndoRedoHistorySnapshot broken, int expected, string what)
        {
            var opened = broken.Open(current(), out var lost);
            Require(expected < 0 ? lost > 0 : lost == expected, $"{what}: {lost} entries were left out.");
            var state = current();
            using var loaded = new UndoRedoManager();
            loaded.Configure(() => state, next => state = next);
            loaded.LoadSnapshot(opened);
            Require(loaded.CurrentNodeId == history.CurrentNodeId && Text(state) == states[loaded.CurrentNodeId], $"{what}: the effect stays as it was.");
            Require(loaded.GetItems().Count == states.Count - lost, $"{what}: the others are all there.");
            foreach (var item in loaded.GetItems())
                Require(loaded.NavigateTo(item.Id) && Text(state) == states[item.Id], $"{what}: {item.Description} is another state.");
            return opened;
        }
        UndoRedoHistorySnapshot With(UndoHistoryArchive block) =>
            written with { Archives = written.Archives.Select(item => item.Id == block.Id ? block : item).ToArray() };

        // 50 to 99 are built on the damaged one; 100 is a whole state again.
        var opened = Check(With(Damage(closed, 50)), 50, "A change");
        Require(opened.Entries.Single(entry => entry.Id == inside[100].Id).ParentId == inside[49].Id, "Undo goes from there to the last good state.");
        Check(With(Damage(closed, 199)), 1, "The last change");
        Check(With(Damage(closed, 0)), 100, "The first whole state, which is the start of the history");
        Check(With(closed with { Data = closed.Data[..(closed.Data.Length / 2)] }), -1, "Half a block");
        Check(With(closed with { Data = [] }), 200, "A block without data");
        Check(With(closed with { UncompressedBytes = 1 }), 200, "A wrong size");
        Check(written with { Archives = [] }, written.Entries.Count - 1, "No block");
        // A state that this version refuses is left out when undo reaches it, and undo goes on to the one before.
        var place = current();
        var said = new List<string>();
        using (var refusing = new UndoRedoManager())
        {
            refusing.Configure(() => place, next => place = Text(next) == states[inside[30].Id] ? throw new InvalidDataException("no such node") : next);
            refusing.ActionPerformed += said.Add;
            refusing.LoadSnapshot(written.Open(current(), out var none));
            Require(none == 0 && refusing.NavigateTo(inside[31].Id) && refusing.Undo() && refusing.CurrentNodeId == inside[29].Id && Text(place) == states[inside[29].Id],
                "Undo steps over a state that is refused.");
            Require(said.Any(line => line.Contains("no such node")) && refusing.GetItems().Count == states.Count - 1 && refusing.Redo() &&
                    refusing.CurrentNodeId == inside[31].Id, "It is said, and the entry is gone.");
        }

        // Through the file: damaged text still opens, and the person is told.
        using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(new([], []));
        for (var step = 0; step < 5; step++) workspace.CreateNode(GraphNodeKind.Float);
        var file = JsonNode.Parse(Save(workspace))!;
        file["History"]!["Archives"]![0]!["Data"] = "no base64 !";
        var project = Load(Encoding.UTF8.GetBytes(file.ToJsonString()));
        Require(project.LostHistoryEntries == 5 && project.Graph.Nodes.Count == 5 && project.History!.Entries.Count == 1, "The graph opens without its damaged history.");
        foreach (var broken in new[] { "{}", "{\"Entries\":null}", "{\"Entries\":[null],\"Archives\":[null,{}]}", "5", "[]", "{\"Entries\":7}", "{\"RootId\":\"x\",\"Entries\":[{\"Id\":3}]}" })
        {
            file["History"] = JsonNode.Parse(broken);
            Require(Load(Encoding.UTF8.GetBytes(file.ToJsonString())) is { History: null, LostHistoryEntries: > 0, Graph.Nodes.Count: 5 }, $"History {broken}: the graph opens.");
        }
        Require(LocalizationService.Shared.Get("Messages.ProjectHistoryDamaged", "x", 5) is { } text && text.Contains('5') && !text.StartsWith("Messages."), "The message has a text.");
    }

    // ---- the choices ----------------------------------------------------------------------------------------------------

    private static byte[] Save(GraphWorkspaceViewModel workspace)
    {
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
        return stream.ToArray();
    }

    private static LoadedLiberaFxProject Load(byte[] bytes) => ProjectDocumentReader.LoadAsync(new MemoryStream(bytes)).GetAwaiter().GetResult();

    private static void Choices()
    {
        using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(new([], []));
        for (var step = 0; step < 30; step++) workspace.CreateNode(GraphNodeKind.Float);
        int Entries() => Load(Save(workspace)).History?.Entries.Count ?? 0;

        UndoHistoryPreferences.MaximumSavedEntries = 0;
        Require(Entries() == 31, "Save all.");
        UndoHistoryPreferences.MaximumSavedEntries = 10;
        var limited = JsonNode.Parse(Save(workspace))!["History"]!;
        Require(limited["Entries"]!.AsArray().Count == 10 && limited["Archives"]!.AsArray().Count == 1 &&
                limited["Entries"]!.AsArray().Count(entry => entry!["ArchiveId"] is not null) == 9, "The last ten, compressed; the current one is the graph.");
        Require(workspace.History.GetStats().TotalEntries == 31, "The open effect keeps all.");
        UndoHistoryPreferences.MaximumSavedEntries = UndoHistoryPreferences.SaveNone;
        var none = Save(workspace);
        Require(!JsonNode.Parse(none)!.AsObject().ContainsKey("History"), "\"Do not save\" writes no history field.");
        var loaded = Load(none);
        Require(loaded.History is null && loaded.LostHistoryEntries == 0 && loaded.Graph.Nodes.Count == 30, "Such a file opens, and nothing counts as lost.");
        Require(workspace.History.Undo() && workspace.History.Redo(), "Undo goes on in the open effect.");

        UndoHistoryPreferences.ProjectMaximumSavedEntries = 0;
        Require(Entries() == 31, "The project's \"save all\" goes before the person's \"do not save\".");
        UndoHistoryPreferences.ProjectMaximumSavedEntries = 5;
        Require(Entries() == 5, "The project's number goes first.");
        (UndoHistoryPreferences.MaximumSavedEntries, UndoHistoryPreferences.ProjectMaximumSavedEntries) = (0, UndoHistoryPreferences.SaveNone);
        Require(Entries() == 0, "The project's \"do not save\" goes before the person's \"save all\".");
        UndoHistoryPreferences.ProjectMaximumSavedEntries = null;

        var file = Encoding.UTF8.GetString(Save(workspace));
        Require(file.Split('\n').Count(line => line.StartsWith("{\"Id\":", StringComparison.Ordinal)) >= 30 + 31 && !file.Contains("\n  "),
            "Each node and each entry has a line, without indentation.");
    }

    private static void ProjectSetting()
    {
        var folder = Path.Combine(Path.GetTempPath(), $"lfx-history-{Guid.NewGuid():N}");
        Directory.CreateDirectory(folder);
        var settings = UndoHistorySettingsService.Shared;
        try
        {
            var profiles = new TeamProfilesService(Path.Combine(folder, "profiles.json"));
            var project = new ProjectHistorySettings(profiles);
            var path = profiles.ProjectSettingsPath(profiles.Active);
            Require(project is { Choice: 0, IsPersonal: true } && UndoHistoryPreferences.ProjectMaximumSavedEntries is null, "Each person decides at first.");
            project.Choice = 3;
            Require(UndoHistoryPreferences.ProjectMaximumSavedEntries == UndoHistoryPreferences.SaveNone && !project.IsPersonal &&
                    JsonNode.Parse(File.ReadAllText(path))!["undoHistory"]!["save"]!.GetValue<string>() == "none", "The choice is in the project settings file.");
            project.Choice = 2;
            project.EntriesText = "50";
            Require(project.IsLast && UndoHistoryPreferences.ProjectMaximumSavedEntries == 50 &&
                    new TeamProfilesService(Path.Combine(folder, "profiles.json")).Active.Settings.UndoHistory == new SavedUndoHistory("last", 50),
                "Another start reads the same number.");
            project.EntriesText = "0";
            Require(project.Status.Length > 0 && UndoHistoryPreferences.ProjectMaximumSavedEntries == 50, "0 entries are refused with a reason.");
            project.Choice = 0;
            Require(!File.ReadAllText(path).Contains("undoHistory") && UndoHistoryPreferences.ProjectMaximumSavedEntries is null, "Nothing is written when each person decides.");
            foreach (var bad in new[] { "{\"save\":\"some\"}", "{\"save\":\"last\"}", "{\"save\":\"none\",\"entries\":5}" })
            {
                File.WriteAllText(path, $"{{\"version\":1,\"undoHistory\":{bad}}}");
                try { ProjectSettingsFile.Load(path); }
                catch (InvalidDataException ex) when (ex.Message.Contains("undoHistory")) { continue; }
                throw new InvalidOperationException($"{bad} must be refused with the name of the setting.");
            }
            var before = (settings.SaveAll, settings.SaveLast, settings.MaximumText);
            settings.SaveNone = true;
            Require(settings is { SaveNone: true, SaveAll: false, SaveLast: false } && UndoHistoryPreferences.MaximumSavedEntries == UndoHistoryPreferences.SaveNone, "Do not save.");
            settings.MaximumText = "70";
            Require(settings.SaveLast && UndoHistoryPreferences.MaximumSavedEntries == 70, "A number means the last entries.");
            settings.SaveAll = true;
            Require(settings.SaveAll && settings.MaximumText == "70" && UndoHistoryPreferences.MaximumSavedEntries == 0, "Save all keeps the number for later.");
            if (before.SaveLast) settings.MaximumText = before.MaximumText; else if (!before.SaveAll) settings.SaveNone = true;
        }
        finally { Directory.Delete(folder, recursive: true); }
    }

    // ---- files on disk, through the editor ------------------------------------------------------------------------------

    private static void FilesOnDisk()
    {
        var folder = Path.Combine(Path.GetTempPath(), $"lfx-history-{Guid.NewGuid():N}");
        Directory.CreateDirectory(folder);
        try
        {
            var main = new MainViewModel();
            using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(new([], []));
            for (var step = 0; step < 5; step++) workspace.CreateNode(GraphNodeKind.Float);
            var saved = Save(workspace);
            OldFormOpensWithoutItsSteps(main, folder, saved);
            UnreadableHistoryIsSaid(main, folder, saved);
            InterruptedSaveKeepsTheOldFile(main, folder, saved);
        }
        finally { Directory.Delete(folder, recursive: true); }
    }

    private static T Wait<T>(Task<T> task)
    {
        while (!task.IsCompleted) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(1); }
        return task.GetAwaiter().GetResult();
    }

    private static byte[] OldForm(byte[] saved, int entries)
    {
        var file = JsonNode.Parse(saved)!;
        var list = file["History"]!["Entries"]!.AsArray();
        while (list.Count > entries) list.RemoveAt(list[0]!["Id"]!.GetValue<string>() == file["History"]!["CurrentNodeId"]!.GetValue<string>() ? 1 : 0);
        foreach (var entry in list) { entry!.AsObject().Remove("ArchiveId"); entry["State"] = new JsonObject { ["Nodes"] = new JsonArray(), ["Connections"] = new JsonArray() }; }
        return Encoding.UTF8.GetBytes(file.ToJsonString());
    }

    private static void OldFormOpensWithoutItsSteps(MainViewModel main, string folder, byte[] saved)
    {
        var path = Path.Combine(folder, "old.lfxproj");
        var old = OldForm(saved, 6);
        File.WriteAllBytes(path, old);
        bool Untouched() => File.ReadAllBytes(path).AsSpan().SequenceEqual(old);
        var note = LocalizationService.Shared.Get("Messages.ProjectHistoryOldForm", "old.lfxproj");
        Require(!note.StartsWith("Messages."), "The message has a text.");

        var answer = JsonNode.Parse(Wait(ProjectFileMcpTools.Open(main, path)))!;
        var document = main.ActiveDocument!;
        Require(document.FileName == "old.lfxproj" && document.Workspace.CreateSnapshot().Nodes.Count == 5 && !document.Workspace.History.CanUndo,
            "The graph opens, without its steps.");
        Require(answer["historyNote"]!.GetValue<string>() == note && !answer["isDirty"]!.GetValue<bool>() && main.FileStatus == note &&
                main.Log.Entries.Any(entry => entry.Message.Contains(note)), "The status line, the log and the MCP answer say so.");
        for (var turn = 0; turn < 20; turn++) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
        Require(!document.IsDirty && Untouched(), "It does not count as changed, and the file is as it was.");
        try { Wait(ProjectFileMcpTools.Save(main, path, overwrite: true)); throw new InvalidOperationException("Opening and saving removed the steps by the way."); }
        catch (McpException error) { Require(error.Message.Contains("undo steps") && Untouched(), "Without a change the file is not written, and the reason is said."); }
        Wait(ProjectFileMcpTools.Save(main, Path.Combine(folder, "copy.lfxproj")));
        Require(Untouched() && Load(File.ReadAllBytes(Path.Combine(folder, "copy.lfxproj"))) is { HistoryInOldForm: false, Graph.Nodes.Count: 5 }, "Another path is free.");

        document = Wait(main.OpenLocalProjectAsync(path));
        document.Workspace.CreateNode(GraphNodeKind.Float);
        answer = JsonNode.Parse(Wait(ProjectFileMcpTools.Save(main, path, overwrite: true)))!;
        Require(answer["historyNote"] is null && Load(File.ReadAllBytes(path)) is { HistoryInOldForm: false, LostHistoryEntries: 0, Graph.Nodes.Count: 6 }, "An edit is saved.");
        Require(Load(OldForm(saved, 1)) is { HistoryInOldForm: false, LostHistoryEntries: 0, History.Entries.Count: 1, Graph.Nodes.Count: 5 }, "A file with one state has nothing to leave out.");
    }

    private static void UnreadableHistoryIsSaid(MainViewModel main, string folder, byte[] saved)
    {
        var path = Path.Combine(folder, "damaged.lfxproj");
        var file = JsonNode.Parse(saved)!;
        file["History"] = "gone";
        File.WriteAllText(path, file.ToJsonString());
        var document = Wait(main.OpenLocalProjectAsync(path));
        Require(document.Workspace.CreateSnapshot().Nodes.Count == 5 &&
                main.FileStatus == LocalizationService.Shared.Get("Messages.ProjectHistoryUnreadable", "damaged.lfxproj", 1), "The graph opens, and it is said that the history could not be read.");
    }

    private static void InterruptedSaveKeepsTheOldFile(MainViewModel main, string folder, byte[] saved)
    {
        var path = Path.Combine(folder, "kept.lfxproj");
        File.WriteAllBytes(path, saved);
        var document = Wait(main.OpenLocalProjectAsync(path));
        document.Workspace.CreateNode(GraphNodeKind.Float);
        // The new file is complete beside the old one, and the save ends there.
        try
        {
            var write = MainViewModel.WriteLocalFileAtomicallyAsync(path, new byte[1000], beforeReplacing: () =>
            {
                Require(File.ReadAllBytes(path).AsSpan().SequenceEqual(saved) && Directory.GetFiles(folder, "*.tmp").Length == 1, "Until then the old file is whole.");
                throw new IOException("interrupted");
            });
            while (!write.IsCompleted) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(1); }
            write.GetAwaiter().GetResult();
            throw new InvalidOperationException("The interruption must be reported.");
        }
        catch (IOException error) when (error.Message == "interrupted") { }
        Require(File.ReadAllBytes(path).AsSpan().SequenceEqual(saved) && Directory.GetFiles(folder, "*.tmp").Length == 0, "The old file is whole, and nothing is left beside it.");
        if (OperatingSystem.IsWindows())
        {
            // The editor's own save, while another program holds the file.
            using (new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read))
                try { Wait(main.SaveLocalProjectAsync(path, overwrite: true)); throw new InvalidOperationException("The save cannot succeed."); }
                catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
            Require(File.ReadAllBytes(path).AsSpan().SequenceEqual(saved) && document.IsDirty, "The old file is whole, and the effect still counts as not saved.");
        }
        Wait(main.SaveLocalProjectAsync(path, overwrite: true));
        Require(Load(File.ReadAllBytes(path)).Graph.Nodes.Count == 6, "The next save succeeds.");
    }

    // ---- a recorded history ---------------------------------------------------------------------------------------------

    private static void Replay(string path)
    {
        var budget = UndoHistoryPreferences.MemoryBudgetBytes;
        using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var ids = new Dictionary<string, Guid>();
        var watch = new Stopwatch();
        long text = 0;
        foreach (var line in File.ReadLines(path))
        {
            var item = JsonDocument.Parse(line).RootElement;
            var stateText = item.GetProperty("state").GetRawText();
            text += stateText.Length;
            var state = JsonSerializer.Deserialize<GraphSnapshot>(stateText, Json)!;
            var id = item.GetProperty("id").GetString()!;
            if (item.GetProperty("parent").GetString() is not { } parent) { workspace.InitializeFromSnapshot(state); workspace.History.Clear(); }
            else
            {
                if (workspace.History.CurrentNodeId != ids[parent]) workspace.History.NavigateTo(ids[parent]);
                var before = workspace.CreateSnapshot();
                watch.Start();
                workspace.History.Execute(new ReplaceGraphSnapshotCommand(workspace, before, state, item.GetProperty("name").GetString()!));
                watch.Stop();
                Dispatcher.UIThread.RunJobs();
            }
            ids[id] = workspace.History.CurrentNodeId;
        }
        workspace.History.PendingCompressionTask.GetAwaiter().GetResult();
        Dispatcher.UIThread.RunJobs();
        var stats = workspace.History.GetStats();
        Console.WriteLine($"{ids.Count} entries, {text / 1e6:F1} MB of states as text; replayed in {watch.Elapsed.TotalSeconds:F1} s ({watch.Elapsed.TotalMilliseconds / ids.Count:F1} ms an edit)");
        Console.WriteLine($"in memory: {stats.TotalEntries} entries kept with a budget of {budget >> 20} MB, estimated {stats.EstimatedMemoryBytes / 1e6:F1} MB, {stats.CompressedEntries} in {stats.ArchiveCount} blocks");
        byte[] bytes = [];
        for (var round = 0; round < 3; round++)
        {
            var save = Stopwatch.StartNew();
            bytes = Save(workspace);
            save.Stop();
            var open = Stopwatch.StartNew();
            var project = Load(bytes);
            open.Stop();
            using var second = new GraphWorkspaceViewModel(new UndoRedoManager());
            second.InitializeFromSnapshot(project.Graph);
            var into = Stopwatch.StartNew();
            second.History.LoadSnapshot(project.History!);
            into.Stop();
            Console.WriteLine($"file {bytes.Length / 1e6:F2} MB; save {save.ElapsedMilliseconds} ms, read {open.ElapsedMilliseconds} ms, into the editor {into.ElapsedMilliseconds} ms, lost {project.LostHistoryEntries}");
            if (round > 0) continue;
            var original = workspace.History.CreateSnapshot().Entries;
            var loaded = second.History.CreateSnapshot().Entries.ToDictionary(entry => entry.Id);
            Require(original.Count == loaded.Count && original.All(entry =>
                    Text(entry.State with { AssetId = null }) == Text(loaded[entry.Id].State with { AssetId = null })), "A state is not identical.");
            Console.WriteLine($"all {original.Count} states identical");
        }
        var history = JsonNode.Parse(bytes)!["History"]!;
        Console.WriteLine($"history {history.ToJsonString().Length / 1e6:F2} MB, of it blocks {history["Archives"]!.ToJsonString().Length / 1e6:F2} MB in {history["Archives"]!.AsArray().Count}");
        UndoHistoryPreferences.MaximumSavedEntries = UndoHistoryPreferences.SaveNone;
        try { Console.WriteLine($"not saved: {Save(workspace).Length / 1e6:F2} MB"); }
        finally { UndoHistoryPreferences.MaximumSavedEntries = 0; }
    }

    private sealed class Change(string name, Action apply) : IUndoableCommand
    {
        public string Description => name;
        public void Execute() => apply();
        public void Undo() => throw new InvalidOperationException("History restores stored states.");
    }

    private static void Require(bool condition, string message)
    { if (!condition) throw new InvalidOperationException(message); }
}
