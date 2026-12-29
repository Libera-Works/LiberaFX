using System.Diagnostics;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Tests;

// #395: the text of a project is made, checked and written beside the window's thread, and read beside it. The order of quick saves, edits meanwhile,
// closing during a save and errors.
internal static class SaveBesideWindowTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Saving beside the window: " + message);
    }

    private static T Wait<T>(Task<T> task) => ConversionOpeningTests.Wait(task);
    private static void Wait(Task task) => ConversionOpeningTests.Wait(Finished(task));
    private static async Task<bool> Finished(Task task) { await task; return true; }
    private static string Sample(string name) => Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", name + ".lfxproj");
    private static GraphSnapshot Read(string path) => ProjectDocumentReader.LoadAsync(new MemoryStream(File.ReadAllBytes(path))).GetAwaiter().GetResult().Graph;

    /// <summary>Waits without a job of the window. Task.Wait would run the work here itself.</summary>
    private static bool Alone(Task task)
    {
        for (var clock = Stopwatch.StartNew(); !task.IsCompleted && clock.Elapsed < TimeSpan.FromMinutes(1);) Thread.Sleep(1);
        return task.IsCompletedSuccessfully;
    }

    public static void Run()
    {
        var directory = Path.Combine(Path.GetTempPath(), "liberafx-beside-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(directory);
        try
        {
            Threads();
            foreach (var picked in new[] { false, true })
            {
                QuickSaves(directory, picked);
                ClosedMeanwhile(directory, picked);
                Refused(directory, picked);
            }
        }
        finally { Directory.Delete(directory, true); }
        Console.WriteLine("Saving beside the window: threads, quick saves, edits meanwhile, closing and errors passed.");
    }

    /// <summary>Notes the threads that read or write it.</summary>
    private sealed class Watched(byte[] bytes) : MemoryStream(bytes, 0, bytes.Length, true, false)
    {
        public HashSet<int> Threads { get; } = [];
        private void Note() { lock (Threads) Threads.Add(Environment.CurrentManagedThreadId); }
        public override int Read(byte[] buffer, int offset, int count) { Note(); return base.Read(buffer, offset, count); }
        public override int Read(Span<byte> buffer) { Note(); return base.Read(buffer); }
        public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken cancellationToken) { Note(); return base.ReadAsync(buffer, offset, count, cancellationToken); }
        public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default) { Note(); return base.ReadAsync(buffer, cancellationToken); }
        public override Task CopyToAsync(Stream destination, int bufferSize, CancellationToken cancellationToken) { Note(); return base.CopyToAsync(destination, bufferSize, cancellationToken); }
    }

    // Nothing here runs a job of the window, so what becomes ready was made on another thread.
    private static void Threads()
    {
        var files = new ProjectFileService();
        using var source = new Watched(File.ReadAllBytes(Sample("ElementHits")));
        var opening = files.LoadAsync(source);
        Require(Alone(opening), "a file is not read without the window.");
        Require(source.Threads.Count > 0 && !source.Threads.Contains(Environment.CurrentManagedThreadId), "a file is read on the window's thread.");
        using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(opening.Result.Graph);
        var before = workspace.Lines;
        using var target = new MemoryStream();
        var saving = files.SaveAsync(target, workspace);
        workspace.RenameNode(workspace.Nodes.First(), "renamed after it");
        Require(Alone(saving), "a file is not written without the window.");
        Require(SavedGraph.Same(ProjectDocumentReader.LoadAsync(new MemoryStream(target.ToArray())).GetAwaiter().GetResult().Graph, saving.Result.Graph) &&
            saving.Result.Graph.Nodes.All(node => node.Name != "renamed after it"), "an edit during a save is in the file.");
        Require(!ReferenceEquals(before, workspace.Lines) && before!.Names.All(pair => workspace.Lines!.Names[pair.Key] == pair.Value), "a save changes the names of lines.");
    }

    /// <summary>A copy of a sample, opened by its path (as MCP does it) or as a file that a dialog gave.</summary>
    private static (MainViewModel Main, GraphDocumentViewModel Document, string Path) Open(string directory, string name, bool picked)
    {
        var path = Path.Combine(directory, name + (picked ? "Picked" : "") + ".lfxproj");
        File.Copy(Sample("ElementHits"), path);
        var main = new MainViewModel();
        if (picked)
        {
            main.SetStorageProvider(AssetPickEndToEndTests.LocalPicker.Create(path));
            Wait(main.OpenProjectPathAsync(path));
        }
        else Wait(main.OpenLocalProjectAsync(path));
        return (main, main.ActiveDocument!, path);
    }

    private static void QuickSaves(string directory, bool picked)
    {
        var (main, document, path) = Open(directory, "Quick", picked);
        var node = document.Workspace.Nodes.First();
        document.Workspace.RenameNode(node, "first");
        main.SaveProjectCommand.Execute(null);
        var first = main.SaveProjectCommand.ExecutionTask!;
        Require(!first.IsCompleted && document.IsDirty && Read(path).Nodes.All(item => item.Name != "first"), "a save holds the window.");
        document.Workspace.RenameNode(document.Workspace.GetNode(node.Id), "second");
        Require(main.SaveProjectCommand.CanExecute(null), "a second save is refused while the first one runs.");
        var second = main.SaveActiveProjectAsync(false);
        document.Workspace.RenameNode(document.Workspace.GetNode(node.Id), "third");
        var third = main.SaveActiveProjectAsync(false);
        Require(ReferenceEquals(second, third), "saves that wait are not one.");
        Wait(first);
        Require(document.IsDirty, "an edit during a save counts as saved.");
        Require(Wait(second) && !document.IsDirty && Read(path).Nodes.Single(item => item.Id == node.Id).Name == "third", "the last of some quick saves is not in the file.");
        document.Workspace.RenameNode(document.Workspace.GetNode(node.Id), "fourth");
        Require(Wait(main.SaveActiveProjectAsync(false)) && Read(path).Nodes.Single(item => item.Id == node.Id).Name == "fourth", "a later save does nothing.");

        // An effect that came into the folder is in the node list after a save, which looks for it beside the window.
        var beside = Path.Combine(directory, "Beside" + picked + ".lfxproj");
        var list = new NodeCatalogViewModel(new ActiveGraphProvider(document.Workspace));
        bool Listed() => list.Groups.SelectMany(group => group.Nodes).Any(entry => entry.EffectPath == beside);
        File.Copy(Sample("HitFlash"), beside);
        var built = 0;
        list.PropertyChanged += (_, change) => { if (change.PropertyName == nameof(list.ProjectName)) built++; };
        document.Workspace.RenameNode(document.Workspace.GetNode(node.Id), "listed");
        Require(built == 0, "an edit builds the node list again.");
        Require(Wait(main.SaveActiveProjectAsync(false)), "a save with a new file beside it fails.");
        for (var clock = Stopwatch.StartNew(); !Listed() && clock.Elapsed < TimeSpan.FromMinutes(1);) Wait(Task.Delay(5));
        Require(Listed() && built == 1, "an effect that came into the folder is not in the node list after a save, or the list is built more than once.");

        // The program closes: it waits for what runs, and nothing is unsaved then.
        document.Workspace.RenameNode(document.Workspace.GetNode(node.Id), "last");
        var last = main.SaveActiveProjectAsync(false);
        Wait(main.FinishSavesAsync());
        Require(last.IsCompletedSuccessfully && last.Result && !document.IsDirty && Read(path).Nodes.Single(item => item.Id == node.Id).Name == "last", "the program ends before a save is finished.");
        main.DisposeStorageFiles();
    }

    private static void ClosedMeanwhile(string directory, bool picked)
    {
        var (main, document, path) = Open(directory, "Closed", picked);
        var node = document.Workspace.Nodes.First();
        document.Workspace.RenameNode(node, "saved");
        var saving = main.SaveActiveProjectAsync(false);
        document.Workspace.RenameNode(document.Workspace.GetNode(node.Id), "discarded");
        main.CloseActiveDocument(discardChanges: true);
        Require(Wait(saving) && !main.Documents.Contains(document), "a document that closes during its save disturbs it.");
        Require(Read(path).Nodes.Single(item => item.Id == node.Id).Name == "saved" && Directory.GetFiles(directory, ".liberafx-*").Length == 0, "the file is not whole when its document closed.");
        Wait(main.FinishSavesAsync());
        main.DisposeStorageFiles();
    }

    private static string Denied(string path)
    {
        var other = path + ".other";
        File.WriteAllText(other, "");
        try { File.Move(other, path, true); }
        catch (UnauthorizedAccessException error) { return error.Message; }
        finally { File.Delete(other); }
        return "";
    }

    private static void Refused(string directory, bool picked)
    {
        var (main, document, path) = Open(directory, "Refused", picked);
        var before = File.ReadAllBytes(path);
        var node = document.Workspace.Nodes.First();
        document.Workspace.RenameNode(node, "kept");
        File.SetAttributes(path, FileAttributes.ReadOnly);
        try
        {
            if (OperatingSystem.IsWindows()) // elsewhere a file is replaced whatever its own rights are
            {
                Require(!Wait(main.SaveActiveProjectAsync(false)) && document.IsDirty && main.FileStatus == LiberaFx.Services.Settings.LocalizationService.Shared.Get("Messages.SaveProjectFailed", Denied(path)), "nobody says that a save failed.");
                Require(File.ReadAllBytes(path).AsSpan().SequenceEqual(before) && Directory.GetFiles(directory, ".liberafx-*").Length == 0, "a save that failed changed the file, or left one.");
            }
        }
        finally { File.SetAttributes(path, FileAttributes.Normal); }
        document.Workspace.RenameNode(document.Workspace.GetNode(node.Id), "half \uD83D"); // no file can hold half a character
        Require(!Wait(main.SaveActiveProjectAsync(false)) && document.IsDirty && File.ReadAllBytes(path).AsSpan().SequenceEqual(before), "a graph that the text cannot say is saved.");
        document.Workspace.RenameNode(document.Workspace.GetNode(node.Id), "whole");
        Require(Wait(main.SaveActiveProjectAsync(false)) && !document.IsDirty && Read(path).Nodes.Single(item => item.Id == node.Id).Name == "whole", "after an error nothing can be saved.");
        main.DisposeStorageFiles();
    }
}
