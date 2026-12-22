using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Extensions;

/// <summary>
/// #325: the DLLs of node packs that this user allows to run: pack ids, each with the SHA-256 of every content that was allowed. Two projects
/// can use two versions of a pack, so allowing one never takes the other back. The file is in the user's own application data. A project
/// cannot bring it along, and a DLL with other content is not in it. The command line does not read it: there the content is an argument.
/// </summary>
public sealed class NodePackTrustStore(string? path = null)
{
    private const int MaximumBytes = 1024 * 1024;
    private readonly string _path = path ?? Path.Combine(AppDataDirectory.Root, "LiberaFx", "node-pack-dlls.json");
    private sealed record Saved(int SchemaVersion, SortedDictionary<string, string[]> Packs);
    private static readonly JsonSerializerOptions Json = new() { PropertyNamingPolicy = JsonNamingPolicy.CamelCase, WriteIndented = true };

    /// <summary>Read each time, so that two open editors agree. A file that cannot be read allows nothing.</summary>
    public IReadOnlySet<(string Pack, string Hash)> Read()
    {
        try { return Load(); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            System.Diagnostics.Trace.TraceWarning("Could not read the allowed node pack DLLs: {0}", error.Message);
            return new HashSet<(string, string)>();
        }
    }

    /// <summary>Only for an answer the user gave after seeing the pack and its DLL. <paramref name="hash"/> is the content they were shown. Other
    /// contents of the pack keep what they have.</summary>
    /// <exception cref="InvalidDataException">The file is there and is not a list of permissions. It is left as it is: saving would lose
    /// the others. An IOException means the same for a file that cannot be read now.</exception>
    public void Set(string pack, string hash, bool allowed)
    {
        if (!NodePackAssembly.IsHash(hash)) throw new ArgumentException("A SHA-256 is needed.", nameof(hash));
        var all = Load();
        if (!(allowed ? all.Add((pack, hash)) : all.Remove((pack, hash)))) return;
        var packs = new SortedDictionary<string, string[]>(all.GroupBy(item => item.Pack, StringComparer.Ordinal)
            .ToDictionary(group => group.Key, group => group.Select(item => item.Hash).Order(StringComparer.Ordinal).ToArray(), StringComparer.Ordinal), StringComparer.Ordinal);
        Directory.CreateDirectory(Path.GetDirectoryName(_path)!);
        // A name of its own: another editor may save at the same time.
        var temporary = $"{_path}.{Guid.NewGuid():N}.tmp";
        try
        {
            File.WriteAllText(temporary, JsonSerializer.Serialize(new Saved(1, packs), Json));
            File.Move(temporary, _path, true);
        }
        finally { File.Delete(temporary); }
    }

    private HashSet<(string Pack, string Hash)> Load()
    {
        byte[] bytes;
        try
        {
            using var file = new FileStream(_path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            if (file.Length > MaximumBytes) throw new InvalidDataException($"{_path}: larger than {MaximumBytes / 1024} KB.");
            bytes = new byte[file.Length];
            file.ReadExactly(bytes);
        }
        catch (Exception error) when (error is FileNotFoundException or DirectoryNotFoundException) { return []; }
        try
        {
            if (JsonSerializer.Deserialize<Saved>(bytes, Json) is { SchemaVersion: 1, Packs: { } packs } && packs.Values.All(hashes => hashes?.All(NodePackAssembly.IsHash) == true))
                return [.. packs.SelectMany(pack => pack.Value.Select(hash => (pack.Key, hash)))];
        }
        catch (JsonException error) { throw new InvalidDataException($"{_path} cannot be read: {error.Message} Repair the file, or delete it to forget all permissions.", error); }
        throw new InvalidDataException($"{_path} is not a list of allowed node pack DLLs. Repair the file, or delete it to forget all permissions.");
    }
}
