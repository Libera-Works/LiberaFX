using LiberaFx.Services.Assets;
using System.Collections.Concurrent;
using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Serialization;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;

internal static class UndoHistoryArchiveTests
{
    public static void Run()
    {
        RunCoreArchiveTests();
        RunLargeGraphBenchmark();
        RunMemoryBudgetAndPruningTests();
        RunCompressionSafetyAndDisposalTests();
        RunHistoryPaneAndSettingsTests();
        RunStatusLineTests();
        RunFailedCompoundTests();
        Console.WriteLine("Undo history archives, memory budget, benchmarks, and safety tests passed.");
    }

    // The status line speaks of the history only after undo, redo or a jump in it, not after an edit that restores a whole graph.
    private static void RunStatusLineTests()
    {
        var restored = LocalizationService.Shared.Get("Messages.HistoryRestored");
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(BundledSamples.Open("CpuFountain"));
        var renderer = GraphNodeDefinition.All.First(item => CpuParticleSchema.IsRenderer(item.Kind));
        void AddRenderer(GraphWorkspaceViewModel level, string where)
        {
            var before = level.Nodes.Count;
            LiberaFx.Views.Graph.CpuParticleFlowView.AddRenderer(level, renderer);
            Require(level.Nodes.Count > before, "A renderer was added " + where);
            Require(graph.ConnectionStatus != restored && level.ConnectionStatus != restored, "After a new renderer the status line speaks of the history: " + where);
        }
        void Seed(uint value)
        {
            graph.SetRootSeed(new(SeedSource.Fixed, value));
            Require(graph.ConnectionStatus != restored, "After an edit of the effect the status line speaks of the history.");
        }

        var particle = graph.Nodes.First(node => node.Definition.TypeName == "CpuParticle");
        AddRenderer(graph.OpenInlineGraph(particle), "in a card view inside the graph");
        graph.EnterGraph(particle);
        AddRenderer(graph, "in the particle's own view");
        Seed(5);
        Require(graph.History.Undo() && graph.ConnectionStatus == restored, "Undo says so.");
        Require(graph.History.Redo() && graph.ConnectionStatus == restored, "Redo says so.");
        Seed(6);
        Require(graph.History.NavigateTo(graph.History.CreateSnapshot().Entries[0].Id) && graph.ConnectionStatus == restored, "A jump says so.");
    }

    // Several edits are one step. When a later one fails, the document is as it was before the first, and the error of the one that failed is the one that is told.
    private static void RunFailedCompoundTests()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(BundledSamples.Open("CpuFountain"));
        var particle = graph.Nodes.First(node => node.Definition.TypeName == "CpuParticle");
        graph.CreateNode(GraphNodeKind.Float, 10, 20);
        graph.CreateNode(GraphNodeKind.Float, 10, 90);
        graph.History.Undo(); // there is something to redo

        void Fail() // two nodes with one id
        {
            var document = graph.CreateSnapshot();
            graph.ExecuteEdit(new ReplaceGraphSnapshotCommand(graph, document, document with { Nodes = [.. document.Nodes, document.Nodes[0]] }, "fails"));
        }
        string Error(Action action)
        {
            try { action(); }
            catch (Exception error)
            {
                Require(error.Data.Count == 0, "The document was not restored: " + error.Data[CompositeUndoableCommand.RecoveryErrorsKey]);
                return error.GetType().Name + ": " + error.Message;
            }
            throw new InvalidOperationException("The edit must fail.");
        }

        var real = Error(Fail);
        Action[] edits = [() => graph.MoveNode(graph.GetNode(particle.Id), 777, 555), () => graph.OpenInlineGraph(graph.GetNode(particle.Id)).CreateNode(new("CpuParticleLightRenderer"), 30, 40)];
        for (var good = 1; good <= edits.Length; good++)
        {
            var (before, step, revision, steps) = (graph.CreateSnapshot(), graph.History.CurrentNodeId, graph.History.TimelineRevisionId, graph.History.GetItems().Count);
            var changed = false;
            var told = Error(() => graph.History.RunCompound("several", () =>
            {
                foreach (var edit in edits.Take(good)) edit();
                changed = !GraphSnapshot.ContentEquals(before, graph.CreateSnapshot());
                Fail();
            }));
            Require(changed, $"The first {good} edits changed nothing: {told}");
            Require(told == real, $"After {good} good edits the message must be '{real}', not '{told}'.");
            Require(GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), $"After {good} good edits and one that failed the document must be as before.");
            Require(graph.Nodes.Select(node => (node.Id, node.X, node.Y)).SequenceEqual(before.Nodes.Where(node => !GraphLayers.IsHidden(node.Kind)).Select(node => (node.Id, node.X, node.Y))), "The cards must be as before.");
            Require(graph.History.CurrentNodeId == step && graph.History.TimelineRevisionId == revision && graph.History.GetItems().Count == steps && graph.History.CanRedo, "A step that failed must leave nothing in the history.");
            Require(graph.ConnectionStatus != LocalizationService.Shared.Get("Messages.HistoryRestored"), "After a step that failed the status line speaks of the history.");
        }
        Require(graph.History.Redo() && graph.History.Undo(), "The history must go on as before.");
    }

    private static void RunCoreArchiveTests()
    {
        var id = Guid.NewGuid();
        GraphSnapshot State(int value) => new([new(id, GraphNodeKind.Float, "Value", 0, 0,
            "Float", GraphPortCategory.Parameter, Parameters:
            [new("value", "float", JsonSerializer.SerializeToElement((double)value))])], []);
        var current = State(0);
        var publish = new ConcurrentQueue<Action>();
        using var history = new UndoRedoManager();
        history.Configure(() => current, state => current = state, publish.Enqueue);
        for (var i = 1; i <= 450; i++)
        {
            var state = State(i);
            history.Execute(new Change(() => current = state));
        }
        var timer = Stopwatch.StartNew();
        while (history.CreateSnapshot().Archives.Count == 0 && timer.Elapsed < TimeSpan.FromSeconds(10))
        {
            while (publish.TryDequeue(out var action)) action();
            Thread.Sleep(5);
        }
        var snapshot = history.CreateSnapshot();
        Require(snapshot.Entries.Count == 451 && snapshot.Archives.Count > 0, "Cold history was not compressed or entries were lost.");
        var block = snapshot.Archives[0];
        Require(block.Count == 200 && block.Data.Length < block.UncompressedBytes,
            "Ordinary history must pack 200 complete states into a smaller block.");
        var revision = history.TimelineRevisionId;
        var display = history.GetDisplayItems();
        Require(display.Count < snapshot.Entries.Count && display.Any(item => item.IsArchive && item.ArchiveCount == 200),
            "The History window must replace a cold block with one expandable item.");
        history.ToggleArchive(block.Id);
        Require(history.GetDisplayItems().Count > display.Count && history.TimelineRevisionId == revision,
            "Expanding history must reveal entries without dirtying the document.");
        history.ToggleArchive(block.Id);
        var json = new JsonSerializerOptions { Converters = { new JsonStringEnumConverter() } };
        var saved = JsonSerializer.SerializeToUtf8Bytes(snapshot.Pack(), json);
        var restored = JsonSerializer.Deserialize<UndoRedoHistorySnapshot>(saved, json)!.Open(current, out var lost);
        Require(lost == 0, "Saving lost history entries.");
        using var loaded = new UndoRedoManager();
        loaded.Configure(() => current, state => current = state);
        loaded.LoadSnapshot(restored);
        var target = restored.Entries[100];
        Require(loaded.NavigateTo(target.Id) && GraphSnapshot.ContentEquals(current, State(100)),
            "Navigating an archived entry must restore its exact graph after save/reload.");
        Require(loaded.Undo() && SavedGraph.Same(current, State(99)) &&
            loaded.Redo() && GraphSnapshot.ContentEquals(current, State(100)), "Undo/Redo failed across an archive.");
        loaded.Execute(new Change(() => current = State(999)));
        Require(loaded.GetItems().Count == 452, "Branching from archived history discarded existing futures.");
        var maximum = UndoHistoryPreferences.MaximumSavedEntries;
        try
        {
            UndoHistoryPreferences.MaximumSavedEntries = 10;
            var limited = loaded.CreateSnapshot(forSaving: true);
            Require(limited.Entries.Count == 10 && loaded.CreateSnapshot().Entries.Count == 452,
                "The saved-history limit must leave the open document's full Undo history intact.");
            using var limitedManager = new UndoRedoManager();
            limitedManager.Configure(() => current, state => current = state);
            limitedManager.LoadSnapshot(limited);
            Require(GraphSnapshot.ContentEquals(current, State(999)), "A finite save limit changed the current graph.");
        }
        finally { UndoHistoryPreferences.MaximumSavedEntries = maximum; }
        var corrupt = block with { UncompressedBytes = 1, Data = block.Data.ToArray() };
        try { corrupt.Read(0); throw new InvalidOperationException("An invalid compressed block was accepted."); }
        catch (InvalidDataException) { }
    }

    private static void RunLargeGraphBenchmark()
    {
        var savedBudget = UndoHistoryPreferences.MemoryBudgetBytes;
        try
        {
            UndoHistoryPreferences.MemoryBudgetBytes = 0; // Measure full uncompressed -> compressed cycle without pruning.
            const int nodeCount = 120;
            var nodeIds = Enumerable.Range(0, nodeCount).Select(_ => Guid.NewGuid()).ToArray();
            var connections = Enumerable.Range(0, nodeCount - 1)
                .Select(i => new GraphConnectionSnapshot(nodeIds[i], nodeIds[i + 1], "input", "output"))
                .ToArray();
            var largeBlobPrefix = new string('A', 4096);

            GraphSnapshot BuildLargeState(int step)
            {
                var nodes = new GraphNodeSnapshot[nodeCount];
                for (var i = 0; i < nodeCount; i++)
                {
                    var parameters = i == 0
                        ? new[]
                        {
                            new NodeParameterSnapshot("pointSetPayload", "string", JsonSerializer.SerializeToElement($"{largeBlobPrefix}-{step}")),
                            new NodeParameterSnapshot("step", "float", JsonSerializer.SerializeToElement((double)step))
                        }
                        : [new NodeParameterSnapshot("value", "float", JsonSerializer.SerializeToElement((double)(step + i)))];
                    nodes[i] = new GraphNodeSnapshot(nodeIds[i], GraphNodeKind.Float, $"Node_{i}", i * 24, (i % 8) * 16,
                        "Float", GraphPortCategory.Parameter, Parameters: parameters);
                }
                return new GraphSnapshot(nodes, connections);
            }

            var current = BuildLargeState(0);
            var publish = new ConcurrentQueue<Action>();
            using var history = new UndoRedoManager();
            history.Configure(() => current, state => current = state, publish.Enqueue);

            var editWatch = Stopwatch.StartNew();
            for (var i = 1; i <= 420; i++)
            {
                var next = BuildLargeState(i);
                history.Execute(new Change(() => current = next));
            }
            editWatch.Stop();
            var beforeCompressionStats = history.GetStats();
            Require(beforeCompressionStats.TotalEntries == 421 && beforeCompressionStats.EstimatedMemoryBytes > 10 * 1024 * 1024,
                "Large graph benchmark did not record expected uncompressed memory.");

            var compressWatch = Stopwatch.StartNew();
            while (history.GetStats().ArchiveCount == 0 && compressWatch.Elapsed < TimeSpan.FromSeconds(15))
            {
                while (publish.TryDequeue(out var action)) action();
                Thread.Sleep(5);
            }
            compressWatch.Stop();
            var afterCompressionStats = history.GetStats();
            Require(afterCompressionStats.ArchiveCount >= 1 && afterCompressionStats.CompressedEntries >= 200,
                "Large graph history did not compress cold blocks.");
            Require(afterCompressionStats.EstimatedMemoryBytes < beforeCompressionStats.EstimatedMemoryBytes,
                "Compressed history memory must be smaller than uncompressed history memory.");

            var archivedEntry = history.GetItems()[50];
            var restoreWatch = Stopwatch.StartNew();
            Require(history.NavigateTo(archivedEntry.Id), "Failed to navigate to archived large graph state.");
            restoreWatch.Stop();
            Require(GraphSnapshot.ContentEquals(current, BuildLargeState(50)),
                "Restored large graph state did not match original snapshot.");

            Console.WriteLine(
                $"[Benchmark] Large graph ({nodeCount} nodes, 421 states): " +
                $"raw={beforeCompressionStats.EstimatedMemoryBytes / (1024.0 * 1024.0):F2} MB, " +
                $"compressed={afterCompressionStats.EstimatedMemoryBytes / (1024.0 * 1024.0):F2} MB, " +
                $"edit={editWatch.ElapsedMilliseconds} ms, compress={compressWatch.ElapsedMilliseconds} ms, " +
                $"restore={restoreWatch.ElapsedMilliseconds} ms");
        }
        finally
        {
            UndoHistoryPreferences.MemoryBudgetBytes = savedBudget;
        }
    }

    private static void RunMemoryBudgetAndPruningTests()
    {
        var savedBudget = UndoHistoryPreferences.MemoryBudgetBytes;
        try
        {
            var id = Guid.NewGuid();
            var payload = new string('X', 8192);
            GraphSnapshot State(int value) => new([new(id, GraphNodeKind.Float, "Value", 0, 0,
                "Float", GraphPortCategory.Parameter, Parameters:
                [
                    new("value", "float", JsonSerializer.SerializeToElement((double)value)),
                    new("blob", "string", JsonSerializer.SerializeToElement($"{payload}-{value}"))
                ])], []);

            UndoHistoryPreferences.MemoryBudgetBytes = 0;
            var current = State(0);
            using var history = new UndoRedoManager();
            history.Configure(() => current, state => current = state);

            for (var i = 1; i <= 4; i++)
            {
                var next = State(i);
                history.Execute(new Change(() => current = next));
            }
            var pinnedId = history.CurrentNodeId;
            history.SetPinned(pinnedId, true);

            // Create an older side branch from step 2.
            var branchParent = history.GetItems()[2];
            Require(history.NavigateTo(branchParent.Id), "Could not navigate to branch parent.");
            var branchState = State(100);
            history.Execute(new Change(() => current = branchState));
            var oldBranchLeafId = history.CurrentNodeId;

            // Return to pinned state and add more edits.
            Require(history.NavigateTo(pinnedId), "Could not return to pinned node.");
            for (var i = 5; i <= 25; i++)
            {
                var next = State(i);
                history.Execute(new Change(() => current = next));
            }

            // Now enforce a tight memory budget (~100 KB, enough for ~5-6 states).
            const long tightBudget = 100 * 1024;
            UndoHistoryPreferences.MemoryBudgetBytes = tightBudget;
            var removed = history.EnforceMemoryBudget();
            Require(removed > 0, "Enforcing a tight memory budget must prune unpinned states.");

            var stats = history.GetStats();
            Require(stats.EstimatedMemoryBytes <= tightBudget,
                $"Estimated memory ({stats.EstimatedMemoryBytes}) still exceeded tight budget ({tightBudget}).");
            var remainingIds = history.GetItems().Select(item => item.Id).ToHashSet();
            Require(!remainingIds.Contains(oldBranchLeafId), "Old unpinned branch should be pruned first.");
            Require(remainingIds.Contains(pinnedId), "Pinned state must survive memory-budget pruning.");
            Require(remainingIds.Contains(history.CurrentNodeId), "Current state must survive memory-budget pruning.");
            Require(history.NavigateTo(pinnedId) && GraphSnapshot.ContentEquals(current, State(4)),
                "Pinned state must remain restorable after pruning.");
            Require(history.Redo() || history.Undo(), "History navigation must remain valid after pruning.");
        }
        finally
        {
            UndoHistoryPreferences.MemoryBudgetBytes = savedBudget;
        }
    }

    private static void RunCompressionSafetyAndDisposalTests()
    {
        var savedBudget = UndoHistoryPreferences.MemoryBudgetBytes;
        try
        {
            UndoHistoryPreferences.MemoryBudgetBytes = 0;
            var id = Guid.NewGuid();
            GraphSnapshot State(int value) => new([new(id, GraphNodeKind.Float, "Value", 0, 0,
                "Float", GraphPortCategory.Parameter, Parameters:
                [new("value", "float", JsonSerializer.SerializeToElement((double)value))])], []);

            // 1. Cancellation during background compression via Clear().
            var current = State(0);
            var publish = new ConcurrentQueue<Action>();
            using var cancelManager = new UndoRedoManager();
            using var compressionStarted = new ManualResetEventSlim(false);
            using var allowCompressionFinish = new ManualResetEventSlim(false);
            CancellationToken observedToken = default;

            cancelManager.CompressionOverride = (states, token) =>
            {
                observedToken = token;
                compressionStarted.Set();
                allowCompressionFinish.Wait(TimeSpan.FromSeconds(5));
                token.ThrowIfCancellationRequested();
                return UndoHistoryArchive.Compress(states, token);
            };
            cancelManager.Configure(() => current, state => current = state, publish.Enqueue);
            for (var i = 1; i <= 405; i++)
            {
                var next = State(i);
                cancelManager.Execute(new Change(() => current = next));
            }
            Require(compressionStarted.Wait(TimeSpan.FromSeconds(5)), "Background compression did not start.");
            cancelManager.Clear();
            allowCompressionFinish.Set();
            cancelManager.PendingCompressionTask.GetAwaiter().GetResult();
            while (publish.TryDequeue(out var action)) action();
            Require(observedToken.IsCancellationRequested, "Clear() must cancel in-flight background compression.");
            Require(cancelManager.GetStats().ArchiveCount == 0 && cancelManager.GetStats().TotalEntries == 1,
                "Cancelled compression must not attach stale archives after Clear().");

            // 2. Disposal on document close cancels in-flight compression and detaches state.
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(State(0));
            using var docStarted = new ManualResetEventSlim(false);
            using var docRelease = new ManualResetEventSlim(false);
            CancellationToken docToken = default;
            workspace.History.CompressionOverride = (states, token) =>
            {
                docToken = token;
                docStarted.Set();
                docRelease.Wait(TimeSpan.FromSeconds(5));
                token.ThrowIfCancellationRequested();
                return UndoHistoryArchive.Compress(states, token);
            };
            var document = new GraphDocumentViewModel(workspace);
            for (var i = 1; i <= 405; i++)
            {
                var next = State(i);
                workspace.History.Execute(new Change(() => current = next));
            }
            Require(docStarted.Wait(TimeSpan.FromSeconds(5)), "Document compression did not start.");
            document.Dispose();
            docRelease.Set();
            workspace.History.PendingCompressionTask.GetAwaiter().GetResult();
            FlushUiThread();
            Require(workspace.History.IsDisposed && docToken.IsCancellationRequested,
                "Closing/disposing a document must dispose UndoRedoManager and cancel compression.");
            Require(!workspace.History.Undo()
                && !workspace.History.Redo()
                && !workspace.History.NavigateTo(Guid.NewGuid())
                && !workspace.History.DeleteNode(Guid.NewGuid())
                && workspace.History.EnforceMemoryBudget() == 0,
                "Disposed UndoRedoManager operations must safely no-op and return false/0.");
            workspace.History.SetPinned(Guid.NewGuid(), true);
            workspace.History.Execute(new Change(() => { }));
            workspace.History.RunCompound("noop", () => { });
            workspace.History.Clear();

            // 3. Compression failure keeps states uncompressed and usable.
            var failCurrent = State(0);
            var failPublish = new ConcurrentQueue<Action>();
            using var failManager = new UndoRedoManager();
            failManager.CompressionOverride = (_, _) => throw new IOException("Simulated disk/compression failure.");
            failManager.Configure(() => failCurrent, state => failCurrent = state, failPublish.Enqueue);
            for (var i = 1; i <= 405; i++)
            {
                var next = State(i);
                failManager.Execute(new Change(() => failCurrent = next));
            }
            failManager.PendingCompressionTask.GetAwaiter().GetResult();
            while (failPublish.TryDequeue(out var action)) action();
            Require(failManager.CompressionFailureCount == 1 && failManager.LastCompressionError is not null,
                "Compression failure was not recorded.");
            Require(failManager.GetStats().ArchiveCount == 0 && failManager.GetStats().TotalEntries == 406,
                "Compression failure must leave all history entries uncompressed and intact.");
            Require(failManager.Undo() && GraphSnapshot.ContentEquals(failCurrent, State(404)),
                "Undo must still work after compression failure.");
        }
        finally
        {
            UndoHistoryPreferences.MemoryBudgetBytes = savedBudget;
        }
    }

    private static void RunHistoryPaneAndSettingsTests()
    {
        var savedBudget = UndoHistoryPreferences.MemoryBudgetBytes;
        var settings = UndoHistorySettingsService.Shared;
        var savedUnlimited = settings.UnlimitedMemory;
        var savedText = settings.MemoryBudgetMegabytesText;
        try
        {
            settings.MemoryBudgetMegabytesText = "32";
            Require(settings.MemoryBudgetMegabytes == 32 && UndoHistoryPreferences.MemoryBudgetBytes == 32L * 1024L * 1024L,
                "Settings did not apply memory budget.");
            settings.MemoryBudgetMegabytesText = "1";
            Require(!string.IsNullOrEmpty(settings.Status), "Invalid memory budget should report a status error.");
            settings.UnlimitedMemory = true;
            Require(settings.UnlimitedMemory && UndoHistoryPreferences.MemoryBudgetBytes == 0,
                "Unlimited memory toggle did not update UndoHistoryPreferences.");
            settings.UnlimitedMemory = false;
            settings.MemoryBudgetMegabytesText = "64";

            using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(new GraphSnapshot([], []));
            var activeGraph = new ActiveGraphProvider(workspace);
            using var pane = new HistoryPaneViewModel(activeGraph);
            FlushUiThread();
            Require(pane.StateCount == 1 && pane.EstimatedMemoryBytes > 0 && !string.IsNullOrWhiteSpace(pane.MemorySummary),
                "HistoryPaneViewModel must expose state count and memory usage summary.");

            // With the panel open, each edit made the views of all entries again.
            for (var edit = 0; edit < 6; edit++) workspace.CreateNode(GraphNodeKind.Float, edit * 100, 0);
            FlushUiThread();
            var before = pane.Entries.ToArray();
            workspace.CreateNode(GraphNodeKind.Float, 700, 0);
            FlushUiThread();
            Require(pane.Entries.Count == before.Length + 1 && pane.Entries.Take(before.Length - 1).SequenceEqual(before.Take(before.Length - 1)),
                "An edit must keep the entries that stay as they are.");
            workspace.History.Undo();
            workspace.History.Undo();
            workspace.CreateNode(GraphNodeKind.Add, 0, 300); // a branch
            workspace.History.SetPinned(workspace.History.CurrentNodeId, true);
            FlushUiThread();
            using var fresh = new HistoryPaneViewModel(activeGraph);
            string Shown(HistoryPaneViewModel shown) => string.Join("|", shown.Entries.Select(entry => (entry.Id, entry.Description, entry.IsCurrent, entry.IsPinned, entry.X, entry.Y))) +
                string.Join("|", shown.Edges) + string.Join("|", shown.PinnedEntries.Select(entry => entry.Id));
            Require(Shown(pane) == Shown(fresh) && pane.PinnedEntries.Count == 1, "The panel must show what a panel opened now shows.");
            VerifyLanguage();
        }
        finally
        {
            if (savedUnlimited)
            {
                settings.UnlimitedMemory = true;
            }
            else
            {
                settings.UnlimitedMemory = false;
                settings.MemoryBudgetMegabytesText = savedText;
            }
            UndoHistoryPreferences.MemoryBudgetBytes = savedBudget;
        }
    }

    /// <summary>The steps, the first state and the names of the branches are in the language of the editor; the file keeps the same words in every language.</summary>
    private static void VerifyLanguage()
    {
        var text = LocalizationService.Shared;
        var before = text.SelectedLanguage;
        try
        {
            text.SelectedLanguage = text.Languages.Single(item => item.Id == "ja");
            using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(new GraphSnapshot([], []));
            using var pane = new HistoryPaneViewModel(new ActiveGraphProvider(workspace));
            var value = workspace.CreateNode(GraphNodeKind.Float, 0, 0);
            var sum = workspace.CreateNode(GraphNodeKind.Add, 300, 0);
            Require(workspace.TryConnectNodes(value, sum, out _, "a"), "Connect a value.");
            workspace.RenameNode(value, "Speed");
            workspace.DeleteNode(sum);
            workspace.History.Undo();
            workspace.History.Undo();
            workspace.CreateNode(GraphNodeKind.Float, 600, 0); // a branch
            FlushUiThread();
            var shown = pane.Entries.SelectMany(entry => new[] { entry.Description, entry.BranchName }).Append(pane.CurrentDescription).Append(pane.CurrentBranch).Distinct().ToArray();
            var english = shown.Where(line => !line.Any(letter => letter > 0x3000)).ToArray();
            Require(english.Length == 0, "The history of the Japanese editor is English: " + string.Join(" | ", english));
            var stored = System.Text.Json.JsonSerializer.Serialize(workspace.History.CreateSnapshot());
            Require(stored.Contains("\"Start\"") && stored.Contains("\"Main\"") && stored.Contains("\"Branch "), "The file keeps the names that nobody typed as they were.");

            text.SelectedLanguage = text.Languages.Single(item => item.Id == "en");
            FlushUiThread();
            Require(pane.Entries.Any(entry => entry.Description == "Start") && pane.Entries.Any(entry => entry.BranchName == "Main") && pane.CurrentBranch.StartsWith("Branch "),
                "The first state and the branches follow the language: " + string.Join(" | ", pane.Entries.Select(entry => entry.Description + "/" + entry.BranchName)) + " | " + pane.CurrentBranch);
        }
        finally { text.SelectedLanguage = before; }
    }

    private static void FlushUiThread()
    {
        var frame = new DispatcherFrame();
        Dispatcher.UIThread.Post(() => frame.Continue = false, DispatcherPriority.Background);
        Dispatcher.UIThread.PushFrame(frame);
    }

    private sealed class Change(Action apply) : IUndoableCommand
    {
        public string Description => "Edit value";
        public void Execute() => apply();
        public void Undo() => throw new InvalidOperationException("History must restore stored states.");
    }

    private static void Require(bool condition, string message)
    { if (!condition) throw new InvalidOperationException(message); }
}
