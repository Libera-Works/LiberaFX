using System.Runtime.CompilerServices;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>
/// #395: the calls of the effect language. They come from the node definitions: the name of a call is the "call" of the definition, or made
/// from its kind, and its pins are the ports and parameters. So a new node is in the language as soon as its definition is there.
/// </summary>
public static class EffectCalls
{
    /// <summary>The call of a node whose definition is missing and whose kind is no word: <c>unknown('kind', …)</c>.</summary>
    public const string Unknown = "unknown";

    // The areas of the catalog: ImageNoise is image.noise.
    private static readonly (string Prefix, string Area)[] Areas =
    [
        ("CpuParticle", "particle"), ("GpuParticle", "gpuParticle"), ("PointSet", "pointSet"), ("WorldField", "worldField"),
        ("Topology", "topology"), ("Geometry", "geometry"), ("Render", "render"), ("Image", "image")
    ];

    private sealed record Table(IReadOnlyDictionary<GraphNodeKind, string> Names, IReadOnlyDictionary<string, GraphNodeDefinition> Definitions);
    private static readonly ConditionalWeakTable<IReadOnlyList<GraphNodeDefinition>, Table> Tables = new();
    private static Table Now => Tables.GetValue(GraphNodeDefinition.All, Make);

    /// <summary>The call of a node; null when its definition is missing.</summary>
    public static string? Name(GraphNodeKind kind) => Now.Names.GetValueOrDefault(kind);
    public static GraphNodeDefinition? Find(string call) => Now.Definitions.GetValueOrDefault(call);
    public static IEnumerable<string> All => Now.Definitions.Keys;

    private static Table Make(IReadOnlyList<GraphNodeDefinition> definitions)
    {
        var names = new Dictionary<GraphNodeKind, string>();
        var calls = new Dictionary<string, GraphNodeDefinition>(StringComparer.Ordinal);
        var known = definitions.Where(item => !UnknownNodes.IsUnknown(item)).ToArray();
        // A name that somebody chose goes before one that is made from a kind.
        foreach (var definition in known.OrderBy(item => item.Call is null))
        {
            var name = definition.Call ?? Made(definition);
            if (name == Unknown || !calls.TryAdd(name, definition)) calls.Add(name = definition.QualifiedName, definition);
            names.Add(definition.Kind, name);
        }
        // The full name of a node is always understood.
        foreach (var definition in known) calls.TryAdd(definition.QualifiedName, definition);
        return new(names, calls);
    }

    private static string Made(GraphNodeDefinition definition)
    {
        if (definition.Namespace != "LiberaFx") return definition.QualifiedName;
        var name = definition.TypeName;
        foreach (var (prefix, area) in Areas)
            if (name.Length > prefix.Length && name.StartsWith(prefix, StringComparison.Ordinal) && !char.IsLower(name[prefix.Length]))
                return area + "." + Lower(name[prefix.Length..]);
        return Lower(name);
    }

    /// <summary>GPUNoise is gpuNoise, CurlNoise is curlNoise.</summary>
    internal static string Lower(string name)
    {
        var capitals = name.TakeWhile(char.IsUpper).Count();
        var count = capitals == name.Length ? capitals : Math.Max(1, capitals - 1);
        return name[..count].ToLowerInvariant() + name[count..];
    }

    /// <summary>The name that a line without one has: the last word of its call.</summary>
    internal static string Implied(string call) => call[(call.LastIndexOf('.') + 1)..];
}
