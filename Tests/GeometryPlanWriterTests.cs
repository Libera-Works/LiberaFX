using System.Buffers.Binary;
using System.Text.RegularExpressions;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>
/// #192: the LFGP writer against Core/tests/Procedural/GeometryPlanPacketFixture.h, which Core's reader is tested with too. Every
/// field has another value, so a field that moved on one side fails here or in liberafx_geometry_plan_packet_tests.
/// </summary>
internal static class GeometryPlanWriterTests
{
    public static void Run(string repository)
    {
        var written = GeometryPlanWriter.Encode(Steps());
        var text = Words(written);
        var path = Path.Combine(repository, "Core", "tests", "Procedural", "GeometryPlanPacketFixture.h");
        var wanted = Regex.Matches(File.ReadAllText(path), "0x([0-9a-f]{8})u").Select(match => match.Groups[1].Value).ToArray();
        if (!wanted.SequenceEqual(text))
            throw new InvalidOperationException("The LFGP packet differs from GeometryPlanPacketFixture.h. If the format changed, bump the version, change the reader and put this in the fixture:\n" +
                string.Join("\n", text.Chunk(8).Select(row => "    " + string.Join(" ", row.Select(word => $"0x{word}u,")))));
        Chain();
        Refusals();
        GeometryGraphTests.Run();
        Console.WriteLine("Geometry plan writer passed: every field, a chain of modifiers, refusals.");
    }

    // The same steps as in GeometryPlanPacketTests.cpp.
    private static GeometryStep[] Steps()
    {
        var modifier = new ProceduralModifier { Kind = 5, Axis = 2, Flags = 1 | 2 | 16, Count = 3, Seed = 77,
            Values = [.11f, .12f, .13f, .14f, .15f, .16f, .17f, .18f, .19f, .2f, .21f, .22f, .23f, .24f, .25f, 0] };
        var rule = new GeometryGroupRule { Domain = 1, Test = 3, Combine = 2, Invert = true, Animated = true,
            Minimum = [1.1f, 1.2f, 1.3f], Maximum = [2.1f, 2.2f, 2.3f], Direction = [3.1f, 3.2f, 3.3f], AngleDegrees = 61,
            First = 6, Every = 9, Run = 4 };
        return
        [
            new(GeometryOperation.Shape) { Shape = new ProceduralRecipe { Shape = 8, SegmentsU = 12, SegmentsV = 5, Size = [1.5f, 2.5f, 3.5f],
                InnerRadius = .25f, SweepDegrees = 270, Turns = 4, TubeRadius = .125f, PivotMode = 4, Capped = true, AnimatedBase = true,
                Pivot = [.5f, .6f, .7f], PivotVertex = 14 } },
            new(GeometryOperation.Group, 0) { Group = 7, Rule = rule },
            new(GeometryOperation.Modifier, 0) { Modifier = modifier },
            new(GeometryOperation.Merge, 0, 1, 2),
            new(GeometryOperation.Group, 3) { Group = 2, Rule = new GeometryGroupRule() },
            new(GeometryOperation.Modifier, 4) { Group = 2, InvertGroup = true, Modifier = modifier with { Kind = 0, Flags = 1, Count = 1 } },
            new(GeometryOperation.Sweep) { Sweep = new GeometrySweepRule { Path = 2, Section = 1, Segments = 21, Sides = 13, Capped = true,
                Animated = 3, Length = 6.1f, PathRadius = [6.2f, 6.3f], Turns = 6.4f, SweepDegrees = 65, TileLength = 6.6f,
                Values = [6.7f, 6.8f, .69f, .7f], RadiusCurve = Ramp(7), TwistCurve = Ramp(9) } },
            new(GeometryOperation.Sweep) { Sweep = new GeometrySweepRule { Path = 3, Slot = 5, Moving = true, Tile = true } },
            new(GeometryOperation.CopyToPoints, 5) { Copies = new GeometryCopyRule { Source = 1, Slot = 3, Count = 41, Moving = true,
                Align = false, Animated = true, Seed = 78, Scale = [.8f, 1.6f], RotationFrom = [4.1f, 4.2f, 4.3f],
                RotationTo = [5.1f, 5.2f, 5.3f], CopyColumn = 9 } },
            new(GeometryOperation.PointSet) { MeshSlot = 6, Fill = new GeometryFill { EveryInnerLine = true, Flipped = true, Precision = .003f, InnerPoints = true, Distance = .07f } },
            new(GeometryOperation.Merge, 8, 9)
        ];
    }

    private static float[] Ramp(float from) => [.. Enumerable.Range(0, GeometrySweepRule.CurveSamples).Select(index => from + index * .03125f)];

    private static void Chain()
    {
        var animated = new ProceduralModifier { Kind = 0 };
        var recipe = new ProceduralRecipe { Modifiers = [new ProceduralModifier { Kind = 1 }, animated] };
        var steps = GeometryPlanWriter.Steps(ProceduralGeometryGraph.Rows(recipe), id => id == animated.Id ? 1u : 0);
        Require(steps.Length == 3 && steps[1].Inputs is [0u] && steps[2].Inputs is [1u] && steps[1].Modifier!.Flags == 1 &&
            steps[2].Modifier!.Flags == 17, "A chain is the shape and its modifiers in order; only a connected one is animated.");
        var bytes = GeometryPlanWriter.Encode(steps);
        Require(bytes.Length == 16 + 16 + 80 + 2 * (20 + 96) && BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(12)) == bytes.Length,
            "Each step takes only what it needs, and the header has the size.");
        var full = recipe with { Modifiers = Enumerable.Range(0, 16).Select(_ => new ProceduralModifier()).ToArray() };
        Require(GeometryPlanWriter.Encode(GeometryPlanWriter.Steps(ProceduralGeometryGraph.Rows(full), _ => 1)).Length < 2048, "16 modifiers fit in 2 KB.");
    }

    private static void Refusals()
    {
        var shape = new GeometryStep(GeometryOperation.Shape) { Shape = new ProceduralRecipe() };
        foreach (var bad in new GeometryStep[][]
        {
            [], // #356: the number of steps has no limit of its own
            [shape, new(GeometryOperation.Merge, 1)],
            [shape, new(GeometryOperation.Keep, 0) { Group = 16 }],
            [shape, new(GeometryOperation.Merge, 0, 0, 0, 0, 0, 0, 0, 0, 0)],
            [shape with { Shape = new ProceduralRecipe { Size = [1, 1] } }],
            [shape, new(GeometryOperation.CopyToPoints, 0, 0) { Copies = new GeometryCopyRule { Scale = [1] } }]
        })
        {
            try { GeometryPlanWriter.Encode(bad); }
            catch (InvalidDataException) { continue; }
            throw new InvalidOperationException("The writer accepted steps the reader refuses.");
        }
    }

    private static string[] Words(byte[] bytes) =>
        Enumerable.Range(0, bytes.Length / 4).Select(i => BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(i * 4)).ToString("x8")).ToArray();

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
