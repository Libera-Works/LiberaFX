using System.Runtime.CompilerServices;
using System.Text.RegularExpressions;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Language;

/// <summary>
/// #395: the calls of the effect language. They come from the node definitions: the name of a call is the "call" of the definition, or made
/// from its kind, and its pins are the ports and parameters. So a new node is in the language as soon as its definition is there.
/// </summary>
public static partial class EffectCalls
{
    /// <summary>The call of a node whose definition is missing and whose kind is no word: <c>unknown('kind', …)</c>.</summary>
    public const string Unknown = "unknown";

    // The areas of the catalog: ImageNoise is image.noise.
    private static readonly (string Prefix, string Area)[] Areas =
    [
        ("CpuParticle", "particle"), ("GpuParticle", "gpuParticle"), ("PointSet", "pointSet"), ("WorldField", "worldField"),
        ("Topology", "topology"), ("Geometry", "geometry"), ("Render", "render"), ("Image", "image")
    ];

    private sealed record Table(IReadOnlyDictionary<GraphNodeKind, string> Names, IReadOnlyDictionary<string, GraphNodeDefinition> Definitions,
        IReadOnlyList<(string Call, string Id)> Renderers);
    private static readonly ConditionalWeakTable<IReadOnlyList<GraphNodeDefinition>, Table> Tables = new();
    private static Table Now => Tables.GetValue(GraphNodeDefinition.All, Make);

    /// <summary>The call of a node; null when its definition is missing.</summary>
    public static string? Name(GraphNodeKind kind) => Now.Names.GetValueOrDefault(kind);
    public static GraphNodeDefinition? Find(string call) => Now.Definitions.GetValueOrDefault(call);
    public static IEnumerable<string> All => Now.Definitions.Where(item => !IsFormer(item.Value.Kind)).Select(item => item.Key);

    /// <summary>A card that only old files have: a GPU particle was a card of its own with renderers of its own (gpuParticles, gpuParticle.*). Today it is
    /// <c>particles(runsOn: .Gpu)</c> with <c>particle.*</c>. The upgrade reads the old files with this language, so the words stay known; nobody is offered them.</summary>
    internal static bool IsFormer(GraphNodeKind kind) => kind.Value.StartsWith("GpuParticle", StringComparison.Ordinal) || GraphNodeDefinition.Find(kind)?.TypeName.StartsWith("GpuParticle", StringComparison.Ordinal) == true;

    /// <summary>What a former card is called inside today's Particle card; null when the word is right there.</summary>
    internal static string? Today(GraphNodeDefinition definition, GraphNodeKind? owner) =>
        owner is { } card && CpuParticleSchema.IsContainer(card) && IsFormer(definition.Kind) && Name(definition.Kind) is { } call && call.IndexOf('.') is > 0 and var dot ? "particle" + call[dot..] : null;

    /// <summary>What <c>input</c> or <c>capture</c> calls the type of an input of the graph: the end of its kind, or of its call where that is an enum. Null for another node.</summary>
    internal static string? TypeWord(GraphNodeDefinition definition, string prefix) => !definition.TypeName.StartsWith(prefix, StringComparison.Ordinal) ? null
        : definition.Call is { } call && call.StartsWith(Lower(prefix) + ".", StringComparison.Ordinal) ? call[(prefix.Length + 1)..] : Scalar(definition.TypeName[prefix.Length..]) is var word && word == "Int32" ? "Int" : word;

    // ---- Renderers

    /// <summary>A Render Output says which renderer it belongs to by an id. In the text it is the call of that renderer.</summary>
    internal static bool IsRenderer(GraphNodeDefinition? definition, string parameter) => definition?.Kind.Value == RenderGraphSchema.OutputKind && parameter == RenderGraphSchema.RendererTypeParameter;
    /// <summary>The call of the renderer with this id; null when there is none, or when the text of the id is not the one that <see cref="RendererId"/> gives.</summary>
    internal static string? Renderer(string id) => Renderers.FirstOrDefault(item => item.Id == id).Call;
    internal static string? RendererId(string call) => Renderers.FirstOrDefault(item => item.Call == call).Id;
    internal static IEnumerable<(string Call, string Id)> Renderers => Now.Renderers;
    /// <summary>The renderers that a message names.</summary>
    internal static string RendererList => string.Join(", ", Renderers.Select(item => item.Call).Where(call => !IsFormer(Find(call)!.Kind)));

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
        return new(names, calls, [.. known.Where(item => item.RenderGraph is not null).DistinctBy(item => item.TypeId).Select(item => (names[item.Kind], item.TypeId.ToString("D")))
            .OrderBy(item => item.Item1, StringComparer.Ordinal)]);
    }

    private static string Made(GraphNodeDefinition definition)
    {
        if (definition.Namespace != "LiberaFx") return definition.QualifiedName;
        var name = Scalar(definition.TypeName);
        foreach (var (prefix, area) in Areas)
            if (name.Length > prefix.Length && name.StartsWith(prefix, StringComparison.Ordinal) && !char.IsLower(name[prefix.Length]))
                return area + "." + Lower(name[prefix.Length..]);
        return Lower(name);
    }

    /// <summary>One number is a Scalar in the text, as on the pins (<see cref="GraphNodeDefinition.DisplayPortType"/>): RandomFloat is randomScalar.</summary>
    private static string Scalar(string name) => ScalarWord().Replace(name, "Scalar");
    [GeneratedRegex("Float(?![a-z0-9]|X[0-9])")]
    private static partial Regex ScalarWord();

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
