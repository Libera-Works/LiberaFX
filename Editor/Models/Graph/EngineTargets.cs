using System.Text.Json;
using System.Text.RegularExpressions;

namespace LiberaFx.Models.Graph;

// #97 (docs/design/engine-resources.md): an engine LIBERA FX can target. The editor needs only this much; browsing,
// asset details and resolving references are the engine's side of the connection. Built-ins are Editor/Assets/Engines
// (Unreal, Unity, Godot); another engine is one more JSON file in <data root>/LiberaFx/Engines.
//   id            the engine name the connection's hello sends and the package records ("Unreal")
//   fileSuffix    the exported package name: Name.<fileSuffix>.lfxp
//   bindingFormat the resource binding format of this engine's asset references
//   binding       "path": the picked asset's path is the reference; "engine": the engine returns it (asset_details
//                 resourceBinding), as Unity's <guid>:<localId>
//   pathPrefix    optional: a path reference must start with it ("/", "res://")
//   preview       optional: how live package preview reaches this engine (EnginePreview; none = no package preview)
//   coordinates   #204: the engine's space (EngineCoordinates): the one place the editor learns it; required
//   renderers     #391: its renderers and what each can draw (EngineRenderers.cs); required, at least one
public sealed record EngineDefinition(string Id, string DisplayName, string FileSuffix, string BindingFormat,
    string Binding = "path", string? PathPrefix = null, EnginePreview? Preview = null, EngineCoordinates? Coordinates = null,
    IReadOnlyList<EngineRenderer>? Renderers = null)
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

// #204 (docs/design/units.md#engine-definition): where the effect axes point in the engine and how many engine units
// one metre is, as Core's LiberaCoordinateBasis. Effects are authored in metres, X right, Y up, Z forward (a
// left-handed space).
//   axes           the engine axis of effect X, Y and Z: 1, 2 or 3 (the engine's X, Y, Z), signed; each once
//   unitsPerMetre  engine units in one metre, 1e-9 to 1e9 as Core accepts (Unreal 100)
// The built-in adapters' defaults must equal their definition (--engine-resources checks the sources).
public sealed record EngineCoordinates(int[] Axes, double UnitsPerMetre)
{
    public static EngineCoordinates Effect { get; } = new([1, 2, 3], 1);

    public bool IsValid => Axes is { Length: 3 } && Axes.All(axis => Math.Abs(axis) is >= 1 and <= 3) &&
        Axes.Select(Math.Abs).Distinct().Count() == 3 && double.IsFinite(UnitsPerMetre) && UnitsPerMetre is >= 1e-9 and <= 1e9;

    // The determinant of the axis map: +1 keeps effect space's handedness (left-handed), -1 mirrors it.
    public int Orientation
    {
        get
        {
            var sign = Axes.Aggregate(1, (product, axis) => product * Math.Sign(axis));
            var order = Axes.Select(Math.Abs).ToArray();
            for (var i = 0; i < 3; i++)
                for (var j = i + 1; j < 3; j++)
                    if (order[i] > order[j]) sign = -sign;
            return sign;
        }
    }

    public bool RightHanded => Orientation < 0;

    // The engine axis that effect up (+Y) becomes, as "+Z".
    public string Up => (Axes[1] < 0 ? "-" : "+") + "XYZ"[Math.Abs(Axes[1]) - 1];

    // "axes [2, 3, 1], 100 unit(s) a metre (+Z up, left-handed)"
    public string Describe() => $"axes [{string.Join(", ", Axes)}], " +
        $"{UnitsPerMetre.ToString(System.Globalization.CultureInfo.InvariantCulture)} unit(s) a metre " +
        $"({Up} up, {(RightHanded ? "right" : "left")}-handed)";

    public bool SameAs(IReadOnlyList<int> axes, double unitsPerMetre) =>
        axes.Count == 3 && axes.SequenceEqual(Axes) && unitsPerMetre == UnitsPerMetre;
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

    internal static bool IsName(string? value) => value is { Length: > 0 and <= 64 } && Regex.IsMatch(value, "^[A-Za-z][A-Za-z0-9_.-]*$");

    public static void Validate(EngineDefinition engine)
    {
        if (!IsName(engine.Id) || !IsName(engine.FileSuffix) || !IsName(engine.BindingFormat) ||
            string.IsNullOrWhiteSpace(engine.DisplayName) || engine.Binding is not ("path" or "engine"))
            throw new InvalidDataException($"Engine definition '{engine.Id}' needs id, displayName, fileSuffix and bindingFormat " +
                "(letters, digits, '_', '.', '-') and binding \"path\" or \"engine\".");
        if (engine.Preview is { } preview && (!IsName(preview.Capability) || !IsName(preview.SignalControl) ||
                preview.Framing is not (EnginePreview.Package or EnginePreview.PackageWithBindings) ||
                preview.ParameterDeltaCapability is not null && !IsName(preview.ParameterDeltaCapability)))
            throw new InvalidDataException($"Engine definition '{engine.Id}' has an invalid preview: capability and " +
                "signalControl are names, framing is \"package\" or \"packageWithBindings\".");
        if (engine.Coordinates is not { IsValid: true })
            throw new InvalidDataException($"Engine definition '{engine.Id}' needs coordinates: \"axes\" names the engine axis " +
                "of effect X, Y and Z (1, 2 or 3, signed, each once) and \"unitsPerMetre\" is between 1e-9 and 1e9.");
        EngineFeatures.Validate(engine);
    }

    private static IReadOnlyList<EngineDefinition> Load()
    {
        var engines = new List<EngineDefinition>();
        foreach (var name in BuiltIn)
            engines.Add(BuiltInAssets.Read("Engines", name, Read));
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
