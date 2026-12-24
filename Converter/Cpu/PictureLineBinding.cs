using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #467: a Distance to Lines node that takes its lines from a Point Set gets them as strips before its picture is compiled, so
/// nothing after this knows a second kind of lines. The export and the pictures of the editor both come through here.
/// </summary>
internal static class PictureLineBinding
{
    /// <summary>What the effect says about a Point Set: its curves, or why a picture cannot have them.</summary>
    public enum Lines { Curves, Missing, Points, WhilePlaying }

    public static GraphSnapshot Bind(GraphSnapshot graph, PointSetTable table) => Bind(graph, name => table.IndexOf(name) is >= 0 and var index
        ? table.Sets[index] is { Curve: { } curve } ? (Lines.Curves, curve) : (table.Sets[index].CurveSlot is not null ? Lines.WhilePlaying : Lines.Points, null)
        : (Lines.Missing, null));

    /// <summary>All pictures of a graph and of the graphs in it. A layer keeps its own: a picture there makes Point Sets and cannot read one.</summary>
    public static GraphSnapshot Bind(GraphSnapshot graph, Func<string, (Lines Found, ProceduralCurve? Curve)> find) =>
        graph.Nodes.Any(Contains) ? graph with { Nodes = [.. graph.Nodes.Select(node => Bind(node, find))] } : graph;

    /// <summary>One picture, or the same object when nothing in it reads a Point Set.</summary>
    public static GraphNodeSnapshot Bind(GraphNodeSnapshot node, Func<string, (Lines Found, ProceduralCurve? Curve)> find) => !Contains(node) ? node
        : Reads(node) ? Resolved(node, find)
        : node with { ChildGraph = Bind(node.ChildGraph!, find) };

    /// <summary>Whether a node, or one in it, draws the curves of a Point Set.</summary>
    public static bool ReadsPointSets(GraphNodeSnapshot node) => Contains(node);

    /// <summary>The picture with its drawn strips again, for a question that the lines do not matter for.</summary>
    public static GraphNodeSnapshot WithDrawnLines(GraphNodeSnapshot node) => !Contains(node) ? node
        : Reads(node) ? node with { Parameters = [.. node.Parameters!.Where(value => value.Id != PictureLineSource.From)] }
        : node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(WithDrawnLines)] } };

    // An effect placed in this one has Point Sets of its own and is bound with them.
    private static bool Contains(GraphNodeSnapshot node) => !GraphLayers.IsLayer(node.Kind) && !EffectNodeSchema.IsEffect(node) &&
        (Reads(node) || node.ChildGraph is { } child && child.Nodes.Any(Contains));

    private static bool Reads(GraphNodeSnapshot node) => node.Kind.Value == PictureLineSource.Kind && Source(node) is not null;

    private static PictureLineSource? Source(GraphNodeSnapshot node) => ProceduralPixelGraph.ReadOperation(node).LinesFrom;

    private static GraphNodeSnapshot Resolved(GraphNodeSnapshot node, Func<string, (Lines Found, ProceduralCurve? Curve)> find)
    {
        var source = Source(node)!;
        var (set, reads) = (source.PointSet, $"'{node.Name}' cannot draw the Point Set '{source.PointSet}'");
        if (set.Length == 0) throw new InvalidDataException($"'{node.Name}' takes its lines from a Point Set, and none is chosen. Choose one, or set Lines from to Drawn.");
        if (source.Problem is { } problem) throw new InvalidDataException($"'{node.Name}': {problem}");
        var (found, curve) = find(set);
        if (curve is null)
            throw new InvalidDataException(reads + found switch
            {
                Lines.Missing => ": this effect does not have it. Choose another one.",
                Lines.WhilePlaying => ": its curve comes from the game, and the picture is made before the game runs. Use a Procedural Spline.",
                _ => ": it has points and no curves. Use a Text with Points set to Curves, or a Procedural Spline."
            });
        var strips = PictureCurveLines.Strips(curve, source);
        if (strips.Length == 0) throw new InvalidDataException(reads + ": seen from there, its curves have no length. Change Seen from.");
        if (LineStripsParameter.Pieces(strips) is > LineStripsParameter.MaximumPieces and var pieces)
            throw new InvalidDataException(reads + $": its curves are {pieces} pieces of line, and one node can have {LineStripsParameter.MaximumPieces}. " +
                "Divide the text or the curves between two Point Sets, and take the larger distance of two nodes (Max)." + LimitRegistry.Cite("picture-line-pieces"));
        return node with
        {
            Parameters = [.. (node.Parameters ?? []).Where(value => value.Id is not (PictureLineSource.From or PictureLineSource.PointSetId or "strips" or "corners")),
                new NodeParameterSnapshot("strips", LineStripsParameter.Type, LineStripsParameter.ToJson(strips)),
                // A curve is many short pieces. Where it turns more tightly than the line is wide, the sides of sharp ones cross.
                new NodeParameterSnapshot("corners", "string", JsonSerializer.SerializeToElement("round"))]
        };
    }
}
