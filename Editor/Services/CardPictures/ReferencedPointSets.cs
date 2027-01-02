using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets;
using static LiberaFx.Services.CardPictures.ReferencedResources;

namespace LiberaFx.Services.CardPictures;

/// <summary>#363: finds the Point Sets of a document for the cards, which only the editor does. Callers write <c>ReferencedResources.Of(...)</c>, as for the rest of it.</summary>
public static class ReferencedPointSets
{
    extension(ReferencedResources)
    {
        /// <summary>
        /// The cards of <paramref name="level"/>, a graph of <paramref name="document"/>, with what each shows: a Procedural
        /// Texture, Material or Model its own result; other cards the results wired to them and the Point Sets they name.
        /// </summary>
        public static IReadOnlyDictionary<Guid, IReadOnlyList<ReferencedResource>> Of(GraphSnapshot document, GraphSnapshot level) =>
            OfLevel(level, new PointSets(document).Find).ToDictionary(card => card.Key, card => (IReadOnlyList<ReferencedResource>)[.. card.Value.Select(shown =>
                shown.Kind == ReferencedKind.Procedural && new[] { shown.Source }.Concat(shown.Textures ?? []).OfType<GraphNodeSnapshot>().Any(PictureLineBinding.ReadsPointSets)
                    ? shown with { LinesOf = document } : shown)]);

        /// <summary>#467: a picture with the lines that it takes from the Point Sets of a document. It throws, with a sentence, where the export does.</summary>
        internal static Func<GraphNodeSnapshot, GraphNodeSnapshot> PictureLines(GraphSnapshot? document)
        {
            if (document is null) return picture => picture;
            var sets = new Lazy<PointSets>(() => new PointSets(document));
            return picture => PictureLineBinding.Bind(picture, name => Curves(sets.Value.Find(name)));
        }

        /// <summary>The Point Set <paramref name="name"/> of a document, for a card that keeps the name elsewhere than in its parameters.</summary>
        public static ReferencedResource PointSet(GraphSnapshot document, string name) => new PointSets(document).Find(name);

        /// <summary>The points that a Point Set Output of an Attribute Graph gives.</summary>
        public static ReferencedResource Output(GraphSnapshot attributeGraph, GraphNodeSnapshot output)
        {
            var name = PointSetTable.OutputName(output);
            return PointSets.In(ShapeCards.Expand(WithoutReroutes(attributeGraph)), name, name) ?? new(ReferencedKind.Unfinished, name);
        }
    }

    /// <summary>#651: the lines of Point Sets of a document; null for one that has none or whose lines only the game knows.</summary>
    internal static ProceduralCurve?[] CurvesOf(GraphSnapshot document, IReadOnlyList<string> names)
    {
        var sets = new PointSets(document);
        return [.. names.Select(name => Curves(sets.Find(name)).Curve)];
    }

    private static (PictureLineBinding.Lines Found, ProceduralCurve? Curve) Curves(ReferencedResource set)
    {
        if (set.Kind == ReferencedKind.NotFound) return (PictureLineBinding.Lines.Missing, null);
        if (set is not { Kind: ReferencedKind.Points, Source: { } source })
            return (set.Source?.Kind.Value == PointSetTable.EngineSplineKind ? PictureLineBinding.Lines.WhilePlaying : PictureLineBinding.Lines.Points, null);
        var curve = source.Kind.Value == PointSetTable.ProceduralSplineKind ? ProceduralSplineKnots.Read(source, set.Name)
            : BakedPointSources.Find(source.Kind.Value)?.Curve(source, set.Name);
        return (curve is null ? PictureLineBinding.Lines.Points : PictureLineBinding.Lines.Curves, curve);
    }

    // The Attribute Graph is read once for all cards, and only when a card names a Point Set.
    private sealed class PointSets(GraphSnapshot document)
    {
        private readonly Dictionary<string, ReferencedResource> _found = new(StringComparer.Ordinal);
        private GraphSnapshot? _graph;

        public ReferencedResource Find(string name)
        {
            name = name.Trim();
            if (_found.TryGetValue(name, out var known)) return known;
            _graph ??= GraphLayers.Find(document, GraphLayer.Attribute)?.ChildGraph is { } graph ? ShapeCards.Expand(WithoutReroutes(graph)) : new([], []);
            return _found[name] = In(_graph, name, name) ?? new(OfAnEngineSpline(name) ? ReferencedKind.WhilePlaying : ReferencedKind.NotFound, name);
        }

        // The second and later splines of an Engine Spline have names of their own.
        private bool OfAnEngineSpline(string name)
        {
            try { return name.Contains('#') && PointSetTable.Names(document).Contains(name, StringComparer.Ordinal); }
            catch (InvalidDataException) { return false; }
        }

        // A card that reads a Point Set library carries a copy of its graph.
        private static ReferencedResource? OfLibrary(GraphNodeSnapshot card, string name)
        {
            try
            {
                return PointSetLibrary.EmbeddedGraph(card) is { } library && PointSetLibrary.ReadLink(card) is { } link
                    ? In(ShapeCards.Expand(WithoutReroutes(library)), link.Output, name) : null;
            }
            catch (Exception error) when (error is InvalidDataException or JsonException) { return null; } // the export says what is wrong
        }

        public static ReferencedResource? In(GraphSnapshot graph, string output, string name)
        {
            if (graph.Nodes.FirstOrDefault(node => node.Kind.Value == PointSetTable.OutputKind && PointSetTable.OutputName(node) == output) is not { } card) return null;
            GraphNodeSnapshot? source;
            try { source = PointSetTable.Source(graph, card.Id)?.Source; }
            catch (InvalidDataException) { source = null; } // the export says what is missing
            if (source is null) return new(ReferencedKind.Unfinished, name);
            if (PointSetLibrary.IsLibrary(source)) return OfLibrary(source, name) ?? new(ReferencedKind.Unfinished, name);
            return new(ShapeCards.IsModel(source) || source.Kind.Value == PointSetTable.ProceduralSplineKind ||
                    BakedPointSources.Find(source.Kind.Value) is not null ? ReferencedKind.Points
                : source.Kind.Value == PointSetTable.EngineMeshKind ? ReferencedKind.Engine : ReferencedKind.WhilePlaying, name, source) { Chain = WeightedPoints.ChainOf(graph, card) };
        }
    }
}
