using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// The Join Lines card (docs/design/join-lines.md): the lines of up to eight cards as one Point Set, one after the other, so that whatever reads
/// the lines of a set needs one input. <see cref="PointSetTable.Alone"/> puts the cards into its child graph, in the order of the inputs.
/// </summary>
public sealed class JoinedLines : IBakedPointSource
{
    public const string JoinKind = "PointSetJoinLines";

    public static JoinedLines Instance { get; } = new();

    public string Kind => JoinKind;
    public bool TakesSource => true;
    public ShapeAbility Ability(GraphNodeSnapshot node) => ShapeAbility.Lines;

    /// <summary>It has curves and no points: only the attributes are of use, for lists of names.</summary>
    public BakedPoints Points(GraphNodeSnapshot node, string set) =>
        new([.. (node.ChildGraph?.Nodes ?? []).SelectMany(card => BakedPointSources.Find(card.Kind.Value)?.Points(card, set).Columns ?? []).DistinctBy(column => column.Name)],
            () => throw new InvalidDataException($"Point Set '{set}': '{node.Name}' has lines and no points."));

    public ProceduralCurve? Curve(GraphNodeSnapshot node, string set)
    {
        var cards = node.ChildGraph?.Nodes ?? [];
        if (cards.Count == 0) throw new InvalidDataException($"Point Set '{set}': '{node.Name}' has no lines. Connect a Procedural Spline, a Text with Points set to Curves, or a Branches card.");
        return Join([.. cards.Select(card => (card.Name, BakedPointSources.CurveOf(card, set, node.Name)))], set);
    }

    internal static ProceduralCurve Join(IReadOnlyList<(string Name, ProceduralCurve Curve)> given, string set)
    {
        if (given.Count == 1) return given[0].Curve;
        if (given.Sum(item => (long)item.Curve.KnotCount) is var knots && knots > ProceduralCurve.MaxKnots)
            throw new InvalidDataException(FormattableString.Invariant($"Point Set '{set}': its lines have {knots:N0} knots together, and a Point Set has at most {ProceduralCurve.MaxKnots:N0}."));
        var curves = given.Select(item => item.Curve.AsBezier()).ToArray();
        return new(ProceduralCurve.Bezier, false, [.. curves.SelectMany(curve => curve.Knots)])
        {
            Strips = [.. curves.SelectMany(Strips)],
            Parts = Parts(given, set)
        };
    }

    private static IReadOnlyList<(int Knots, bool Closed)> Strips(ProceduralCurve curve) => curve.Strips ?? [(curve.KnotCount, curve.Closed)];

    // The attributes of all. Lines that have no parts and come one after the other are one part beside the letters of a text, so a Fill makes
    // a hole in one of them with the next.
    private static CurveParts? Parts(IReadOnlyList<(string Name, ProceduralCurve Curve)> given, string set)
    {
        if (given.All(item => item.Curve.Parts is null)) return null;
        var parts = new List<CurveParts>();
        for (var index = 0; index < given.Count; index++)
        {
            if (given[index].Curve.Parts is { } own) { parts.Add(own); continue; }
            var lines = Strips(given[index].Curve).Count;
            while (index + 1 < given.Count && given[index + 1].Curve.Parts is null) lines += Strips(given[++index].Curve).Count;
            parts.Add(new([lines], []));
        }
        var columns = new List<CurveParts.Column>();
        foreach (var same in parts.SelectMany(part => part.Columns).GroupBy(column => column.Name))
        {
            var first = same.First();
            if (same.Any(column => column.Width != first.Width || column.InPart != first.InPart))
                throw new InvalidDataException($"Point Set '{set}': the lines of {string.Join(" and ", given.Where(item => item.Curve.Parts?.Columns.Any(column => column.Name == same.Key) == true).Select(item => $"'{item.Name}'"))} have different values of the name '{same.Key}'. Rename one of them.");
            columns.Add(first with { Values = [.. parts.SelectMany(part => part.Columns.FirstOrDefault(column => column.Name == same.Key)?.Values ?? Missing(same.Key, part.Strips.Count))] });
        }
        return new([.. parts.SelectMany(part => part.Strips)], columns);
    }

    // A line without branches is as wide as it is, and there from the start to the end.
    private static IEnumerable<float> Missing(string name, int parts) => Enumerable.Repeat(name is BranchCurves.WidthName or BranchCurves.SpanName ? 1f : 0f, parts * 4);
}
