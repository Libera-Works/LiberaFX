using System.Diagnostics;
using System.Globalization;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Native;
using LiberaFx.Services.PointSets.Files;

namespace LiberaFx.Tests;

// #115 stage 4: a chosen number of points spread evenly over the faces of a file.
internal static partial class PointFileTests
{
    // Flat pieces on the ground, each cut into steps x steps squares of two triangles: x, z of the corner, the side, the steps. The values of a point say where it is.
    private static byte[] Tiles(params (double X, double Z, double Side, int Steps)[] pieces)
    {
        var (points, faces, count) = (new StringBuilder(), new StringBuilder(), 0);
        var triangles = 0;
        foreach (var (left, back, side, steps) in pieces)
        {
            for (var i = 0; i <= steps; i++)
                for (var j = 0; j <= steps; j++)
                    points.Append(CultureInfo.InvariantCulture, $"{left + side * i / steps} 0 {back + side * j / steps} {i / (double)steps} {j / (double)steps} {left + side * i / steps} 0 0 0 1\n");
            for (var i = 0; i < steps; i++)
                for (var j = 0; j < steps; j++, triangles += 2)
                {
                    var a = count + i * (steps + 1) + j;
                    faces.Append(CultureInfo.InvariantCulture, $"3 {a} {a + 1} {a + steps + 2}\n3 {a} {a + steps + 2} {a + steps + 1}\n");
                }
            count += (steps + 1) * (steps + 1);
        }
        return Encoding.ASCII.GetBytes($"ply\nformat ascii 1.0\nelement vertex {count}\nproperty double x\nproperty double y\nproperty double z\nproperty float u\nproperty float v\n" +
            $"property float across\nproperty float q_x\nproperty float q_y\nproperty float q_z\nproperty float q_w\nelement face {triangles}\nproperty list uchar int vertex_indices\nend_header\n{points}{faces}");
    }

    private static void Spread()
    {
        // The axes of the effect, only mirrored: right is -x of the file.
        var settings = new PointFileSettings(2, 3) { From = PointFilePlaces.Surface, Count = 1000 };
        PointFileResult Read(byte[] file, PointFileSettings with) => PointFileImport.Import("t.ply", file, with);
        float[][] Rows(PointFileResult result) => [.. BakeFile.Read(result.Bytes).Values.Chunk(BakeFile.PointChannels)];

        // 4 square metres and 1 square metre: 800 and 200 points. How finely a piece is cut does not matter.
        foreach (var (coarse, fine) in new[] { (1, 1), (1, 40), (40, 1) })
        {
            var result = Read(Tiles((0, 0, 2, coarse), (10, 0, 1, fine)), settings);
            Require(result is { Points: 1000, InFile: 1000, Triangles: 0, Lines: 0, Ability: ShapeAbility.Points }, "As many points as asked for, and points only.");
            var rows = Rows(result);
            var big = rows.Where(row => row[0] > -5).ToArray();
            Require(big.Length is >= 799 and <= 801, $"By area: {big.Length} of 1000 on four fifths of the surface.");
            Require(rows.All(row => row[1] == 0 && row[0] is <= 0 and >= -11 && row[2] is >= 0 and <= 2), "Every point lies on a face.");
            // 64 fields of a quarter metre with 12.5 points each.
            var fields = big.GroupBy(row => ((int)Math.Min(-row[0] * 4, 7), (int)Math.Min(row[2] * 4, 7))).Select(group => group.Count()).ToArray();
            var spacing = Math.Sqrt(4.0 / big.Length);
            var nearest = big.Select((row, at) => big.Where((_, other) => other != at).Min(other => Math.Sqrt(Math.Pow(row[0] - other[0], 2) + Math.Pow(row[2] - other[2], 2)))).ToArray();
            Console.WriteLine($"Point files: spread over {coarse} and {fine} steps: {fields.Min()} to {fields.Max()} points in a field, nearest {nearest.Average() / spacing:0.00} of the spacing, closest {nearest.Min() / spacing:0.00}.");
            Require(fields.Length == 64 && fields.Min() >= 6 && fields.Max() <= 20 && nearest.Average() > spacing * .6, "The points are spread evenly: by chance alone the nearest is half a spacing away.");
        }

        // A point has what the corners of its face have, by its place between them.
        var file = Tiles((0, 0, 2, 3));
        var with = settings with { Values = "across\nRotation=q" };
        var baked = BakeFile.Read(Read(file, with).Bytes);
        var up = Rows(Read(file, settings with { From = PointFilePlaces.Vertices }))[0][4];
        Require(Math.Abs(up) == 1, "The plate is flat.");
        foreach (var (row, at) in baked.Values.Chunk(BakeFile.PointChannels).Select((row, at) => (row, at)))
            Require(Near(row[4], up) && Near(row[10], -row[0] / 2) && Near(row[11], 1 - row[2] / 2) && Near(baked.Columns[0].Values[at], -row[0], 1e-3), "Normal, UV and values follow the place.");
        Require(baked.Columns[1].Values.Chunk(4).All(turn => Near(turn[3], 1) && turn[..3].All(lane => lane == 0)), "A rotation is one of the file's.");

        // The chance is the one of LIBERA FX: the seed, the point and the number of the question (#395).
        var triangle = Encoding.ASCII.GetBytes("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
        var one = Rows(PointFileImport.Import("one.obj", triangle, new PointFileSettings(2, 3) { From = PointFilePlaces.Surface, Count = 1, Seed = 7 }))[0];
        var (side, along) = (Math.Sqrt(CoreRandom.Unit(7, 0, 1)), CoreRandom.Unit(7, 0, 2));
        Require(Near(Math.Abs(one[0]), side * (1 - along)) && Near(Math.Abs(one[1]), side * along), $"The shared random rule places the point: {string.Join(' ', one[..3])}, not {side * (1 - along)} {side * along}.");

        // Fixed: the same points for the same file, count and seed, others for another seed.
        Require(Read(file, with).Bytes.AsSpan().SequenceEqual(Read(file, with).Bytes) && !Read(file, with).Bytes.AsSpan().SequenceEqual(Read(file, with with { Seed = 1 }).Bytes), "The seed decides the points.");
        Require(PointFileImport.SourceHash("A", with).AsSpan().SequenceEqual(PointFileImport.SourceHash("A", with with { Seed = 1 })) == false &&
            PointFileImport.SourceHash("A", with with { From = PointFilePlaces.Vertices }).AsSpan().SequenceEqual(PointFileImport.SourceHash("A", with with { From = PointFilePlaces.Vertices, Seed = 1, Count = 5 })), "Count and seed belong to the points only when they are spread.");
        // The zero is the one of the model, whatever points it has.
        foreach (var few in new[] { settings with { Count = 1 }, settings with { Count = 3, Seed = 9 }, settings with { From = PointFilePlaces.Vertices } })
        {
            var result = Read(file, few with { Origin = PointFileOrigin.Middle });
            Require(Near(result.Size[0], 2) && Near(result.Size[2], 2) && Rows(result).All(row => Math.Abs(row[0]) <= 1.0001 && Math.Abs(row[2]) <= 1.0001), "Another count does not move the model.");
        }

        // The figure: no point off its boxes, normals of the sides.
        foreach (var row in Rows(PointFileImport.Import("f.obj", Encoding.UTF8.GetBytes(FigureObj([-1, 2, 3], 1, false)), settings with { Count = 5000 })))
            Require(Figure.Any(box => Enumerable.Range(0, 3).Any(axis => (Near(row[axis], box.Low[axis]) && Near(row[3 + axis], -1) || Near(row[axis], box.High[axis]) && Near(row[3 + axis], 1)) &&
                Enumerable.Range(0, 3).All(lane => row[lane] >= box.Low[lane] - 1e-4 && row[lane] <= box.High[lane] + 1e-4))), "A point lies on a side of the figure and looks away from it.");

        // Faces on top of each other, and many points: the time stays short.
        var stacked = new StringBuilder("v 0 0 0\nv 1 0 0\nv 0 1 0\n");
        for (var i = 0; i < 20_000; i++) stacked.Append("f 1 2 3\n");
        var watch = Stopwatch.StartNew();
        Require(PointFileImport.Import("s.obj", Encoding.ASCII.GetBytes(stacked.ToString()), settings with { Count = 200_000 }).Points == 200_000, "Stacked faces are read.");
        var first = watch.Elapsed.TotalSeconds;
        Require(Read(Tiles((0, 0, 2, 100)), settings with { Count = PointFiles.MaxPoints }).Points == PointFiles.MaxPoints, "A million points.");
        Console.WriteLine($"Point files: 200,000 points on stacked faces in {first:0.0} s, a million on a plate in {watch.Elapsed.TotalSeconds - first:0.0} s.");
        Require(watch.Elapsed.TotalSeconds < 60, $"Spreading took {watch.Elapsed.TotalSeconds:0} s.");

        Expect(() => PointFileImport.Import("c.ply", Cloud(5, i => (i, 0, 0)), settings), "no faces to spread");
        Expect(() => PointFileImport.Import("n.obj", "v 0 0 0\nv 1 0 0\nv 2 0 0\nf 1 2 3\n"u8.ToArray(), settings), "no area");
        Expect(() => Read(file, settings with { Count = 0 }), "Count is a number");
        Expect(() => PointFileCard.Places("faces"), "vertices, surface or inside");
    }
}
