using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The Branches card (#657, docs/design/branches.md): takes the curves of a Procedural Spline, a Text or another Branches card, and gives
/// them with smaller lines that start on them. <see cref="PointSetTable.Alone"/> puts what it takes into its child graph.
/// </summary>
public sealed class BranchPointSource : IBakedPointSource
{
    public const string BranchKind = "PointSetBranches";

    /// <summary>The attributes of each line, in this order.</summary>
    public static IReadOnlyList<PointAttributeColumns.Column> Columns { get; } = [.. BranchCurves.Names.Select(name => new PointAttributeColumns.Column(name, 1))];

    public static BranchPointSource Instance { get; } = new();

    public string Kind => BranchKind;
    public bool TakesSource => true;
    public ShapeAbility Ability(GraphNodeSnapshot node) => ShapeAbility.Lines;

    /// <summary>It has curves and no points: only the attributes are of use, for lists of names.</summary>
    public BakedPoints Points(GraphNodeSnapshot node, string set) => new(Columns, () => throw NoCurves(set));

    public ProceduralCurve? Curve(GraphNodeSnapshot node, string set)
    {
        var given = node.ChildGraph?.Nodes.FirstOrDefault() ?? throw NoCurves(set);
        var curve = given.Kind.Value == PointSetTable.ProceduralSplineKind ? ProceduralSplineKnots.Read(given, set)
            : BakedPointSources.Find(given.Kind.Value)?.Curve(given, set);
        if (curve is null)
            throw new InvalidDataException($"Point Set '{set}': '{node.Name}' takes lines, and '{given.Name}' has none that are known before the game runs. " +
                "Connect a Procedural Spline, a Text with Points set to Curves, or another Branches card directly.");
        return BranchCurves.Grow(curve, Read(node, set), set);
    }

    private static InvalidDataException NoCurves(string set) =>
        new($"Point Set '{set}': its Branches card has no lines to start from. Connect a Procedural Spline, a Text with Points set to Curves, or another Branches card.");

    private static BranchRule Read(GraphNodeSnapshot node, string set)
    {
        double Number(string id, string name, double least, double most)
        {
            var value = PointSetTable.EffectiveValue(node, id);
            return value.ValueKind == JsonValueKind.Number && value.GetDouble() is var number && number >= least && number <= most ? number
                : throw new InvalidDataException(FormattableString.Invariant($"Point Set '{set}': {name} of '{node.Name}' must be from {least} to {most}."));
        }
        int Whole(string id, string name, int least, int most) => (int)Math.Round(Number(id, name, least, most));
        string Choice(string id) => PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.String } text ? text.GetString() ?? "" : "";
        bool On(string id) => PointSetTable.EffectiveValue(node, id).ValueKind == JsonValueKind.True;
        var pull = PointSetTable.EffectiveValue(node, "pull") is { ValueKind: JsonValueKind.Array } list && list.GetArrayLength() == 3
            ? list.EnumerateArray().Select(item => item.ValueKind == JsonValueKind.Number ? item.GetDouble() : double.NaN).ToArray() : [double.NaN];
        if (pull.Any(value => !(Math.Abs(value) <= 100))) throw new InvalidDataException($"Point Set '{set}': Pull of '{node.Name}' needs three numbers from -100 to 100.");
        var rule = new BranchRule
        {
            Levels = Whole("levels", "Levels", 0, BranchRule.MaximumLevels), Count = Whole("count", "Branches", 1, 256),
            From = Number("from", "From", 0, 1), To = Number("to", "To", 0, 1), Angle = Number("angle", "Angle", 0, 180),
            Around = Choice("around") switch
            {
                "sides" => BranchRule.Places.Sides, "turn" => BranchRule.Places.Turn, "random" => BranchRule.Places.Random,
                var other => throw new InvalidDataException($"Point Set '{set}': '{node.Name}' has no place '{other}' for its branches.")
            },
            Ground = Choice("plane") == "ground", Turn = Number("turn", "Turn", -360, 360),
            Length = Number("length", "Length", 0, 100), LengthCurve = CurveParameter.Parse(PointSetTable.EffectiveValue(node, "lengthCurve")).Evaluate,
            Width = Number("width", "Width", 0, 100), Kinks = Whole("kinks", "Kinks", 0, 256), KinkSize = Number("kinkSize", "Kink size", 0, 10),
            KinkGiven = On("kinkGiven"), Smooth = On("smooth"), Pull = (pull[0], pull[1], pull[2]),
            Random = Number("random", "Random", 0, 1), Seed = Whole("seed", "Seed", 0, int.MaxValue), Variants = Whole("variants", "Variants", 1, 64)
        };
        return rule.To >= rule.From ? rule : throw new InvalidDataException($"Point Set '{set}': To of '{node.Name}' must not be before From.");
    }
}
