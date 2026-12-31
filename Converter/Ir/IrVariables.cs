namespace LiberaFx.Converter.Ir;

public enum IrVariableCardKind { Declares, Reads, Sets }

/// <param name="Used">Of a Read: something reads it. Of a Set: something runs it.</param>
/// <param name="Initial">Of the card that declares.</param>
public readonly record struct IrVariableCard(IrVariableCardKind Kind, string Name, bool Used = true, IReadOnlyList<double>? Initial = null);

/// <summary>
/// #359: what a Variable is on every target (docs/design/variables.md). Where its memory is, a hidden attribute, custom channels or a node of
/// the running effect, is the target's part.
/// </summary>
/// <param name="Remembers">Something sets it and something reads it. Any other variable is its initial value, and its Sets are nothing.</param>
public sealed record IrVariable<TNode>(TNode Card, string Name, IReadOnlyList<double> Initial, IReadOnlyList<TNode> Reads, IReadOnlyList<TNode> Sets, bool Remembers)
{
    /// <summary>The numbers that must be written before the first step: new memory is 0.</summary>
    public IEnumerable<(int Lane, double Number)> Starts => Remembers ? Initial.Select((number, lane) => (lane, number)).Where(start => start.number != 0) : [];
}

public static class IrVariables
{
    /// <summary>The variables of one graph or kernel, in the order of their cards. <paramref name="card"/>: null for any other node.</summary>
    public static IReadOnlyList<IrVariable<TNode>> Of<TNode>(IEnumerable<TNode> nodes, Func<TNode, IrVariableCard?> card)
    {
        var cards = nodes.Select(node => (Node: node, Card: card(node))).Where(item => item.Card is not null).Select(item => (item.Node, Card: item.Card!.Value)).ToArray();
        return [.. cards.Where(item => item.Card.Kind == IrVariableCardKind.Declares).Select(item =>
        {
            var uses = cards.Where(use => use.Card.Kind != IrVariableCardKind.Declares && use.Card.Name == item.Card.Name).ToLookup(use => use.Card.Kind);
            return new IrVariable<TNode>(item.Node, item.Card.Name, item.Card.Initial ?? [],
                [.. uses[IrVariableCardKind.Reads].Select(use => use.Node)], [.. uses[IrVariableCardKind.Sets].Select(use => use.Node)],
                uses[IrVariableCardKind.Reads].Any(use => use.Card.Used) && uses[IrVariableCardKind.Sets].Any(use => use.Card.Used));
        })];
    }
}
