using LiberaFx.Converter.Language;
using LiberaFx.Models.Graph;

namespace LiberaFx.ViewModels.Graph;

/// <summary>#641: the texts of all formulas of one graph. Each is made once, and made again only after an edit that one of them can see: a value on a card changes none.</summary>
internal sealed class FormulaTexts
{
    private readonly HashSet<ExpressionOwner> _marks;
    private readonly Dictionary<(Guid Node, string? Port), (string? Text, string? Bare)> _texts = [];
    private readonly Lazy<HashSet<string>> _taken;
    private GraphSnapshot _level;
    private EffectPrinter.Expressions? _printed, _before;

    public GraphNodeKind? Owner { get; }
    public IReadOnlyDictionary<Guid, string>? Names { get; }

    /// <param name="before">Those of the graph before the edit.</param>
    public FormulaTexts(GraphSnapshot level, GraphNodeKind? owner, IReadOnlyDictionary<Guid, string>? names, FormulaTexts? before)
    {
        (_level, Owner, Names, _before) = (level, owner, names, before?._printed ?? before?._before);
        _marks = [.. level.Nodes.Select(node => node.ExpressionOwner).OfType<ExpressionOwner>()];
        _taken = new(() => ExpressionNodes.TakenNames(_level, Owner, Names));
    }

    /// <summary>Whether this input has a formula.</summary>
    public bool Has(ExpressionOwner mark) => _marks.Contains(mark);

    public string? Text(Guid node, string? port) => Of(node, port).Text;

    /// <summary>As somebody writes it: time, not time().</summary>
    public string? Bare(Guid node, string? port) => Of(node, port).Bare;

    private (string? Text, string? Bare) Of(Guid node, string? port)
    {
        if (_texts.TryGetValue((node, port), out var known)) return known;
        if (_printed is null) (_printed, _before) = (new(_level, Owner, Names, _before), null);
        var text = _printed.Text(node, port);
        return _texts[(node, port)] = (text, text is null ? null : ExpressionNodes.Bare(text, _taken));
    }

    /// <summary>Takes the graph after an edit. False when a formula can have another text in it.</summary>
    public bool Follow(GraphSnapshot level)
    {
        if (ReferenceEquals(level, _level)) return true;
        if (level.Nodes.Count != _level.Nodes.Count || level.Code != _level.Code || !ReferenceEquals(level.ExposedItems, _level.ExposedItems) || !level.Connections.SequenceEqual(_level.Connections)) return false;
        for (var index = 0; index < level.Nodes.Count; index++)
            if (level.Nodes[index] != _level.Nodes[index] && !SaysTheSame(_level.Nodes[index], level.Nodes[index])) return false;
        _level = level;
        return true;
    }

    // A formula has the names of the cards that it reads, and those of their pins. Of the values of a card it has none.
    private static bool SaysTheSame(GraphNodeSnapshot before, GraphNodeSnapshot after)
    {
        if (before with { X = after.X, Y = after.Y } == after) return true;
        return after.ExpressionOwner is null && before with { X = after.X, Y = after.Y, Parameters = after.Parameters } == after && LineNames.Own(before) == LineNames.Own(after) &&
            after.Kind != NamedValues.Declaration && after.Kind != NamedValues.Usage && !GraphPolymorphism.IsHiddenVariant(after.Kind) && IsPlain(before) && IsPlain(after);
    }

    /// <summary>Its pins are those of every node of its kind, whatever its values are.</summary>
    private static bool IsPlain(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind) is { PixelOperator: null } definition && ReferenceEquals(NodePins.Effective(node), definition);
}
