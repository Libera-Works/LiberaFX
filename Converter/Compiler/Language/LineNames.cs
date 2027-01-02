using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Language;

/// <summary>
/// The names of the lines of one graph. A line keeps the name that it has, also when its card gets another title. Only a node whose name is seen from outside follows its title:
/// an input or output, and what other cards, a package or an engine find by its name.
/// </summary>
internal static class LineNames
{
    /// <summary>How many names with a number were tried, for tests.</summary>
    internal static int Tried { get; private set; }

    /// <param name="nodes">The nodes without the comments, and which of them are closed lines.</param>
    /// <param name="known">The names that lines have already.</param>
    /// <param name="root">The graph of a line 'main' would be the outermost one, so there no line has this name.</param>
    /// <param name="nameUnwired">True to derive names from node titles even when no wire currently reads them.</param>
    public static string[] Of(IReadOnlyList<(GraphNodeSnapshot Node, bool Closed)> nodes, IReadOnlyList<GraphConnectionSnapshot> wires, IReadOnlyDictionary<Guid, string> known, bool root, bool nameUnwired = false)
    {
        var names = new string?[nodes.Count];
        var taken = new HashSet<string>(StringComparer.Ordinal);
        if (root) taken.Add(EffectFile.Main);
        // The name of a value that has nothing else is what everybody writes, so it goes before a name that a line only happens to have.
        foreach (var index in Enumerable.Range(0, nodes.Count).OrderBy(index => nodes[index].Node.Kind != NamedValues.Declaration))
        {
            var (node, closed) = nodes[index];
            if ((known.GetValueOrDefault(node.Id) ?? (closed ? node.Name : null)) is { } name && !string.IsNullOrWhiteSpace(name) &&
                (closed || Own(node) is not { } own || IsOf(name, own)) && taken.Add(name)) names[index] = name;
        }
        // Where the numbers of a name go on: those before are taken, and hundreds of nodes can have one title.
        var numbers = new Dictionary<string, int>(StringComparer.Ordinal);
        var read = wires.Select(wire => wire.SourceNodeId).Concat(nodes.Select(item => item.Node.ReadsParameter?.NodeId).OfType<Guid>()).ToHashSet();
        foreach (var index in Enumerable.Range(0, nodes.Count).Where(index => names[index] is null).OrderBy(index => Own(nodes[index].Node) is null).ToArray())
        {
            var node = nodes[index].Node;
            var name = Own(node);
            if (name is null)
            {
                var implied = EffectCalls.Implied(Call(node.Kind));
                name = !nameUnwired && !read.Contains(node.Id) && node.ChildGraph is null && Words.IsPlain(implied) ? implied : Made(node.Name, implied);
            }
            var unique = name;
            var next = numbers.GetValueOrDefault(name, 2);
            while (!taken.Add(unique))
            {
                unique = Numbered(name, next++);
                Tried++;
            }
            numbers[name] = next;
            names[index] = unique;
        }
        return names!;
    }

    private static string Numbered(string name, int number) => name + (char.IsAsciiDigit(name[^1]) ? "_" : "") + number;

    /// <summary>The name itself, or the one with a number that it got as another line had it.</summary>
    private static bool IsOf(string line, string name) => line == name || line.StartsWith(name, StringComparison.Ordinal) &&
        int.TryParse(line.AsSpan(name.Length + (char.IsAsciiDigit(name[^1]) && line[name.Length] == '_' ? 1 : 0)), System.Globalization.NumberStyles.None, null, out var number) && line == Numbered(name, number);

    /// <summary>The name that a node has for others; null when its title is only for the reader.</summary>
    internal static string? Own(GraphNodeSnapshot node)
    {
        var kind = node.Kind;
        var name = kind == GraphNodeKind.InputSignal ? Parameter(node, "name") ?? node.Name
            : kind == NamedValues.Declaration ? Parameter(node, NamedValues.Name)
            : GroupBoundarySchema.IsInput(kind) || GroupBoundarySchema.IsOutput(kind) || SpawnableGroupSchema.IsInput(kind) || SpawnableGroupSchema.IsOutput(kind) ||
              SpawnableGroupSchema.IsSignalInput(kind) || SpawnableGroupSchema.IsSignalOutput(kind) || kind.Value.StartsWith("CpuParticleInput", StringComparison.Ordinal) ||
              kind.Value.StartsWith("SpawnInput", StringComparison.Ordinal) || IsFoundByName(kind) ? node.Name : null;
        return string.IsNullOrWhiteSpace(name) ? null : name;
    }

    /// <summary>Particle systems and fluids are what other cards read by name; a game's messages name the Spawnable Groups; an import names its assets after textures, materials and models.</summary>
    private static bool IsFoundByName(GraphNodeKind kind) => kind == GraphNodeKind.SpawnableGroup || CpuParticleSchema.IsContainer(kind) || GpuParticleEditorService.IsGpu(kind) ||
        FlowMapFieldSchema.Is(kind) || kind.Value is "ProceduralTexture" or "ProceduralMaterial" or "ProceduralModel" || VertexAnimationPins.Is(kind);

    internal static string? Parameter(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() : null;

    /// <summary>"Random In Sphere" is randomInSphere.</summary>
    private static string Made(string title, string implied)
    {
        var words = new List<string>();
        var word = new StringBuilder();
        foreach (var c in title + " ")
            if (char.IsLetterOrDigit(c)) word.Append(c);
            else if (word.Length > 0)
            {
                words.Add(word.ToString());
                word.Clear();
            }
        if (words.Count == 0) return Words.IsPlain(implied) ? implied : "node";
        var name = EffectCalls.Lower(words[0]) + string.Concat(words.Skip(1).Select(item => char.ToUpperInvariant(item[0]) + item[1..]));
        if (!Words.IsStart(name[0])) name = "_" + name;
        return Words.IsKept(name) ? name + "_" : name;
    }

    /// <summary>The call that the line of a node has.</summary>
    public static string Call(GraphNodeKind kind) => EffectCalls.Name(kind)
        ?? (kind.Value.Split('.').All(Words.IsPlain) && kind.Value != EffectCalls.Unknown && EffectCalls.Find(kind.Value) is null ? kind.Value : EffectCalls.Unknown);
}
