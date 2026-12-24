using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #361: Sin, Cos, Tan, ATan2, Pow, Exp and Log are one node each, with a fast and an exact formula. The project says which one
/// (its settings file), a node may say otherwise (<see cref="ParameterId"/>), and the converter puts the result into the package:
/// the fast formula is a node of the converter's own (<see cref="FastPrefix"/>), so nothing is decided while an effect plays.
/// </summary>
public static class MathPrecision
{
    public const string Fast = "fast";
    public const string Exact = "exact";
    public const string ParameterId = "precision";
    /// <summary>The names of the fast formulas, followed by the name of the node.</summary>
    public const string FastPrefix = "MathRuntimeFast";

    private static readonly Dictionary<GraphNodeKind, GraphNodeKind> FastKinds =
        new[] { "Sin", "Cos", "Tan", "ATan2", "Pow", "Exp", "Log" }.ToDictionary(name => new GraphNodeKind(name), name => new GraphNodeKind(FastPrefix + name));

    /// <summary>What the project of the running editor or converter says.</summary>
    public static string Current { get; set; } = Fast;

    public static bool IsNode(GraphNodeKind kind) => FastKinds.ContainsKey(kind);

    public static void Validate(string? value)
    {
        if (value is not (null or Fast or Exact)) throw new InvalidDataException("mathPrecision is \"fast\" or \"exact\".");
    }

    /// <summary>The formula that this node uses: its own choice, else the project's.</summary>
    public static string Of(GraphNodeSnapshot node) => Of(Own(node), node.Name);

    /// <param name="own">What is set on the node; empty for the project's.</param>
    public static string Of(string own, string name) => own switch
    {
        "" => Current,
        Fast or Exact => own,
        _ => throw new InvalidDataException($"The precision of '{name}' is \"fast\", \"exact\" or empty, not \"{own}\".")
    };

    private static string Own(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(item => item.Id == ParameterId)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";

    /// <summary>Settles the formula of every maths node, once and on the document as it was authored: nodes that later steps add are exact.</summary>
    public static GraphSnapshot Lower(GraphSnapshot graph) => Contains(graph) ? Settle(GroupExposedItems.Materialize(graph)) : graph;

    private static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node => IsNode(node.Kind) || node.ChildGraph is { } child && Contains(child));

    private static GraphSnapshot Settle(GraphSnapshot graph) => graph with
    {
        Nodes = graph.Nodes.Select(node =>
        {
            if (node.ChildGraph is { } child) node = node with { ChildGraph = Settle(child) };
            if (!FastKinds.TryGetValue(node.Kind, out var fast)) return node;
            return node with
            {
                Kind = Of(node) == Fast ? fast : node.Kind,
                Parameters = node.Parameters?.Where(item => item.Id != ParameterId).ToArray()
            };
        }).ToArray(),
        ExposedItems = null // their values are in the nodes by now
    };
}
