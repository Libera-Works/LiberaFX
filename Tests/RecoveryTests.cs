using System.Diagnostics;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Recovery;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Windows;

/// <summary>#575: what an editor that ends without saving leaves behind, and how the next one gives it back.</summary>
internal static class RecoveryTests
{
    private static string _folder = "";

    public static void Run()
    {
        _folder = Path.Combine(AppDataDirectory.Root, "recovery-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(_folder);
        try
        {
            CopiesComeAndGo();
            AFailureIsSaidOnce();
            TheSettingsAreKept();
            EditorsDoNotMix();
            AKilledEditorLeavesItsWork();
            KilledWhileWriting("copy");
            KilledWhileWriting("save");
            TheFileDecidesWhereItIsSaved();
            PathsOfOtherEffectsStay();
            TheWindowAsks();
            ThePauseIsShort();
        }
        finally
        {
            // A store that a failed test left open still holds its lock file; the failure itself is what counts.
            try { Directory.Delete(_folder, recursive: true); } catch (IOException) { }
        }
        Console.WriteLine("Recovery passed.");
    }

    // ---- The other process: an editor that is stopped by its id.

    public static void RunChild(string root, string mode, string file)
    {
        var main = Editor(root);
        var first = Wait(main.OpenLocalProjectAsync(file));
        if (mode == "edit")
        {
            Touch(first, 111);
            main.NewDocumentCommand.Execute(null);
            Touch(main.ActiveDocument!, 222);
            main.Recovery!.CopyChanged();
            Wait(main.Recovery.Settled());
            Console.WriteLine("ready");
            for (;;) Pump();
        }
        for (var count = 1; ; count++)
        {
            Touch(first, count);
            if (mode == "save") Wait(main.SaveLocalProjectAsync(file, overwrite: true));
            else
            {
                main.Recovery!.CopyChanged();
                Wait(main.Recovery.Settled());
            }
            Console.WriteLine(count);
        }
    }

    private static (Process Process, Func<string> Last) Start(string root, string mode, string file)
    {
        var start = new ProcessStartInfo(Environment.ProcessPath!) { RedirectStandardOutput = true, UseShellExecute = false };
        // The tests run as an exe or as "dotnet tests.dll".
        if (Path.GetFileNameWithoutExtension(start.FileName).Equals("dotnet", StringComparison.OrdinalIgnoreCase))
            start.ArgumentList.Add(typeof(RecoveryTests).Assembly.Location);
        foreach (var argument in new[] { "--recovery-child", root, mode, file }) start.ArgumentList.Add(argument);
        var process = Process.Start(start)!;
        var last = "";
        process.OutputDataReceived += (_, line) => { if (line.Data is { Length: > 0 } text) last = text; };
        process.BeginOutputReadLine();
        return (process, () => last);
    }

    private static void Kill(Process process)
    {
        process.Kill();
        process.WaitForExit();
    }

    private static void Until(Func<bool> reached, Process process)
    {
        for (var clock = Stopwatch.StartNew(); !reached(); Thread.Sleep(1))
            Require(clock.Elapsed.TotalSeconds < 120 && !process.HasExited, "The other editor did not get going.");
    }

    private static void AKilledEditorLeavesItsWork()
    {
        var (root, file) = (Root(), Project("Killed"));
        var before = File.ReadAllBytes(file);
        var (process, last) = Start(root, "edit", file);
        using (process)
        {
            Until(() => last() == "ready", process);
            using (var other = new RecoveryStore(root)) Require(other.TakeLeftovers().Count == 0, "The work of an editor that runs is no leftover.");
            Kill(process);
        }
        Require(File.ReadAllBytes(file).SequenceEqual(before), "The author's file must stay as it was.");
        var main = Editor(root);
        var work = Wait(main.FindRecoveredWorkAsync());
        Require(work.Count == 2 && work.All(item => item.Project is not null), $"Both projects must be there, not {work.Count}.");
        foreach (var item in work) Wait(main.RestoreAsync(item));
        var named = main.Documents.Single(document => document.FileKey is not null);
        var untitled = main.Documents.Single(document => document.FileKey is null && document.IsDirty);
        Require(named is { IsDirty: true, FileName: "Killed.lfxproj" } && Value(named) == 111 && Value(untitled) == 222, "The restored projects must hold the last edits.");
        // The rest of the project came along: without the edit it is the file.
        named.Workspace.History.Undo();
        Require(Value(named) is null && named.IsDirty, "The undo steps come along, and undoing them does not make the work saved.");
        var original = Wait(ProjectDocumentReader.LoadAsync(new MemoryStream(before)));
        Require(GraphSnapshot.ContentEquals(EffectNodeAssets.StripCopies(named.Workspace.CreateSnapshot()), EffectNodeAssets.StripCopies(original.Graph)),
            "Without the edit the restored project must be the author's.");
        named.Workspace.History.Redo();
        Wait(main.Recovery!.Settled());
        main.ActivateDocument(named);
        Require(Wait(main.SaveActiveProjectAsync(false)) && !named.IsDirty, "Restored work of an untouched file is saved to it.");
        Require(Value(Wait(ProjectDocumentReader.LoadAsync(File.OpenRead(file))).Graph) == 111, "The file must hold the restored edit.");
        End(main);
        Require(!Directory.EnumerateFileSystemEntries(root).Any(), "Nothing may stay after an ordinary end.");
    }

    // Stopped at any moment, there is a whole file: the last one that was finished, or the one after it.
    private static void KilledWhileWriting(string mode)
    {
        for (var round = 0; round < 8; round++)
        {
            var (root, file) = (Root(), Project("Writing" + mode + round));
            var (process, last) = Start(root, mode, file);
            using (process)
            {
                Until(() => last().Length > 0, process);
                Thread.Sleep(37 * round + round * round);
                Kill(process);
            }
            var told = int.Parse(last());
            if (mode == "save")
            {
                using var stream = File.OpenRead(file);
                CheckCount(Value(Wait(ProjectDocumentReader.LoadAsync(stream)).Graph), told, mode);
                continue;
            }
            using var store = new RecoveryStore(root);
            var copy = store.TakeLeftovers().Single();
            using var copied = File.OpenRead(copy.File);
            CheckCount(Value(Wait(ProjectDocumentReader.LoadAsync(copied)).Graph), told, mode);
        }
        static void CheckCount(double? found, int told, string mode) =>
            Require(found >= told && found <= told + 2, $"Stopped during a {mode}: the file holds edit {found}, the last finished one is {told}.");
    }

    // ---- In this process.

    private static void CopiesComeAndGo()
    {
        var root = Root();
        var main = Editor(root);
        var document = Wait(main.OpenLocalProjectAsync(Project("Comes")));
        Copy(main);
        Require(Copies(root).Length == 0, "A project without a change needs no copy.");
        Touch(document, 1);
        Copy(main);
        var copy = Copies(root).Single();
        var time = File.GetLastWriteTimeUtc(copy);
        Thread.Sleep(30);
        Copy(main);
        Require(File.GetLastWriteTimeUtc(copy) == time, "Without another change it is not written again.");
        Require(Wait(main.SaveActiveProjectAsync(false)), "The project must be saved.");
        Wait(main.Recovery!.Settled());
        Require(Copies(root).Length == 0, "Saved: the copy goes.");
        document.Workspace.History.Undo();
        Copy(main);
        Require(document.IsDirty && Copies(root).Length == 1, "An undone edit is a change of the saved project.");
        document.Workspace.History.Redo();
        Wait(main.Recovery.Settled());
        Require(!document.IsDirty && Copies(root).Length == 0, "Back at what is saved: the copy goes.");
        Touch(document, 2);
        Copy(main);
        main.CloseActiveDocument(true);
        Wait(main.Recovery.Settled());
        Require(Copies(root).Length == 0, "Closed without saving: the copy goes.");
        Touch(main.ActiveDocument!, 3);
        Copy(main);
        Require(Copies(root).Length == 1, "A project that was never saved needs a copy.");
        End(main);
        Require(!Directory.EnumerateFileSystemEntries(root).Any(), "An ordinary end leaves nothing.");
    }

    private static void AFailureIsSaidOnce()
    {
        var root = Root();
        File.WriteAllText(root, "not a folder");
        var main = Editor(root);
        var said = 0;
        main.PropertyChanged += (_, e) => { if (e.PropertyName == nameof(MainViewModel.FileStatus)) said++; };
        Touch(main.ActiveDocument!, 1);
        Copy(main);
        Touch(main.ActiveDocument!, 2);
        Copy(main);
        Require(said <= 1 && main.FileStatus.StartsWith(LocalizationService.Shared.Get("Messages.RecoveryFailed", ""), StringComparison.Ordinal),
            $"A copy that cannot be written is said once, not {said} times: {main.FileStatus}");
        File.Delete(root);
        Copy(main);
        Require(Copies(root).Length == 1, "The next interval must try again.");
        End(main);
    }

    private static void TheSettingsAreKept()
    {
        var file = Path.Combine(_folder, "recovery.json");
        var settings = new RecoverySettingsService(file);
        Require(settings is { IsOn: true, Interval.TotalSeconds: 60 }, "On and one minute at first.");
        var root = Root();
        var main = new MainViewModel();
        main.StartRecovery(new RecoveryStore(root), settings);
        Touch(main.ActiveDocument!, 1);
        Copy(main);
        Require(Copies(root).Length == 1, "There must be a copy to switch off.");
        settings.IntervalChoice = 3;
        settings.IsOn = false;
        Touch(main.ActiveDocument!, 2);
        Copy(main);
        Require(Copies(root).Length == 0, "Switched off, there are no copies.");
        Require(new RecoverySettingsService(file) is { IsOn: false, Interval.TotalMinutes: 5 }, "The choices must be kept.");
        End(main);
    }

    private static void EditorsDoNotMix()
    {
        var root = Root();
        var (one, two) = (Editor(root), Editor(root));
        Touch(one.ActiveDocument!, 1);
        Touch(two.ActiveDocument!, 2);
        Copy(one);
        Copy(two);
        Require(Copies(root).Length == 2 && Wait(one.FindRecoveredWorkAsync()).Count == 0, "Two running editors must not see each other's copies.");
        End(one);
        Require(Copies(root).Length == 1, "The end of one must leave the copy of the other.");
        two.Recovery!.Dispose(); // ends without cleaning up
        var (three, four) = (Editor(root), Editor(root));
        var found = Wait(three.FindRecoveredWorkAsync());
        Require(found.Count == 1 && Wait(four.FindRecoveredWorkAsync()).Count == 0, "Only one of the next editors may ask.");
        three.Recovery!.Dispose();
        Require(Wait(four.FindRecoveredWorkAsync()).Count == 1, "Left for later, the next one asks again.");
        End(four);
        Require(Copies(root).Length == 1, "An ordinary end must not remove what was left for later.");
        two.DisposeStorageFiles();
        three.DisposeStorageFiles();
    }

    private static void TheFileDecidesWhereItIsSaved()
    {
        GraphDocumentViewModel Restore(string name, Action<MainViewModel, string> meanwhile, RecoveredOriginal expected, out MainViewModel main)
        {
            var (root, file) = (Root(), Project(name));
            Leave(root, file, 7);
            main = Editor(root);
            meanwhile(main, file);
            var work = Wait(main.FindRecoveredWorkAsync()).Single();
            Require(work.Original == expected, $"{name}: the file is said to be {work.Original}, not {expected}.");
            Require(Copies(root).Length == 1, "Looking must not delete.");
            var document = Wait(main.RestoreAsync(work));
            Wait(main.Recovery!.Settled());
            Require(Copies(root).Length == 1 && document.IsDirty && Value(document) == 7, name + ": the new editor must have its own copy, and the old one go.");
            return document;
        }

        var same = Restore("Same", (_, _) => { }, RecoveredOriginal.Same, out var main);
        Require(same.FileKey is not null, "An untouched file stays the project's file.");
        End(main);

        var later = Restore("Later", (_, file) => File.SetLastWriteTimeUtc(file, DateTime.UtcNow.AddMinutes(1)), RecoveredOriginal.SavedLater, out main);
        Require(later.FileKey is null && later.FileName.StartsWith("Later", StringComparison.Ordinal) && later.FileName != "Later.lfxproj", "Newer work must not be replaced by one key.");
        // Beside the original it is another effect for the games.
        var identity = later.Workspace.AssetId;
        Wait(main.SaveLocalProjectAsync(Path.Combine(_folder, "Beside.lfxproj")));
        Require(identity is not null && later.Workspace.AssetId != identity && later.FileKey is not null && !later.IsDirty, "Saved beside its original it needs an identity of its own.");
        End(main);

        Require(Restore("Gone", (_, file) => File.Delete(file), RecoveredOriginal.Gone, out main).FileKey is null, "A file that is gone is not made again by one key.");
        End(main);
        Require(Restore("Tab", (editor, file) => Wait(editor.OpenLocalProjectAsync(file)), RecoveredOriginal.Open, out main).FileKey is null, "A file that a tab has open belongs to that tab.");
        End(main);

        var (sharedRoot, sharedFile) = (Root(), Project("Elsewhere"));
        Leave(sharedRoot, sharedFile, 7);
        var other = Editor(sharedRoot);
        Wait(other.OpenLocalProjectAsync(sharedFile));
        Wait(other.Recovery!.Settled());
        main = Editor(sharedRoot);
        var shared = Wait(main.FindRecoveredWorkAsync()).Single();
        Require(shared.Original == RecoveredOriginal.Open && Wait(main.RestoreAsync(shared)).FileKey is null, "A file that another editor has open belongs to that one.");
        End(main);
        End(other);
    }

    private static void PathsOfOtherEffectsStay()
    {
        var root = Root();
        var file = Project("Holder");
        Project("Part", "CpuTrailLights"); // another effect: one cannot hold itself
        var main = Editor(root);
        var document = Wait(main.OpenLocalProjectAsync(file));
        document.Workspace.EnterLayer(GraphLayer.Effect);
        document.Workspace.AddEffectNode(Path.Combine(_folder, "Part.lfxproj"), 900, 900);
        Copy(main);
        var expected = Links(document);
        Require(expected is ["Part.lfxproj"], "The project must refer to its neighbour: " + string.Join(", ", expected));
        main.Recovery!.Dispose();
        main.DisposeStorageFiles();
        main = Editor(root);
        var work = Wait(main.FindRecoveredWorkAsync()).Single();
        var restored = Wait(main.RestoreAsync(work));
        Require(Links(restored).SequenceEqual(expected), "The paths must be relative to the project again: " + string.Join(", ", Links(restored)));
        restored.Workspace.History.Undo();
        Require(Links(restored).Length == 0, "The undo steps must fit the graph.");
        End(main);

        static string[] Links(GraphDocumentViewModel document) => All(document.Workspace.CreateSnapshot())
            .Select(EffectNodeSchema.Read).Where(link => link is not null).Select(link => link!.Path).ToArray();
    }

    private static void TheWindowAsks()
    {
        var root = Root();
        Leave(root, Project("Good"), 1);
        Leave(root, Project("Bad"), 1);
        var broken = Copies(root).Single(file => File.ReadAllText(Path.ChangeExtension(file, ".json")).Contains("Bad", StringComparison.Ordinal));
        File.WriteAllText(broken, "{ not a project");
        var main = Editor(root);
        var window = new RecoveryWindow(main, Wait(main.FindRecoveredWorkAsync()));
        window.Show();
        Pump();
        var rows = window.FindControl<ItemsControl>("Copies")!.Items.OfType<RecoveryRow>().ToArray();
        if (Environment.GetEnvironmentVariable("LIBERAFX_PROCEDURAL_UI_PROOF") is { Length: > 0 }) Pictures(main, window);
        var (good, bad) = (rows.Single(row => row.Name == "Good.lfxproj"), rows.Single(row => row.Name == "Bad.lfxproj"));
        Require(good is { CanRestore: true, IsSelected: true, Note: "" } && bad is { CanRestore: false, IsSelected: false } && bad.Note.Length > 0, "What cannot be read is listed and says so.");
        Click("RestoreButton");
        for (var wait = Stopwatch.StartNew(); window.FindControl<ItemsControl>("Copies")!.ItemCount == 2 && wait.Elapsed.TotalSeconds < 20;) Pump();
        Wait(main.Recovery!.Settled());
        Require(main.Documents.Any(document => document.FileName == "Good.lfxproj") && File.Exists(broken), "One is restored, the other stays.");
        bad.IsSelected = true;
        Click("DeleteButton");
        Require(File.Exists(broken) && window.FindControl<TextBlock>("DeleteQuestion") is { IsVisible: true }, "The last copy is not deleted by one click.");
        Click("KeepButton");
        Require(File.Exists(broken) && window.IsVisible, "Cancel keeps it.");
        Click("DeleteButton");
        Click("ConfirmDeleteButton");
        Require(!File.Exists(broken) && !window.IsVisible, "Deleted for good, and nothing is left to ask.");
        End(main);

        void Click(string name)
        {
            window.FindControl<Button>(name)!.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump();
        }
    }

    // What the author feels: the part on the UI thread. Measured with the largest sample and a hundred undo steps.
    private static void ThePauseIsShort()
    {
        var largest = Directory.GetFiles(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"), "*.lfxproj").MaxBy(file => new FileInfo(file).Length)!;
        var file = Path.Combine(_folder, "Largest.lfxproj");
        File.Copy(largest, file);
        var root = Root();
        var main = Editor(root);
        var document = Wait(main.OpenLocalProjectAsync(file));
        for (var step = 0; step < 100; step++) Touch(document, step);
        var (pauses, whole) = (new List<double>(), new List<double>());
        for (var round = 0; round < 12; round++)
        {
            Touch(document, 1000 + round);
            Pump();
            var clock = Stopwatch.StartNew();
            main.Recovery!.CopyChanged();
            pauses.Add(clock.Elapsed.TotalMilliseconds);
            Wait(main.Recovery.Settled());
            whole.Add(clock.Elapsed.TotalMilliseconds);
        }
        pauses.Sort();
        whole.Sort();
        Console.WriteLine($"{Path.GetFileName(largest)}, {document.Workspace.History.GetStats().TotalEntries} undo steps, copy {new FileInfo(Copies(root).Single()).Length / 1024} KiB: " +
            $"the UI thread {pauses[6]:F2} ms (longest {pauses[^1]:F2}), the whole copy {whole[6]:F0} ms (longest {whole[^1]:F0}).");
        Require(pauses[6] < 50, "The copy holds up the editing.");
        End(main);
    }

    // ---- Helpers.

    // The window and its settings page in both languages, to look at.
    private static void Pictures(MainViewModel main, RecoveryWindow window)
    {
        var text = LocalizationService.Shared;
        var before = text.SelectedLanguage;
        foreach (var language in text.Languages.ToArray())
        {
            text.SelectedLanguage = language;
            Pump();
            CardGraphTests.Proof(window, $"recovery-{language.Id}.png");
            var settings = new SettingsWindow { DataContext = main };
            settings.Show();
            settings.FindControl<TabItem>("RecoveryTab")!.IsSelected = true;
            Pump();
            CardGraphTests.Proof(settings, $"recovery-settings-{language.Id}.png");
            settings.Close();
        }
        text.SelectedLanguage = before;
    }

    private static string Root() => Path.Combine(_folder, "root-" + Guid.NewGuid().ToString("N"));

    private static string Project(string name, string sample = "CpuFountain")
    {
        var file = Path.Combine(_folder, name + ".lfxproj");
        File.Copy(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", sample + ".lfxproj"), file);
        return file;
    }

    private static MainViewModel Editor(string root)
    {
        var main = new MainViewModel();
        main.StartRecovery(new RecoveryStore(root), new RecoverySettingsService(Path.Combine(root + "-settings", "recovery.json")));
        return main;
    }

    // An editor that ends without cleaning up, with one edit of the file.
    private static void Leave(string root, string file, int value)
    {
        var main = Editor(root);
        Touch(Wait(main.OpenLocalProjectAsync(file)), value);
        Copy(main);
        main.Recovery!.Dispose();
        main.DisposeStorageFiles();
    }

    private static void End(MainViewModel main)
    {
        main.Recovery!.CompleteCleanExit();
        main.Recovery.Dispose();
        main.DisposeStorageFiles();
    }

    private static void Copy(MainViewModel main)
    {
        main.Recovery!.CopyChanged();
        Wait(main.Recovery.Settled());
    }

    private static string[] Copies(string root) => Directory.Exists(root) ? Directory.GetFiles(root, "*.lfxproj", SearchOption.AllDirectories) : [];

    // An edit that can be found again: a node at a place that says which one it is.
    private static void Touch(GraphDocumentViewModel document, int value) => document.Workspace.CreateNode(GraphNodeKind.Float, 100000 + value, 100);

    private static double? Value(GraphDocumentViewModel document) => Value(document.Workspace.CreateSnapshot());

    private static double? Value(GraphSnapshot graph) => All(graph).Where(node => node.X >= 100000).Select(node => (double?)node.X - 100000).Max();

    private static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? All(child).Prepend(node) : [node]);

    private static T Wait<T>(Task<T> task)
    {
        Wait((Task)task);
        return task.Result;
    }

    private static void Wait(Task task)
    {
        while (!task.IsCompleted) Pump();
        task.GetAwaiter().GetResult();
    }

    private static void Pump()
    {
        Dispatcher.UIThread.RunJobs();
        Thread.Sleep(1);
    }

    private static void Require(bool condition, string message)
    { if (!condition) throw new InvalidOperationException(message); }
}
