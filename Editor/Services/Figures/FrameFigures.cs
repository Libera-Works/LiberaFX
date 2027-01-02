using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets;
using LiberaFx.Views.Graph;

namespace LiberaFx.Services.Figures;

/// <summary>#362: figures of the cards inside the frame of a comment, made without an assistant: the F-Curves in one figure over their seconds, the curves from 0 to 1 in one, and each shape in one.</summary>
internal static class FrameFigures
{
    private const int CurvePoints = 65, ShapePoints = 256, MaximumLines = 24, MostCurves = 8, Tries = 100;

    /// <summary>The cards of a level that stand in the frame, from left to right.</summary>
    public static IReadOnlyList<GraphNodeSnapshot> Inside(GraphSnapshot level, Guid comment, double width, double height)
    {
        var frame = level.Nodes.First(node => node.Id == comment);
        return [.. level.Nodes.Where(node => node.Kind != GraphNodeKind.Comment && node.X >= frame.X && node.X <= frame.X + width && node.Y >= frame.Y && node.Y <= frame.Y + height)
            .OrderBy(node => node.X).ThenBy(node => node.Y)];
    }

    /// <summary>Empty when nothing in the frame can be drawn. Points that are not made yet are waited for, a few seconds at most.</summary>
    public static async Task<IReadOnlyList<CommentFigure>> OfAsync(IReadOnlyList<GraphNodeSnapshot> cards)
    {
        var figures = new List<CommentFigure>();
        foreach (var curves in new[] { cards.Where(card => card.Curve is { Keys.Count: > 0 }).Select(Course), cards.SelectMany(Curves) })
            if (curves.Take(MostCurves).Select((curve, index) => curve with { Color = CommentFigure.Colors[index % CommentFigure.Colors.Count] }).ToArray() is { Length: > 0 } items)
                figures.Add(new("", null, null, true, false, items));
        foreach (var card in cards.Where(IsShape))
        {
            if (figures.Count == CommentFigure.MaximumFigures) break;
            PointSetStats? stats = null;
            for (var turn = 0; turn < Tries && !PointSetCardStats.TryGet(card, out stats); turn++) await Task.Delay(50);
            if (stats is not null && Shape(stats) is { Count: > 0 } items) figures.Add(new(Short(card.Name), null, null, false, true, items));
        }
        // A comment keeps only so much: every second place goes until it fits.
        while (CommentFigure.Write(figures).Length > CommentFigure.MaximumLength && figures.Any(figure => figure.Items.Any(item => item.Places.Count > 2)))
            figures = [.. figures.Select(figure => figure with { Items = [.. figure.Items.Select(item => item with { Places = Thin([.. item.Places], (item.Places.Count + 1) / 2) })] })];
        return figures;
    }

    private static string Short(string name) => name.Length <= CommentFigure.MaximumText ? name : name[..CommentFigure.MaximumText];

    private static bool IsShape(GraphNodeSnapshot node) => ShapeCards.IsModel(node) || node.Kind.Value == PointSetTable.ProceduralSplineKind || BakedPointSources.Find(node.Kind.Value) is not null;

    private static FigureItem Course(GraphNodeSnapshot node)
    {
        var (from, to) = (node.Curve!.Keys.Min(key => key.TimeSeconds), node.Curve.Keys.Max(key => key.TimeSeconds));
        if (to <= from) to = from + 1; // one key: a value that stays
        return new(FigureShape.Line, [.. Enumerable.Range(0, CurvePoints).Select(index => from + (to - from) * index / (CurvePoints - 1)).Select(time => (Round(time), Round(FCurve.Evaluate(node.Curve, time))))],
            "", Short(node.Name), CommentFigure.Colors[0]);
    }

    private static IEnumerable<FigureItem> Curves(GraphNodeSnapshot node)
    {
        var parameters = GraphNodeDefinition.Find(node.Kind)?.Parameters.Where(parameter => parameter.Type == CurveParameter.Type).ToArray() ?? [];
        foreach (var parameter in parameters)
        {
            // Of several curves only those that the author set, each with its own name.
            if (parameters.Length > 1 && node.Parameters?.Any(item => item.Id == parameter.Id && !NodeParameter.ValuesEqual(item.Value, parameter.DefaultValue)) != true) continue;
            var value = node.Parameters?.FirstOrDefault(item => item.Id == parameter.Id)?.Value ?? parameter.DefaultValue;
            if (!CurveParameter.IsValid(value)) continue;
            var curve = CurveParameter.Parse(value);
            yield return new(FigureShape.Line, [.. Enumerable.Range(0, CurvePoints).Select(index => index / (CurvePoints - 1d)).Select(time => (Round(time), Round(curve.Evaluate(time))))],
                "", Short(parameters.Length > 1 ? $"{node.Name}: {parameter.Name}" : node.Name), CommentFigure.Colors[0]);
        }
    }

    // Seen as on the cards.
    private static IReadOnlyList<FigureItem> Shape(PointSetStats stats)
    {
        const double size = 1000;
        var places = PointPicture.Places(stats, size, size).Select(place => (Round(place.X / size), Round(1 - place.Y / size))).ToArray();
        FigureItem Line(IEnumerable<(double, double)> line) => new(FigureShape.Line, [.. line], "", "", CommentFigure.Colors[0]);
        if (stats.IsPath)
        {
            int[] starts = [.. stats.Starts.Append(0).Where(start => start < places.Length).Distinct().Order(), places.Length];
            var lines = starts.Zip(starts.Skip(1)).Where(part => part.Second - part.First > 1).ToArray();
            if (lines.Length is > 0 and <= CommentFigure.MaximumItems) return [.. lines.Select(part => Line(Thin(places[part.First..part.Second], ShapePoints / lines.Length)))];
        }
        else if (stats.Edges.Count is > 0 and <= MaximumLines && places.Length == stats.Sample.Length / 3)
            return [.. stats.Edges.Select(edge => Line([places[edge.From], places[edge.To]]))];
        return places.Length == 0 ? [] : [new(FigureShape.Points, Thin(places, ShapePoints), "", "", CommentFigure.Colors[0])];
    }

    // The first and the last place stay.
    private static IReadOnlyList<(double, double)> Thin((double, double)[] places, int most) => places.Length <= (most = Math.Max(2, most)) ? places
        : [.. Enumerable.Range(0, most).Select(index => places[(int)((long)index * (places.Length - 1) / (most - 1))])];

    private static double Round(double value) => Math.Round(value, 4);
}
