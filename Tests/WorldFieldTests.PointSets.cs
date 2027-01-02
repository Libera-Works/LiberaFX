using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

internal static partial class WorldFieldTests
{
    private const int BoxModel = 15, SheetModel = 14; // LiberaProceduralShape

    /// <summary>#513 (docs/design/shape-fields.md): a Point Set is a shape of an SDF Field.</summary>
    private static void PointSetShapes()
    {
        var native = PreviewNativeLibrary.ResolveLibraryPath();
        double[] places = [0, 0, 0, .9, 0, 0, 0, .7, 0, .2, .1, -.1, 0, 0, -2, .8, .5, 0];
        void Near(double[] samples, Func<double, double, double, double> wanted, double within, string what, double[]? at = null)
        {
            at ??= places;
            for (var i = 0; i < at.Length / 3; ++i)
            {
                var expected = wanted(at[i * 3], at[i * 3 + 1], at[i * 3 + 2]);
                Require(Math.Abs(samples[i * 8 + 4] - expected) <= within, $"{what}: the distance at ({at[i * 3]}, {at[i * 3 + 1]}, {at[i * 3 + 2]}) is {samples[i * 8 + 4]}, not {expected}.");
            }
        }

        // A crate of 1 x 0.5 x 0.5 m, made by a Procedural Model.
        var crate = Model(BoxModel, [1, .5f, .5f]);
        var graph = ShapeReader([("Crate", crate)], [PointSetShape("Crate")]);
        var cell = GridOf(graph).Header.BoxSize[0] / GridOf(graph).Header.Dims[0];
        Near(FieldSampler.Sample(graph, "Body", 0, places, native), (x, y, z) => Box(x, y, z, .5, .25, .25), cell, "A box model");
        Require(GridOf(graph).Header.CellsPerFrame is > 16384 and <= SdfBaker.ChosenCells, $"The cells are chosen for the shape: {string.Join(" x ", GridOf(graph).Header.Dims)}.");
        var made = PointSetDistances.Made;
        Require(SpawnableGroupPackage.Compile(graph).CpuPrograms.SequenceEqual(SpawnableGroupPackage.Compile(graph).CpuPrograms) && PointSetDistances.Made == made,
            "The same shape gives the same bytes, and it is made once.");

        // Centre and Rotation place the grid: a quarter turn about Z, 1 m up.
        var turned = ShapeReader([("Crate", crate)], [PointSetShape("Crate", ("center", new[] { 0d, 1, 0 }), ("rotation", new[] { 0d, 0, 90 }))]);
        Near(FieldSampler.Sample(turned, "Body", 0, places, native), (x, y, z) => Box(x, y - 1, z, .25, .5, .25), cell, "A box model moved and turned");
        Require(PointSetDistances.Made == made, "To move a shape makes nothing again.");

        // With a ball in union.
        var ball = SdfShape(("primitive", 0d), ("center", new[] { 0d, 0, -2 }), ("size", new[] { .5, 0, 0 }));
        Near(FieldSampler.Sample(ShapeReader([("Crate", crate)], [PointSetShape("Crate"), ball]), "Body", 0, places, native),
            (x, y, z) => Math.Min(Box(x, y, z, .5, .25, .25), Math.Sqrt(x * x + y * y + (z + 2) * (z + 2)) - .5), cell, "A box model and a ball");

        // Two shapes of two sets: each has its own grid.
        var two = ShapeReader([("Crate", crate), ("Cube", Model(BoxModel, [.4f, .4f, .4f]))], [PointSetShape("Crate"), PointSetShape("Cube", ("center", new[] { 0d, 0, -2 }))]);
        Near(FieldSampler.Sample(two, "Body", 0, places, native), (x, y, z) => Math.Min(Box(x, y, z, .5, .25, .25), Box(x, y, z + 2, .2, .2, .2)), cell, "Two models");

        // A sheet and a line have no inside: Thickness.
        var sheet = ShapeReader([("Sheet", Model(SheetModel, [1, 1, 1]))], [PointSetShape("Sheet", ("thickness", .2))]);
        var sheetCell = GridOf(sheet).Header.BoxSize[0] / GridOf(sheet).Header.Dims[0];
        var inSheet = FieldSampler.Sample(sheet, "Body", 0, [0, 0, 0], native)[4];
        Require(Math.Abs(inSheet + .1) <= sheetCell, $"A sheet is as thick as it says: {inSheet} in its middle, not -0.1.");
        var line = ShapeReader([("Line", Line(closed: false))], [PointSetShape("Line", ("thickness", .2))]);
        var lineCell = GridOf(line).Header.BoxSize[0] / GridOf(line).Header.Dims[0];
        Near(FieldSampler.Sample(line, "Body", 0, places, native), (x, y, z) => Math.Sqrt(Math.Pow(Math.Max(Math.Abs(x) - 1, 0), 2) + y * y + z * z) - .1, lineCell, "A curve");

        // What is refused, and with which words.
        Expect(() => ShapeReader([("Crate", crate)], [PointSetShape("Box")]).Compiled(), "names the Point Set 'Box', which is not in the Attribute Graph");
        Expect(() => ShapeReader([("Crate", crate)], [PointSetShape("")]).Compiled(), "choose the Point Set");
        Expect(() => ShapeReader([("Crate", crate)], [PointSetShape("Crate", ("cells", 4d))]).Compiled(), "Cells must be 8 to 252, or 0");
        Expect(() => ShapeReader([("Crate", Model(BoxModel, [1, 1, 1]))], [.. Enumerable.Range(0, 3).Select(_ => PointSetShape("Crate", ("cells", 48d)))]).Compiled(), "262144 is the most");
        Expect(() => ShapeReader([("Hits", AttributeCard(PointSetTable.ExternalPointsKind, ("slot", "string", "Hits")))], [PointSetShape("Hits")]).Compiled(), "gets its points from the game");
        Expect(() => ShapeReader([("Crate", AttributeCard(PointSetTable.EngineMeshKind, ("mesh", "string", "Rock")))], [PointSetShape("Crate")]).Compiled(), "is a model of the engine");
        var bent = ProceduralGraph.WithRecipe(AttributeCard("ProceduralModel"), new ProceduralRecipe
        {
            Modifiers = [new() { Kind = 3, Flags = 1 | 16, Axis = 1, Values = [1, 0, -.15f, .5f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] }]
        }, ownStages: false);
        Expect(() => ShapeReader([("Wave", bent)], [PointSetShape("Wave")]).Compiled(), "changes its shape while playing");
        SurfacesWithoutCore();
    }

    /// <summary>The distances of shapes that are written here.</summary>
    internal static void SurfacesWithoutCore()
    {
        static (List<(double, double, double)> V, List<(int, int, int)> T) Body(double x, double half, bool inwards = false)
        {
            var v = new List<(double, double, double)>();
            for (var corner = 0; corner < 8; corner++) v.Add((x + ((corner & 1) * 2 - 1) * half, ((corner >> 1 & 1) * 2 - 1) * half, ((corner >> 2 & 1) * 2 - 1) * half));
            int[] quads = [0, 2, 3, 1, 4, 5, 7, 6, 0, 1, 5, 4, 2, 6, 7, 3, 0, 4, 6, 2, 1, 3, 7, 5];
            var t = new List<(int, int, int)>();
            foreach (var q in quads.Chunk(4)) t.AddRange(inwards ? [(q[0], q[2], q[1]), (q[0], q[3], q[2])] : new[] { (q[0], q[1], q[2]), (q[0], q[2], q[3]) });
            return (v, t);
        }
        static SdfBaker.Mesh Together(params (List<(double, double, double)> V, List<(int, int, int)> T)[] bodies)
        {
            var v = new List<(double, double, double)>();
            var t = new List<(int, int, int)>();
            foreach (var body in bodies)
            {
                t.AddRange(body.T.Select(corner => (corner.Item1 + v.Count, corner.Item2 + v.Count, corner.Item3 + v.Count)));
                v.AddRange(body.V);
            }
            return new(v, t);
        }
        var apart = new MeshDistance(Together(Body(0, .5), Body(.6, .5)));
        Require(apart.Closed && apart.Signed(.3, 0, 0) < 0 && apart.Signed(-.3, 0, 0) < 0 && apart.Signed(1.5, 0, 0) > 0, "Where two bodies overlap is inside.");
        var hollow = new MeshDistance(Together(Body(0, .5), Body(0, .25, inwards: true)));
        Require(hollow.Closed && hollow.Signed(0, 0, 0) > 0 && hollow.Signed(.4, 0, 0) < 0, "A body with a hollow is empty in its middle.");
        var open = new MeshDistance(new([(0, 0, 0), (1, 0, 0), (0, 1, 0)], [(0, 1, 2)]));
        Require(!open.Closed, "A triangle alone closes nothing.");
        // 3 x 0.6 x 0.15 m, as a word: the long side gets more cells than a cube's.
        var word = Body(0, .5);
        var longGrid = BakeFile.Read(SdfBaker.BakeSurface(new([.. word.V.Select(v => (v.Item1 * 3, v.Item2 * .6, v.Item3 * .15))], word.T), 0, .05, new byte[32])).Header;
        Require(longGrid.Dims[0] > 64 && longGrid.CellsPerFrame <= SdfBaker.ChosenCells && Math.Abs(longGrid.BoxSize[0] / longGrid.Dims[0] - longGrid.BoxSize[2] / longGrid.Dims[2]) < 1e-9,
            $"A long shape has cubic cells along its length: {string.Join(" x ", longGrid.Dims)}.");
        var asked = BakeFile.Read(SdfBaker.BakeSurface(Together(word), 40, .05, new byte[32])).Header;
        Require(asked.Dims.All(axis => axis == 40 + 2 * SdfBaker.MarginCells), $"Cells is their number along the longest side: {string.Join(" x ", asked.Dims)}.");
        // However thin, something of a sheet, a line and a point is hit.
        foreach (var (name, mesh) in new[]
                 {
                     ("sheet", new SdfBaker.Mesh([(0, 0, 0), (1, .3, .1), (0, 1, .2)], [(0, 1, 2)])),
                     ("line", new SdfBaker.Mesh([(0, 0, 0), (1, .3, .1)], [(0, 1, 1)])),
                     ("point", new SdfBaker.Mesh([(2, 1, 0)], [(0, 0, 0)]))
                 })
            Require(BakeFile.Read(SdfBaker.BakeSurface(mesh, 0, 0, new byte[32])).Values.Any(value => value < 0), $"A {name} without a thickness has nothing to hit.");
    }

    private static double Box(double x, double y, double z, double halfX, double halfY, double halfZ)
    {
        double qx = Math.Abs(x) - halfX, qy = Math.Abs(y) - halfY, qz = Math.Abs(z) - halfZ;
        double ox = Math.Max(qx, 0), oy = Math.Max(qy, 0), oz = Math.Max(qz, 0);
        return Math.Sqrt(ox * ox + oy * oy + oz * oz) + Math.Min(Math.Max(qx, Math.Max(qy, qz)), 0);
    }

    private static SpawnableGroupPackage Compiled(this GraphSnapshot graph) => SpawnableGroupPackage.Compile(graph);

    private static BakeFile.Data GridOf(GraphSnapshot graph) => BakeFile.Read(PointSetDistances.Resolve(WorldFieldTable.Extract(graph), PointSetTable.Extract(graph), graph)
        .Fields.Single(field => field.Name == "Body").Sdf!.Shapes.First(shape => shape.Grid is not null).Grid!);

    private static GraphNodeSnapshot PointSetShape(string set, params (string Id, object Value)[] values)
    {
        var shape = SdfShape([("primitive", 5d), .. values]);
        return shape with { Parameters = [.. shape.Parameters!, Parameter("pointSet", "string", set)] };
    }

    private static GraphNodeSnapshot AttributeCard(string kind, params (string Id, string Type, object Value)[] values)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind)) ?? throw new InvalidOperationException($"No node '{kind}'.");
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [.. values.Select(value => new NodeParameterSnapshot(value.Id, value.Type, JsonSerializer.SerializeToElement(value.Value)))]);
    }

    private static GraphNodeSnapshot Model(int shape, float[] size) =>
        ProceduralGraph.WithRecipe(AttributeCard("ProceduralModel"), new ProceduralRecipe { Shape = shape, Size = size, SegmentsU = 1, SegmentsV = 1 }, ownStages: false);

    // From -1 to 1 along X.
    private static GraphNodeSnapshot Line(bool closed) => AttributeCard(PointSetTable.ProceduralSplineKind, ("closed", "bool", closed),
        ("knots", "string", "[{\"position\":[-1,0,0]},{\"position\":[1,0,0]}]"));

    // The SDF Field "Body" of a chain of shapes, a particle that reads it, and the Point Sets.
    private static GraphSnapshot ShapeReader((string Name, GraphNodeSnapshot Source)[] sets, GraphNodeSnapshot[] shapes) =>
        WithPointSets(Reader("Leaf", ShapeField(shapes), "Body", [("direction", "x"), ("direction", "y"), ("distance", null), ("inside", null)]), sets);

    private static GraphSnapshot ShapeField(GraphNodeSnapshot[] shapes)
    {
        var body = Kind(WorldFieldTable.SdfKind, "Body", ("radius", 5d), ("strength", 1d));
        return Fields([.. shapes, body], [.. shapes.Zip(shapes.Skip(1), (one, next) => new GraphConnectionSnapshot(one.Id, next.Id, "previous", "shape")),
            new GraphConnectionSnapshot(shapes[^1].Id, body.Id, "shapes", "shape")]);
    }

    private static GraphSnapshot WithPointSets(GraphSnapshot graph, (string Name, GraphNodeSnapshot Source)[] sets)
    {
        var outputs = sets.Select(set => AttributeCard(PointSetTable.OutputKind, ("name", "string", set.Name))).ToArray();
        var root = GraphLayers.Ensure(graph, GraphLayer.Attribute, out var layer);
        var child = new GraphSnapshot([.. sets.Select(set => set.Source), .. outputs],
            [.. sets.Zip(outputs, (set, output) => new GraphConnectionSnapshot(set.Source.Id, output.Id, "model", GraphNodeDefinition.Find(set.Source.Kind)!.OutputPorts?.FirstOrDefault()?.Id))]);
        return root with { Nodes = [.. root.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = child } : node)] };
    }
}
