using System.Diagnostics;
using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Bake;
using LiberaFx.Services.PointSets.Files;

namespace LiberaFx.Tests;

// #658: a chosen number of points spread evenly through the inside of a model, so that metaballs on them make one body without holes.
internal static partial class PointFileTests
{
    // Boxes of an OBJ, each closed by 12 triangles: the lowest corner and the sides. One with "hollow" looks inwards.
    private static byte[] Blocks(double scale, params (double X, double Y, double Z, double Width, double Height, double Depth, bool Hollow)[] boxes)
    {
        var text = new StringBuilder();
        int[][] sides = [[0, 2, 3, 1], [4, 5, 7, 6], [0, 1, 5, 4], [2, 6, 7, 3], [0, 4, 6, 2], [1, 3, 7, 5]];
        for (var box = 0; box < boxes.Length; box++)
        {
            var (x, y, z, width, height, depth, hollow) = boxes[box];
            for (var corner = 0; corner < 8; corner++)
                text.Append(CultureInfo.InvariantCulture, $"v {(x + (corner & 1) * width) * scale:R} {(y + (corner >> 1 & 1) * height) * scale:R} {(z + (corner >> 2) * depth) * scale:R}\n");
            foreach (var side in sides)
                text.Append("f " + string.Join(' ', (hollow ? side.Reverse() : side).Select(corner => corner + 1 + box * 8)) + "\n");
        }
        return Encoding.ASCII.GetBytes(text.ToString());
    }

    private static void Fill()
    {
        // Mirrored, so that right is x of the file and the places are those of the file.
        var settings = new PointFileSettings(2, 3, Mirror: true) { From = PointFilePlaces.Inside, Count = 1000 };
        static float[][] Rows(PointFileResult result) => [.. BakeFile.Read(result.Bytes).Values.Chunk(BakeFile.PointChannels)];
        static double Apart(float[] a, float[] b) => Math.Sqrt(Math.Pow(a[0] - b[0], 2) + Math.Pow(a[1] - b[1], 2) + Math.Pow(a[2] - b[2], 2));
        // How deep a place lies in the cube from 0 to 1.
        static double Deep(double x, double y, double z) => new[] { x, y, z, 1 - x, 1 - y, 1 - z }.Min();
        var cube = Blocks(1, (0, 0, 0, 1, 1, 1, false));

        var result = PointFileImport.Import("cube.obj", cube, settings);
        Require(result is { Points: 1000, Triangles: 0, Lines: 0, Ability: ShapeAbility.Points } && Near(result.Size[1], 1), "As many points as asked for, points only, and the size of the model.");
        var rows = Rows(result);
        // All of them, and the first 300 alone: the order goes from coarse to fine.
        foreach (var some in new[] { rows, rows[..300] })
        {
            var spacing = Math.Cbrt(1d / some.Length);
            var nearest = some.Select((row, at) => some.Where((_, other) => other != at).Min(other => Apart(row, other))).Min() / spacing;
            var depth = some.Min(row => Deep(row[0], row[1], row[2])) / spacing;
            // The rule of the guide (docs/site/draw.md): a Radius of 1.6 spacings. The field of a ball is (1 - d²/r²)³, the surface stands at 0.5.
            var reach = 1.6 * spacing;
            double Field(double x, double y, double z) => some.Sum(row => Math.Pow(Math.Max(0, 1 - (Math.Pow(row[0] - x, 2) + Math.Pow(row[1] - y, 2) + Math.Pow(row[2] - z, 2)) / (reach * reach)), 3));
            var least = double.PositiveInfinity;
            for (var i = 0; i < 20 * 20 * 20; i++)
            {
                var (x, y, z) = ((i % 20 + .5) / 20, (i / 20 % 20 + .5) / 20, (i / 400 + .5) / 20);
                if (Deep(x, y, z) > .5 * spacing) least = Math.Min(least, Field(x, y, z));
            }
            var beyond = 0d;
            for (var i = 0; i < 25; i++) beyond = Math.Max(beyond, Field(1 + .6 * spacing, .2 + .6 * (i % 5) / 4, .2 + .6 * (i / 5) / 4));
            Console.WriteLine($"Point files: {some.Length} points inside a cube: closest {nearest:0.00} and to the skin {depth:0.00} of the spacing; metaballs have {least:0.00} at the emptiest place and {beyond:0.00} outside.");
            Require(nearest > .6 && depth > .25, "No two points stand close together, and none on the skin.");
            Require(least > .5 && beyond < .5, "Metaballs fill the cube without a hole, and their surface lies near its faces.");
        }

        // The place on the skin that is nearest gives the normal. A file without normals has round corners where its sides share them, so here each side has its own four.
        var shared = Encoding.ASCII.GetString(cube).Split('\n', StringSplitOptions.RemoveEmptyEntries);
        var at8 = shared.Where(line => line[0] == 'v').ToArray();
        var six = shared.Where(line => line[0] == 'f').Select(line => line[2..].Split(' ').Select(corner => at8[int.Parse(corner, CultureInfo.InvariantCulture) - 1]).ToArray()).ToArray();
        var apart = string.Join('\n', six.SelectMany(side => side)) + "\n" + string.Concat(six.Select((_, side) => $"f {side * 4 + 1} {side * 4 + 2} {side * 4 + 3} {side * 4 + 4}\n"));
        foreach (var row in Rows(PointFileImport.Import("sides.obj", Encoding.ASCII.GetBytes(apart), settings)))
        {
            double[] room = [row[0], row[1], row[2], 1 - row[0], 1 - row[1], 1 - row[2]];
            var side = Array.IndexOf(room, room.Min());
            if (room.Order().ElementAt(1) - room.Min() < 1e-3) continue;
            Require(Near(row[3 + side % 3], side < 3 ? -1 : 1, 1e-3), $"The normal looks to the nearest side: {string.Join(' ', row[..6])}.");
        }

        // By volume: 8 and 1 parts. The hollow of a model stays empty, and nothing stands between two parts.
        rows = Rows(PointFileImport.Import("two.obj", Blocks(1, (0, 0, 0, 2, 2, 2, false), (5, 0, 0, 1, 1, 1, false)), settings with { Count = 900 }));
        var large = rows.Count(row => row[0] <= 2);
        Require(large is > 740 and < 820 && rows.All(row => row[0] <= 2 || row[0] >= 5), $"By volume: {large} of 900 in eight ninths of the inside, or somewhat fewer, as the points keep away from the faces.");
        rows = Rows(PointFileImport.Import("hollow.obj", Blocks(1, (0, 0, 0, 3, 3, 3, false), (1, 1, 1, 1, 1, 1, true)), settings));
        Require(rows.All(row => row[..3].Any(lane => lane is < 1 or > 2)), "The hollow in a model is not its inside.");
        // A thin plate, and another unit: the same places.
        var plate = Rows(PointFileImport.Import("plate.obj", Blocks(1, (0, 0, 0, 1, .004, 1, false)), settings));
        Require(plate.All(row => row[1] is > 0 and < .004f), "A thin plate is filled too.");
        var small = Rows(PointFileImport.Import("mm.obj", Blocks(1000, (0, 0, 0, 1, .004, 1, false)), settings with { MetresPerUnit = .001 }));
        Require(plate.Zip(small).All(pair => Apart(pair.First, pair.Second) < 1e-5), "The unit of the file changes nothing.");

        // The values are those of the nearest place of the skin.
        var block = Encoding.ASCII.GetString(Blocks(1, (0, 0, 0, 1, 1, 1, false))).Split('\n', StringSplitOptions.RemoveEmptyEntries);
        var vertices = block.Where(line => line[0] == 'v').Select(line => line[2..]).ToArray();
        var faces = block.Where(line => line[0] == 'f').Select(line => "4 " + string.Join(' ', line[2..].Split(' ').Select(corner => int.Parse(corner, CultureInfo.InvariantCulture) - 1))).ToArray();
        var ply = Encoding.ASCII.GetBytes("ply\nformat ascii 1.0\nelement vertex 8\nproperty double x\nproperty double y\nproperty double z\nproperty float height\nelement face 6\nproperty list uchar int vertex_indices\nend_header\n" +
            string.Join('\n', vertices.Select(line => line + " " + line.Split(' ')[1])) + "\n" + string.Join('\n', faces) + "\n");
        var valued = BakeFile.Read(PointFileImport.Import("v.ply", ply, settings with { Count = 200, Values = "height" }).Bytes);
        foreach (var (row, at) in valued.Values.Chunk(BakeFile.PointChannels).Select((row, at) => (row, at)))
        {
            var sides = Math.Min(Math.Min(row[0], 1 - row[0]), Math.Min(row[2], 1 - row[2]));
            var ends = Math.Min(row[1], 1 - row[1]);
            if (Math.Abs(sides - ends) < 1e-3) continue;
            Require(Near(valued.Columns[0].Values[at], sides < ends ? row[1] : row[1] < .5 ? 0 : 1, 1e-3), "A value comes from the nearest place of the skin.");
        }

        // Fixed: the same points for the same file, count and seed. Points that were read before stay valid.
        byte[] Bytes(PointFileSettings with) => PointFileImport.Import("cube.obj", cube, with).Bytes;
        Require(Bytes(settings).AsSpan().SequenceEqual(result.Bytes) && !Bytes(settings with { Seed = 1 }).AsSpan().SequenceEqual(result.Bytes), "The seed decides the points.");
        Require(PointFileImport.SourceHash("A", new PointFileSettings(2, 3) { From = PointFilePlaces.Surface, Count = 7, Seed = 3 }).AsSpan().SequenceEqual(SHA256.HashData("A +y +z 1 False File 100000 surface 7 3"u8)) &&
            PointFileImport.SourceHash("A", new PointFileSettings(2, 3)).AsSpan().SequenceEqual(SHA256.HashData("A +y +z 1 False File 100000"u8)), "The points of older projects belong to their settings as before.");

        var watch = Stopwatch.StartNew();
        _ = Bytes(settings with { Count = PointFileSettings.DefaultCount });
        var first = watch.Elapsed.TotalSeconds;
        Require(PointFileImport.Import("cube.obj", cube, settings with { Count = PointFileFill.MostPoints }).Points == PointFileFill.MostPoints, "The most points.");
        Console.WriteLine($"Point files: 10,000 points inside a cube in {first:0.0} s, {PointFileFill.MostPoints:N0} in {watch.Elapsed.TotalSeconds - first:0.0} s.");
        Require(watch.Elapsed.TotalSeconds < 60, $"Filling took {watch.Elapsed.TotalSeconds:0} s.");

        Expect(() => PointFileImport.Import("c.ply", Cloud(5, i => (i, 0, 0)), settings), "no faces");
        Expect(() => PointFileImport.Import("t.ply", Tiles((0, 0, 2, 3)), settings), "must be closed");
        Expect(() => Bytes(settings with { Count = PointFileFill.MostPoints + 1 }), "at most 100000");
    }
}
