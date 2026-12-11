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
//   preview       optional: how live package preview reaches this engine (EnginePreview; none = no package preview)
public sealed record EngineDefinition(string Id, string DisplayName, string FileSuffix, string BindingFormat,
    string Binding = "path", string? PathPrefix = null, EnginePreview? Preview = null)
{
    public bool EngineSuppliesBinding => Binding == "engine";
}

// #139: live package preview of an engine, so the editor names no engine (docs/site/custom-engine.md#live-preview).
//   capability     the hello capability that asks for package preview; a client may also connect with the query
//                  flag <capability>=1 before its hello
//   framing        "package": each Program frame carries the LFXP package; "packageWithBindings": "LFXU", the
//                  resource bindings JSON length and bytes, then the LFXP package
//   signalControl  the control message that carries Editor Send requests
//   projectResources  false: the engine cannot resolve project-scoped resources (ribbon effect assets)
//   parameterDeltaCapability  optional: parameter deltas are sent only when the client announces this capability too
public sealed record EnginePreview(string Capability, string Framing = EnginePreview.Package,
    string SignalControl = "preview_signals", bool ProjectResources = true, string? ParameterDeltaCapability = null)
{
    public const string Package = "package";
    public const string PackageWithBindings = "packageWithBindings";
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

    // The engine whose package preview capability the client announced (or asked for with the query flag).
    public static EngineDefinition? FindPreview(Func<string, bool> supports) =>
        Definitions.FirstOrDefault(engine => engine.Preview is { } preview && supports(preview.Capability));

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
        if (engine.Preview is { } preview && (!Name(preview.Capability) || !Name(preview.SignalControl) ||
                preview.Framing is not (EnginePreview.Package or EnginePreview.PackageWithBindings) ||
                preview.ParameterDeltaCapability is not null && !Name(preview.ParameterDeltaCapability)))
            throw new InvalidDataException($"Engine definition '{engine.Id}' has an invalid preview: capability and " +
                "signalControl are names, framing is \"package\" or \"packageWithBindings\".");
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
