using System.Diagnostics;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Services;

/// <summary>
/// Writes a file so that nobody meets half of it: the bytes go into a file beside it, which then takes its place. When anything fails, the
/// old file is as it was and nothing is left behind. Every writer has a temporary name of its own, so two editors do not disturb each other.
/// </summary>
public static class WholeFile
{
    /// <summary>For tests: takes the place of writing the bytes, so that it can fail halfway.</summary>
    internal static Action<Stream, byte[]>? Writing { get; set; }

    /// <summary>Makes the folder when it is not there.</summary>
    /// <param name="safe">For what a person made and cannot make again: the bytes are on the disk and read back before the old file goes, also
    /// when the power does.</param>
    /// <param name="beforeReplacing">The last look before the old file goes; an error here leaves it.</param>
    public static void Write(string path, ReadOnlyMemory<byte> bytes, bool overwrite = true, bool safe = false, Action? beforeReplacing = null)
    {
        path = Path.GetFullPath(path);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var temporary = Prepare(path, bytes, safe);
        try
        {
            beforeReplacing?.Invoke();
            File.Move(temporary, path, overwrite);
        }
        catch { Discard(temporary); throw; }
    }

    public static void Write(string path, string text, bool overwrite = true, bool safe = false) =>
        Write(path, (ReadOnlyMemory<byte>)new UTF8Encoding(false).GetBytes(text), overwrite, safe);

    public static void WriteJson<T>(string path, T value, JsonSerializerOptions? options = null, bool safe = false) =>
        Write(path, (ReadOnlyMemory<byte>)JsonSerializer.SerializeToUtf8Bytes(value, options), safe: safe);

    /// <summary>For a place that the user chose: a folder that is not there any more is an error. The disk can take its time beside the window;
    /// <paramref name="beforeReplacing"/> runs where the caller is.</summary>
    public static async Task WriteAsync(string path, ReadOnlyMemory<byte> bytes, bool overwrite = true, bool safe = false, Action? beforeReplacing = null)
    {
        path = Path.GetFullPath(path);
        // Without a last look nothing needs the caller's thread, which may be waiting for the end of this.
        var temporary = await Task.Run(() => Prepare(path, bytes, safe)).ConfigureAwait(beforeReplacing is not null);
        try
        {
            beforeReplacing?.Invoke();
            File.Move(temporary, path, overwrite);
        }
        catch { Discard(temporary); throw; }
    }

    /// <summary>A small settings file. Null, with a line in the log, when it cannot be used; null when it is not there.</summary>
    public static T? ReadJson<T>(string path, long mostBytes, JsonSerializerOptions? options = null) where T : class
    {
        try
        {
            if (!File.Exists(path)) return null;
            if (new FileInfo(path).Length > mostBytes) throw new IOException($"It is larger than {mostBytes} bytes.");
            return JsonSerializer.Deserialize<T>(File.ReadAllBytes(path), options);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        {
            Trace.TraceWarning("Could not read {0}: {1}", path, error.Message);
            return null;
        }
    }

    /// <summary>What a stopped program left of <paramref name="path"/>, and what another one writes at this moment.</summary>
    public static IEnumerable<string> Unfinished(string path) =>
        Directory.Exists(Path.GetDirectoryName(path)) ? Directory.EnumerateFiles(Path.GetDirectoryName(path)!, TemporaryName(path, "*")) : [];

    private static string Prepare(string path, ReadOnlyMemory<byte> bytes, bool safe)
    {
        var temporary = Path.Combine(Path.GetDirectoryName(path)!, TemporaryName(path, Guid.NewGuid().ToString("N")));
        try
        {
            using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                if (Writing is { } test) test(stream, bytes.ToArray());
                else stream.Write(bytes.Span);
                if (safe) stream.Flush(flushToDisk: true);
            }
            // #395: the old file goes only when the new one is on the disk as it was meant.
            if (safe && !File.ReadAllBytes(temporary).AsSpan().SequenceEqual(bytes.Span))
                throw new IOException("The file on the disk is not what was written. The old file was left as it is.");
            return temporary;
        }
        catch { Discard(temporary); throw; }
    }

    // A long name is cut: a name has 255 characters at most, on Linux 255 bytes.
    private static string TemporaryName(string path, string mark) =>
        Path.GetFileName(path) is { Length: > 60 } name ? $".{name[..60]}.{mark}.tmp" : $".{Path.GetFileName(path)}.{mark}.tmp";

    private static void Discard(string temporary)
    {
        try { File.Delete(temporary); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { } // the error of the write itself is the one to report
    }
}
