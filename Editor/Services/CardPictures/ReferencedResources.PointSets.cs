using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets;

namespace LiberaFx.Services.CardPictures;

public static partial class ReferencedResources
{
    /// <summary>
    /// The cards of <paramref name="level"/>, a graph of <paramref name="document"/>, with what each shows: a Procedural
    /// Texture, Material or Model its own result; other cards the results wired to them and the Point Sets they name.
    /// </summary>
    public static IReadOnlyDictionary<Guid, IReadOnlyList<ReferencedResource>> Of(GraphSnapshot document, GraphSnapshot level) => OfLevel(level, new PointSets(document).Find);

    /// <summary>The Point Set <paramref name="name"/> of a document, for a card that keeps the name elsewhere than in its parameters.</summary>
    public static ReferencedResource PointSet(GraphSnapshot document, string name) => new PointSets(document).Find(name);

    /// <summary>The points that a Point Set Output of an Attribute Graph gives.</summary>
    public static ReferencedResource Output(GraphSnapshot attributeGraph, GraphNodeSnapshot output)
    {
        var name = PointSetTable.OutputName(output);
        return PointSets.In(ShapeCards.Expand(WithoutReroutes(attributeGraph)), name, name) ?? new(ReferencedKind.Unfinished, name);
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
