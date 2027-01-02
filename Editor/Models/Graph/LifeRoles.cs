using LiberaFx.Converter.Cpu;

namespace LiberaFx.Models.Graph;

/// <summary>How long the births of a card in an Emission go on (node JSON "births", #648).</summary>
public static class EmissionBirths
{
    public const string Endless = "endless", OnSignal = "onSignal", Finite = "finite";

    /// <summary>The word of the card as its values are now; null: it says nothing, and its births count as endless.</summary>
    public static string? Of(GraphNodeSnapshot node) => GraphNodeDefinition.Find(node.Kind)?.Roles is { Births: { } births } roles && roles.BirthsWhen.IsMetBy(node) ? births : null;

    /// <summary>Whether the value of the card, or its default, is as a word asks; also true without a condition.</summary>
    internal static bool IsMetBy(this NodeParameterCondition? when, GraphNodeSnapshot node) => when is null || when.IsMet(PointSetTable.EffectiveValue(node, when.Parameter));
}

/// <summary>Which Signals a card only passes on (node JSON "passes" at an output, #648).</summary>
public static class SignalPasses
{
    /// <summary>The inputs whose Signal comes out at this output; none: a Signal starts here. An output that the file does not list,
    /// such as a further one of Sequence, and no output at all stand for every output of the card.</summary>
    public static IReadOnlyList<string> Of(GraphNodeKind kind, string? output = null)
    {
        var ports = GraphNodeDefinition.Find(kind)?.OutputPorts ?? [];
        return ports.FirstOrDefault(port => port.Id == output) is { } listed ? listed.Passes : [.. ports.SelectMany(port => port.Passes).Distinct()];
    }
}
