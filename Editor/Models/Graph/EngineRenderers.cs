using System.Text.Json;
using System.Text.Json.Serialization;

namespace LiberaFx.Models.Graph;

// #391 (docs/design/target-renderers.md): the renderers of an engine and what each can draw. Names and number come only from
// the engine's definition: no code may expect one that is called Deferred or Forward.
//   id          saved in projects and effects as "<engine id>/<id>"
//   name        shown behind the engine's name: "Godot Compatibility"
//   engineName  the engine's own name of it, for its plugin and tests
//   features    by feature id (EngineFeatures); one that is not listed is unknown
[JsonUnmappedMemberHandling(JsonUnmappedMemberHandling.Disallow)]
public sealed record EngineRenderer(string Id, string Name, string EngineName, IReadOnlyDictionary<string, EngineFeatureSupport>? Features = null)
{
    public EngineFeatureSupport Support(string feature) => Features?.GetValueOrDefault(feature) ?? EngineFeatureSupport.Unknown;
}

//   is     yes, limited, no or unknown
//   from   run: seen in the engine; code: read in the plugin. Not for unknown
//   check  the test that saw it: "<engine>:<test>". Only with run; the built-in engines always name one
//   then   what a "no" does: leftOut (the rest of the effect plays) or effectDoesNotStart
//   why    a text key, or the sentence itself: the limit, the reason or the setting that is needed
[JsonUnmappedMemberHandling(JsonUnmappedMemberHandling.Disallow)]
public sealed record EngineFeatureSupport(string Is, string? From = null, string? Check = null, string? Then = null, string? Why = null)
{
    public const string Yes = "yes", Limited = "limited", No = "no", NotKnown = "unknown";
    public const string Run = "run", Code = "code";
    public const string LeftOut = "leftOut", EffectDoesNotStart = "effectDoesNotStart";

    public static EngineFeatureSupport Unknown { get; } = new(NotKnown);

    // Null: valid. Otherwise what is wrong.
    internal string? Problem() =>
        Is is not (Yes or Limited or No or NotKnown) ? "\"is\" is yes, limited, no or unknown" :
        Is == NotKnown ? this == Unknown ? null : "unknown has no from, check, then or why" :
        From is not (Run or Code) ? "\"from\" is run or code" :
        Check is not null && (From != Run || Check.Length is 0 or > 256) ? "\"check\" names the test of a \"run\"" :
        Is == No != Then is not null || Then is not (null or LeftOut or EffectDoesNotStart) ? "\"then\" is leftOut or effectDoesNotStart, for a no and only there" :
        Why is { } why && (string.IsNullOrWhiteSpace(why) || why.Length > 512) ? "\"why\" is a text key or a sentence" : null;
}

/// <summary>Something a renderer can lack. <paramref name="Page"/>: in docs/site.</summary>
public sealed record EngineFeature(string Id, string NameKey, string Page);

/// <summary>The closed list of features (Editor/Assets/Engines/EngineFeatures.json): engine definitions answer them, nodes need them.</summary>
public static class EngineFeatures
{
    private sealed record FeatureFile(List<EngineFeature>? Features);

    public static IReadOnlyList<EngineFeature> All { get; } = Load();

    public static EngineFeature? Find(string id) => All.FirstOrDefault(feature => feature.Id == id);

    /// <summary>Throws with the ids there are when an id is not in the list.</summary>
    public static void Require(string id, string where)
    {
        if (Find(id) is null)
            throw new InvalidDataException($"{where}: '{id}' is not a feature. Known: {string.Join(", ", All.Select(feature => feature.Id))}.");
    }

    // A node definition's "needs": absent, or distinct feature ids.
    internal static IReadOnlyList<string> ParseNeeds(List<string>? needs)
    {
        if (needs is null) return [];
        if (needs.Count == 0 || needs.Distinct(StringComparer.Ordinal).Count() != needs.Count)
            throw new InvalidDataException("Node \"needs\" lists one or more different features.");
        foreach (var id in needs) Require(id, "Node \"needs\"");
        return needs.AsReadOnly();
    }

    internal static void Validate(EngineDefinition engine)
    {
        static bool Name(string? value) => !string.IsNullOrWhiteSpace(value) && value.Length <= 64;
        var where = $"Engine definition '{engine.Id}'";
        if (engine.Renderers is not { Count: > 0 and <= 32 } renderers)
            throw new InvalidDataException($"{where} needs \"renderers\": 1 to 32, each with id, name and engineName.");
        var ids = new HashSet<string>(StringComparer.Ordinal);
        foreach (var renderer in renderers)
        {
            if (renderer is null || !EngineTargets.IsName(renderer.Id) || !Name(renderer.Name) || !Name(renderer.EngineName) || !ids.Add(renderer.Id))
                throw new InvalidDataException($"{where}: renderer '{renderer?.Id}' needs an id of its own (letters, digits, '_', '.', '-'), a name and an engineName.");
            foreach (var (feature, support) in renderer.Features ?? new Dictionary<string, EngineFeatureSupport>())
            {
                Require(feature, $"{where}, renderer '{renderer.Id}'");
                if (support is null || support.Problem() is { Length: > 0 })
                    throw new InvalidDataException($"{where}, renderer '{renderer.Id}', '{feature}': {support?.Problem() ?? "it is empty"}.");
            }
        }
    }

    private static IReadOnlyList<EngineFeature> Load() => BuiltInAssets.Read("Engines", "EngineFeatures", Read);

    private static IReadOnlyList<EngineFeature> Read(Stream stream)
    {
        var file = JsonSerializer.Deserialize<FeatureFile>(stream, new JsonSerializerOptions(JsonSerializerDefaults.Web));
        return file?.Features?.AsReadOnly() ?? throw new InvalidDataException("EngineFeatures.json has no features.");
    }
}
