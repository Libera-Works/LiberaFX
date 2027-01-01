using System.Diagnostics;
using Avalonia.Threading;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

/// <summary>A catalog hears of changes in its folder, also after the folder went away and came back (<see cref="FolderWatch"/>).</summary>
internal static class FolderWatchTests
{
    public static void Run()
    {
        var root = Path.Combine(Path.GetTempPath(), "liberafx-folder-watch-" + Guid.NewGuid().ToString("N"));
        var folder = Path.Combine(root, "library");
        Directory.CreateDirectory(folder);
        var reads = 0;
        FolderWatch? watch = null;
        try
        {
            // As the catalogs do: a refresh reads the files and then asks for the watch again.
            watch = new FolderWatch("*.asset", () => { reads++; watch!.Watch(folder); });
            watch.Watch(folder);
            for (var file = 0; file < 20; file++) File.WriteAllText(Path.Combine(folder, $"{file}.asset"), "1");
            Wait(() => reads > 0, "new files are noticed.");
            Quiet();
            Require(reads <= 2, $"many changes at a time are one refresh, not {reads}.");
            reads = 0;
            File.WriteAllText(Path.Combine(folder, "a.txt"), "1");
            Quiet();
            Require(reads == 0, "files of another kind are not the catalog's.");

            if (OperatingSystem.IsWindows())
            {
                // The system gives this watch up and says so.
                Directory.Delete(folder, true);
                Directory.CreateDirectory(folder);
                Wait(() => reads > 0, "a folder that was replaced is read again.");
                Quiet();
            }
            reads = 0;
            File.WriteAllText(Path.Combine(folder, "later.asset"), "1");
            Wait(() => reads > 0, "the folder that came back is watched.");

            Quiet();
            reads = 0;
            watch.Watch(Path.Combine(root, "nowhere"));
            File.WriteAllText(Path.Combine(folder, "unwatched.asset"), "1");
            Quiet();
            Require(reads == 0, "a folder that is not the catalog's any more is not watched.");
            watch.Watch(folder);
            File.WriteAllText(Path.Combine(folder, "last.asset"), "1");
            Thread.Sleep(100);
            watch.Dispose();
            Quiet();
            Require(reads == 0, "a closed catalog does not read.");
        }
        finally
        {
            watch?.Dispose();
            Directory.Delete(root, true);
        }
        Console.WriteLine("Changes in a catalog's folder are noticed, also after the folder was replaced.");
    }

    private static void Quiet()
    {
        for (var time = Stopwatch.StartNew(); time.ElapsedMilliseconds < 900;) Pump();
    }

    private static void Wait(Func<bool> done, string what)
    {
        for (var time = Stopwatch.StartNew(); !done();)
        {
            Pump();
            Require(time.Elapsed < TimeSpan.FromSeconds(20), what);
        }
    }

    // The timer of the watch runs only in the loop of the window's thread.
    private static void Pump()
    {
        var frame = new DispatcherFrame();
        DispatcherTimer.RunOnce(() => frame.Continue = false, TimeSpan.FromMilliseconds(20));
        Dispatcher.UIThread.PushFrame(frame);
    }

    private static void Require(bool condition, string what)
    {
        if (!condition) throw new InvalidOperationException("Expected: " + what);
    }
}
