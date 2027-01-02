using LiberaFx.Services;

namespace LiberaFx.Tests;

/// <summary>A file is written whole or not at all, whatever fails (<see cref="WholeFile"/>).</summary>
internal static class WholeFileTests
{
    public static void Run()
    {
        var folder = Path.Combine(Path.GetTempPath(), "liberafx-whole-file-" + Guid.NewGuid().ToString("N"));
        try
        {
            foreach (var safe in new[] { false, true }) Everything(Path.Combine(folder, safe.ToString()), safe);
            ACallerThatWaits(Path.Combine(folder, "waits.txt"));
            TwoWritersDoNotMeet(Path.Combine(folder, "two"));
            SettingsThatCannotBeRead(Path.Combine(folder, "settings"));
            NoOtherWriter();
        }
        finally { Directory.Delete(folder, true); }
        Console.WriteLine("Files are written whole or not at all.");
    }

    private static void Everything(string folder, bool safe)
    {
        var path = Path.Combine(folder, "made", "a file.json");
        byte[] old = [1, 2, 3], next = [4, 5, 6, 7];
        WholeFile.Write(path, old, safe: safe);
        Is(path, old, "a new file, with its folder");

        // The disk is full after half of it; also for a file that is not there yet.
        WholeFile.Writing = (stream, bytes) => { stream.Write(bytes.AsSpan(0, bytes.Length / 2)); stream.Flush(); throw new IOException("full"); };
        try
        {
            Fails("full", () => WholeFile.Write(path, next, safe: safe));
            Fails("full", () => WholeFile.WriteAsync(path, next, safe: safe).GetAwaiter().GetResult());
            Is(path, old, "an error halfway leaves the old file");
            Fails("full", () => WholeFile.Write(path + "2", next, safe: safe));
            Require(!File.Exists(path + "2"), "half a file must not be there.");
            // The disk says nothing and keeps less.
            WholeFile.Writing = (stream, bytes) => stream.Write(bytes.AsSpan(0, bytes.Length / 2));
            if (safe) Fails("not what was written", () => WholeFile.Write(path, next, safe: true));
            Is(path, old, "bytes that got lost leave the old file");
        }
        finally { WholeFile.Writing = null; }

        Fails("changed my mind", () => WholeFile.Write(path, next, safe: safe, beforeReplacing: () => throw new IOException("changed my mind")));
        Is(path, old, "the last look can stop it");
        Fails("", () => WholeFile.Write(path, next, overwrite: false, safe: safe));
        Is(path, old, "a file that must not be replaced");
        if (OperatingSystem.IsWindows())
        {
            using (new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read)) Fails("", () => WholeFile.Write(path, next, safe: safe));
            Is(path, old, "a file that another program holds");
        }
        Fails("", () => WholeFile.WriteAsync(Path.Combine(folder, "gone", "file.json"), next, safe: safe).GetAwaiter().GetResult());
        Require(!Directory.Exists(Path.Combine(folder, "gone")), "a folder that the user chose and that is gone is not made again.");

        WholeFile.Write(path, next, safe: safe);
        Is(path, next, "the new file");
        var name = Path.Combine(folder, "made", new string('雪', 70) + ".json");
        WholeFile.Write(name, next, safe: safe);
        Is(name, next, "a long name");
    }

    /// <summary>A thread that waits for the end, as the window's thread in a test, takes no other work meanwhile.</summary>
    private static void ACallerThatWaits(string path)
    {
        var before = SynchronizationContext.Current;
        SynchronizationContext.SetSynchronizationContext(new Busy());
        try { Require(WholeFile.WriteAsync(path, new byte[] { 1 }).Wait(TimeSpan.FromSeconds(20)), "a write ends while its caller waits."); }
        finally { SynchronizationContext.SetSynchronizationContext(before); }
        Is(path, [1], "the file of a caller that waits");
    }

    private sealed class Busy : SynchronizationContext
    {
        public override void Post(SendOrPostCallback work, object? state) { }
    }

    private static void TwoWritersDoNotMeet(string folder)
    {
        var path = Path.Combine(folder, "both.txt");
        WholeFile.Write(path, "0");
        Parallel.For(0, 40, number =>
        {
            // Two that replace the same file at the same moment: one can be refused, but what is there is always one of the texts.
            try { WholeFile.Write(path, new string((char)('a' + number % 20), 50_000)); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException) { }
        });
        Require(File.ReadAllText(path) is { Length: 50_000 } text && text.All(letter => letter == text[0]), "the file is the text of one writer.");
        Require(Directory.GetFiles(folder).Length == 1, "no writer left anything.");
    }

    private sealed record Setting(int Number);

    private static void SettingsThatCannotBeRead(string folder)
    {
        var path = Path.Combine(folder, "setting.json");
        Require(WholeFile.ReadJson<Setting>(path, 100) is null, "no file, no setting.");
        WholeFile.WriteJson(path, new Setting(7));
        Require(WholeFile.ReadJson<Setting>(path, 100) is { Number: 7 }, "what was written.");
        Require(WholeFile.ReadJson<Setting>(path, 3) is null, "a file that is too large.");
        foreach (var text in new[] { "", "{", "[]", "null" })
        {
            File.WriteAllText(path, text);
            Require(WholeFile.ReadJson<Setting>(path, 100) is null, $"'{text}' is no setting.");
        }
    }

    /// <summary>A new writer uses the helper: one of its own forgets one of the cases above, as ten of the first 29 did.</summary>
    private static void NoOtherWriter()
    {
        // The pictures of a sequence and the files of a skill change places together; a request to a game must not replace one that waits.
        // A plugin is complete in a folder of its own before its files go to their places.
        string[] known = ["WholeFile.cs", "PictureSequenceFiles.cs", "OperatorSkillPackage.cs", "LiveGameSpoolClient.cs", "PluginInstall.cs"];
        var editor = Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Editor");
        var others = Directory.EnumerateFiles(editor, "*.cs", SearchOption.AllDirectories)
            .Where(file => !file.Contains($"{Path.DirectorySeparatorChar}obj{Path.DirectorySeparatorChar}") && !known.Contains(Path.GetFileName(file)) &&
                File.ReadAllText(file).Contains("File.Move(", StringComparison.Ordinal)).Select(Path.GetFileName).ToArray();
        Require(others.Length == 0, $"use WholeFile.Write for a file that replaces another: {string.Join(", ", others)}.");
    }

    private static void Is(string path, byte[] bytes, string what)
    {
        Require(File.ReadAllBytes(path).AsSpan().SequenceEqual(bytes), what + ".");
        Require(Directory.GetFiles(Path.GetDirectoryName(path)!, "*.tmp").Length == 0 && !WholeFile.Unfinished(path).Any(), what + ": nothing is left beside it.");
    }

    private static void Fails(string message, Action write)
    {
        try { write(); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException && error.Message.Contains(message, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"expected an error: {message}");
    }

    private static void Require(bool condition, string what)
    {
        if (!condition) throw new InvalidOperationException("Expected: " + what);
    }
}
