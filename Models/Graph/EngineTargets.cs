using System.Text.Json;
using System.Text.RegularExpressions;

namespace LiberaFx.Models.Graph;

// #97 (docs/design/engine-resources.md): an engine LIBERA FX can target. The editor needs only this much; browsing,
// asset details and resolving references are the engine's side of the connection. Built-ins are Assets/Engines
// (Unreal, Unity, Godot); another engine is one more JSON file in <data root>/LiberaFx/Engines.
//   id            the engine name the connection's hello sends and the package records ("Unreal")
//   fileSuffix    the exported package name: Name.<fileSuffix>.lfxp
//   bindingFormat the resource binding format of this engine's asset references
//   binding       "path": the picked asset's path is the reference; "engine": the engine returns it (asset_details
//                 resourceBinding), as Unity's <guid>:<localId>
//   pathPrefix    optional: a path reference must start with it ("/", "res://")
public sealed record EngineDefinition(string Id, string DisplayName, string FileSuffix, string BindingFormat,
    string Binding = "path", string? PathPrefix = null)
{
    public bool EngineSuppliesBinding => Binding == "engine";
}

public static class EngineTargets
{
    private static readonly string[] BuiltIn = ["unreal", "unity", "godot"];
    private static IReadOnlyList<EngineDefinition>? _definitions;
    private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web);

    // Every known engine: the built-ins, then the extra definitions found in the data root, by id.
    public static IReadOnlyList<EngineDefinition> Definitions => _definitions ??= Load();

    public static IReadOnlyList<string> All => Definitions.Select(engine => engine.Id).ToArray();

    public static EngineDefinition? Find(string? id) => Definitions.FirstOrDefault(engine => engine.Id == id);

    public static EngineDefinition Require(string id) => Find(id)
        ?? throw new InvalidDataException($"Unknown engine '{id}'. Known: {string.Join(", ", All)}.");

    public static IReadOnlyList<string> Effective(GraphSnapshot graph) => graph.TargetEngines ?? All;

    // Known names only, in the registry order, without duplicates; all of them (or none given) becomes null.
    public static IReadOnlyList<string>? Normalize(IEnumerable<string>? engines)
    {
        if (engines is null) return null;
        var set = engines.ToHashSet(StringComparer.Ordinal);
        if (set.Any(name => Find(name) is null))
            throw new InvalidDataException($"Target engines must be among {string.Join(", ", All)}.");
        var ordered = All.Where(set.Contains).ToArray();
        return ordered.Length == All.Count ? null : ordered;
    }

    // Tests and tools: replace the registry (null reloads it).
    internal static void Reset(IReadOnlyList<EngineDefinition>? definitions = null) => _definitions = definitions;

    public static EngineDefinition Read(Stream stream)
    {
        var engine = JsonSerializer.Deserialize<EngineDefinition>(stream, Options)
            ?? throw new InvalidDataException("An engine definition is empty.");
        Validate(engine);
        return engine;
    }

    public static void Validate(EngineDefinition engine)
    {
        static bool Name(string? value) => value is { Length: > 0 and <= 64 } && Regex.IsMatch(value, "^[A-Za-z][A-Za-z0-9_.-]*$");
        if (!Name(engine.Id) || !Name(engine.FileSuffix) || !Name(engine.BindingFormat) ||
            string.IsNullOrWhiteSpace(engine.DisplayName) || engine.Binding is not ("path" or "engine"))
            throw new InvalidDataException($"Engine definition '{engine.Id}' needs id, displayName, fileSuffix and bindingFormat " +
                "(letters, digits, '_', '.', '-') and binding \"path\" or \"engine\".");
    }

    private static IReadOnlyList<EngineDefinition> Load()
    {
        var engines = new List<EngineDefinition>();
        foreach (var name in BuiltIn)
        {
            using var stream = BuiltInAssets.Open("Engines", name);
            engines.Add(Read(stream));
        }
        var folder = ExtraFolder();
        if (folder is not null && Directory.Exists(folder))
            foreach (var path in Directory.EnumerateFiles(folder, "*.json").Order(StringComparer.Ordinal))
            {
                using var stream = File.OpenRead(path);
                var engine = Read(stream);
                if (engines.Any(item => item.Id == engine.Id || item.FileSuffix == engine.FileSuffix))
                    throw new InvalidDataException($"Engine '{engine.Id}' ({path}) repeats a known id or file suffix.");
                engines.Add(engine);
            }
        return engines;
    }

    private static string? ExtraFolder()
    {
        var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
        if (string.IsNullOrWhiteSpace(root))
            root = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        return string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root) ? null : Path.Combine(root, "LiberaFx", "Engines");
    }
}
