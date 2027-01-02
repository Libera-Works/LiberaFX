using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

/// <summary>#358 Point Grid: where its points stand, in which order, what each one knows, what it refuses, the notice about
/// Capacity, and that the samples that made a grid by arithmetic still have the same one.</summary>
internal static class PointGridTests
{
    private const string Kind = "PointSetGrid";

    public static void Run()
    {
        var card = BakedPointSources.Find(Kind) ?? throw new InvalidOperationException("There is no Point Grid: a grid needs divide, floor and modulo.");
        Floor(card);
        Wall(card);
        Alone(card);
        Refused(card);
        Capacity();
        Samples(card);
        Console.WriteLine("Point Grid: places, order, Column, Row and Layer, normals and UV on a floor and a wall, one point, refusals, the notice about Capacity, and the grids of three samples passed.");
    }

    private static GraphNodeSnapshot Node(params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.Find(new(Kind)) ?? throw new InvalidOperationException("The node file of Point Grid is missing.");
        return new(Guid.NewGuid(), definition.Kind, "Grid", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [.. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value)))]);
    }

    private static BakeFile.Data Points(IBakedPointSource card, GraphNodeSnapshot node) => BakeFile.Read(card.Points(node, "Seats").Bytes);
    private static float[] At(BakeFile.Data file, int point) => file.Values.AsSpan(point * BakeFile.PointChannels, BakeFile.PointChannels).ToArray();
    private static float Number(BakeFile.Data file, string name, int point) => file.Columns.Single(column => column.Name == name).Values[point];

    private static void Floor(IBakedPointSource card)
    {
        var file = Points(card, Node(("columns", "int", 4), ("rows", "int", 3), ("layers", "int", 2), ("spacing", "float", .5)));
        Require(file.Values.Length == 24 * BakeFile.PointChannels && file.Indices.Length == 0, "4 columns, 3 rows and 2 layers are 24 points without faces.");
        for (var i = 0; i < 24; i++)
        {
            var (column, row, layer) = (i % 4, i / 4 % 3, i / 12);
            var p = At(file, i);
            Require(Near(p[0], (column - 1.5) * .5) && Near(p[1], (layer - .5) * .5) && Near(p[2], (row - 1) * .5), $"Point {i} of a floor stands at column {column}, row {row}, layer {layer} ({p[0]}, {p[1]}, {p[2]}).");
            Require(Number(file, "Column", i) == column && Number(file, "Row", i) == row && Number(file, "Layer", i) == layer, $"Point {i} knows its column, row and layer.");
            Require(p[3] == 0 && p[4] == 1 && p[5] == 0 && p[6..10].All(value => value == 1), "On a floor the normal leads up, and the colour is white.");
            Require(Near(p[10], column / 3d) && Near(p[11], row / 2d), "UV0 goes from 0 to 1 along a row and over the rows.");
        }
        Require(Near(file.Header.BoxMin[0], -.75) && Near(file.Header.BoxMin[2], -.5) && Near(file.Header.BoxSize[1], .5), "The box holds the grid.");
    }

    private static void Wall(IBakedPointSource card)
    {
        var file = Points(card, Node(("columns", "int", 2), ("rows", "int", 3), ("layers", "int", 2), ("spacing", "float", 1d), ("stands", "string", "wall")));
        var (first, last) = (At(file, 0), At(file, 11));
        Require(first[..6].SequenceEqual([-.5f, 1, -.5f, 0, 0, -1]), "On a wall the first point is at the top left, next to the reader, and looks at them.");
        Require(last[..3].SequenceEqual([.5f, -1, .5f]) && Near(file.Header.BoxMin[1], -1) && Near(file.Header.BoxSize[1], 2), "The rows of a wall go down and the layers away.");
    }

    private static void Alone(IBakedPointSource card)
    {
        var file = Points(card, Node(("columns", "int", 1), ("rows", "int", 1)));
        Require(file.Values.Length == BakeFile.PointChannels && At(file, 0)[..3].All(value => value == 0) && At(file, 0)[10] == 0, "One point stands at the origin.");
        Require(Points(card, Node()).Values.Length == 100 * BakeFile.PointChannels, "A new card has 10 by 10 points.");
    }

    private static void Refused(IBakedPointSource card)
    {
        foreach (var (parameter, type, value, says) in new (string, string, object, string)[]
        {
            ("columns", "int", 0, "Columns"), ("rows", "float", 2.5, "Rows"), ("layers", "int", -1, "Layers"), ("spacing", "float", 0d, "Spacing"),
            ("stands", "string", "roof", "roof"), ("layers", "int", 656, "65600 points"), ("columns", "int", 65536, "655360 points")
        })
        {
            var message = "";
            try { _ = card.Points(Node((parameter, type, value)), "Seats").Bytes; }
            catch (InvalidDataException problem) { message = problem.Message; }
            Require(message.Contains("'Seats'") && message.Contains(says), $"{parameter} = {value} is refused by name: '{message}'.");
        }
    }

    // #504 knew only the points of a Text.
    private static void Capacity()
    {
        var graph = BundledSamples.Open("CpuTextBurst");
        foreach (var (columns, expected) in new[] { (64, 0), (65, 1) })
        {
            var grid = Node(("columns", "int", columns), ("rows", "int", 64));
            var changed = graph with
            {
                Nodes = [.. graph.Nodes.Select(node => node.Kind.Value != GraphLayers.AttributeLayerKind ? node : node with
                {
                    ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes.Select(item => TextPointSource.IsText(item) ? grid with { Id = item.Id } : item)] }
                })]
            };
            var found = TextCapacityHints.Of(changed).ToArray();
            Require(found.Length == expected && found.All(item => item is { PointCount: 65 * 64, Capacity: 4096 }), $"{columns} by 64 points and 4096 particles: {expected} notice, not {found.Length}.");
        }
    }

    // What the samples calculated from the particle's number before they had the card.
    private static void Samples(IBakedPointSource card)
    {
        foreach (var (sample, count, place) in new (string, int, Func<int, (double X, double Y, double Z)>)[]
        {
            ("CpuConstraintCloth", 140, i => (i % 14 * .12 - .78, .54 - i / 14 * .12, 0)),
            ("CpuConstraintClothOnBall", 784, i => (i % 28 * .0625 - .84375, 0, i / 28 * .0625 - .84375)),
            ("GpuDecalLights", 40, i => ((i % 8 - 3.5) * 1.05, 0, (i / 8 - 2) * 1.05))
        })
        {
            var layer = BundledSamples.Open(sample).Nodes.SingleOrDefault(node => node.Kind.Value == GraphLayers.AttributeLayerKind);
            var node = layer?.ChildGraph!.Nodes.SingleOrDefault(item => item.Kind.Value == Kind) ?? throw new InvalidOperationException($"{sample} makes its grid without a Point Grid.");
            var file = Points(card, node);
            Require(file.Values.Length == count * BakeFile.PointChannels, $"{sample} has {count} places.");
            for (var i = 0; i < count; i++)
            {
                var (p, (x, y, z)) = (At(file, i), place(i));
                Require(Near(p[0], x) && Near(p[1], y) && Near(p[2], z), $"{sample}: particle {i + 1} starts where it did ({p[0]}, {p[1]}, {p[2]}; was {x}, {y}, {z}).");
            }
        }
    }

    private static bool Near(double value, double expected) => Math.Abs(value - expected) < 1e-6;
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
