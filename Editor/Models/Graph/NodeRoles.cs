using LiberaFx.Converter.Language;

namespace LiberaFx.Models.Graph;

/// <summary>
/// What a node is for the rest of the program, in words of its JSON (#648, docs/design/node-roles.md). The editor and the converter ask
/// these and do not compare names of nodes. A node that leaves a word out is none of it.
/// </summary>
/// <param name="Draws">The kind of renderer: see <see cref="Drawings"/>.</param>
/// <param name="Collects">What a card of the World Field takes from others: see <see cref="Collections"/>.</param>
/// <param name="From">"engine": the card stands for a resource of the game engine.</param>
/// <param name="Births">How long a rate of births goes on: "endless", "onSignal" or "finite". Null counts as endless.</param>
/// <param name="BirthsWhen">The word counts only while a value of the card is so; otherwise the births are endless.</param>
/// <param name="Space">What the work of the card follows: "effect" or "emitter". "world": its one output, which the file does not list, has a place in the world.</param>
/// <param name="SpaceWhen">The word counts only while a value of the card is so.</param>
/// <param name="SpaceUnlessWired">The word counts only while this input has no wire.</param>
/// <param name="Size">What the card needs besides its pins and fields: extra width and height.</param>
public sealed record NodeRoles(string? Draws = null, string? Collects = null, string? From = null, string? Births = null, NodeParameterCondition? BirthsWhen = null,
    string? Space = null, NodeParameterCondition? SpaceWhen = null, string? SpaceUnlessWired = null, (double Width, double Height)? Size = null)
{
    public static NodeRoles None { get; } = new();

    public static readonly IReadOnlyList<string> Drawings = 
        [RendererDrawings.Sprite, RendererDrawings.Model, RendererDrawings.Decal, RendererDrawings.Light, RendererDrawings.Metaball, RendererDrawings.Ribbon, RendererDrawings.RadialBlur];
    public static readonly IReadOnlyList<string> Collections = [FieldCollections.Particles, FieldCollections.Fluids, FieldCollections.Fields, FieldCollections.Game];
    /// <summary>What a value can name. A value that gives the name has "gives"; one that takes it has the same word as the kind of its editor.</summary>
    public static readonly IReadOnlyList<string> Things = 
        [NamedThings.PointSet, NamedThings.Field, NamedThings.Topology, NamedThings.Attribute, NamedThings.PointAttribute, NamedThings.Variable, NamedThings.ParticleSystem, NamedThings.Event];
    internal static readonly IReadOnlyList<string> OutputSpaces = [CardSpace.World, CardSpace.Emitter];

    internal static NodeRoles Of(GraphNodeDefinition.NodeFile node, NodeParameterCondition? birthsWhen, NodeParameterCondition? spaceWhen,
        IReadOnlyList<GraphInputPortDefinition>? inputs, IReadOnlyList<NodeParameterDefinition> values)
    {
        if (birthsWhen is not null && node.Births is null) throw new InvalidDataException("\"birthsWhen\" needs \"births\".");
        if ((spaceWhen is not null || node.SpaceUnlessWired is not null) && node.Space is null) throw new InvalidDataException("\"spaceWhen\" and \"spaceUnlessWired\" need \"space\".");
        if (node.Space == CardSpace.World && node.OutputPorts is not null) throw new InvalidDataException("The \"space\" \"world\" stands at the output.");
        foreach (var when in new[] { birthsWhen, spaceWhen })
            if (when is not null && values.All(value => value.Id != when.Parameter)) throw new InvalidDataException($"The node has no value '{when.Parameter}'.");
        if (node.SpaceUnlessWired is { } input) Input(input, inputs);
        if (node.Draws is not null && node.RendererTarget is null) throw new InvalidDataException("Only a renderer \"draws\".");
        if (node.Draws is not null && node.Renderer is not null) throw new InvalidDataException("\"draws\" is for the standard renderers. A project's own has \"renderer\".");
        if (node.Size is not (null or { Length: 2 }) || node.Size?.Any(side => !double.IsFinite(side)) == true) throw new InvalidDataException("\"size\" is a width and a height.");
        var roles = new NodeRoles(Word("draws", node.Draws, Drawings), Word("collects", node.Collects, Collections), Word("from", node.From, ["engine"]),
            Word("births", node.Births, [EmissionBirths.Endless, EmissionBirths.OnSignal, EmissionBirths.Finite]), birthsWhen, Word("space", node.Space, [CardSpace.Effect, CardSpace.Emitter, CardSpace.World]), spaceWhen, node.SpaceUnlessWired,
            node.Size is { } size ? (size[0], size[1]) : null);
        return roles == None ? None : roles;
    }

    /// <summary>The inputs of an output's "passes".</summary>
    internal static IReadOnlyList<string> Passes(List<string>? passes, IReadOnlyList<GraphInputPortDefinition>? inputs)
    {
        foreach (var input in passes ?? []) Input(input, inputs);
        return passes?.AsReadOnly() ?? (IReadOnlyList<string>)[];
    }

    /// <summary>The value of a word, which must be one of those that it can have.</summary>
    internal static string? Word(string word, string? value, IReadOnlyList<string> known) => value is null || known.Contains(value) ? value
        : throw new InvalidDataException($"\"{word}\" cannot be '{value}'. It is one of {string.Join(", ", known)}." + NearNames.Hint(value, known));

    private static void Input(string id, IReadOnlyList<GraphInputPortDefinition>? inputs)
    {
        if (inputs?.Any(input => input.Id == id) != true) throw new InvalidDataException($"The node has no input '{id}'." + NearNames.Hint(id, inputs?.Select(input => input.Id) ?? []));
    }
}
