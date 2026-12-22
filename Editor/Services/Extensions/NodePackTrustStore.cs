using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Extensions;

/// <summary>
/// #325: the DLLs of node packs that this user allows to run, by pack id with the SHA-256 of the one content that was allowed. The file is
/// in the user's own application data. A project cannot bring it along, and a DLL with other content is not in it. The command line does
/// not read it: there the content is an argument.
/// </summary>
public sealed class NodePackTrustStore(string? path = null)
{
    private readonly string _path = path ?? Path.Combine(AppDataDirectory.Root, "LiberaFx", "node-pack-dlls.json");
    private sealed record Saved(int SchemaVersion, Dictionary<string, string> Packs);
    private static readonly JsonSerializerOptions Json = new() { PropertyNamingPolicy = JsonNamingPolicy.CamelCase, WriteIndented = true };

    /// <summary>Read each time, so that two open editors agree. A file that cannot be read allows nothing.</summary>
    public IReadOnlyDictionary<string, string> Read()
    {
        try
        {
            if (File.Exists(_path) && new FileInfo(_path).Length <= 1024 * 1024 && JsonSerializer.Deserialize<Saved>(File.ReadAllText(_path), Json) is { SchemaVersion: 1, Packs: { } packs })
                return packs.Where(pack => NodePackAssembly.IsHash(pack.Value)).ToDictionary(StringComparer.Ordinal);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        { System.Diagnostics.Trace.TraceWarning("Could not read the allowed node pack DLLs: {0}", error.Message); }
        return new Dictionary<string, string>();
    }

    /// <summary>Only for an answer the user gave after seeing the pack and its DLL. <paramref name="hash"/> is the content they were shown; null takes the
    /// permission back.</summary>
    public void Set(string pack, string? hash)
    {
        if (hash is not null && !NodePackAssembly.IsHash(hash)) throw new ArgumentException("A SHA-256 is needed.", nameof(hash));
        var packs = Read().ToDictionary(StringComparer.Ordinal);
        if (hash is null) packs.Remove(pack); else packs[pack] = hash;
        Directory.CreateDirectory(Path.GetDirectoryName(_path)!);
        var temporary = _path + ".tmp";
        File.WriteAllText(temporary, JsonSerializer.Serialize(new Saved(1, packs), Json));
        File.Move(temporary, _path, true);
    }
}
