using System.Text;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

internal enum GeometryOperation : uint { Shape, Modifier, Merge, Group, Keep, CopyToPoints, Sweep, PointSet }

/// <summary>How a Group step chooses its points or triangles; the numbers are those of GroupRule in LbGeometryPlan.h.</summary>
internal sealed record GeometryGroupRule
{
    public uint Domain { get; init; }
    public uint Test { get; init; }
    public uint Combine { get; init; }
    public bool Invert { get; init; }
    public bool Animated { get; init; }
    public float[] Minimum { get; init; } = [0, 0, 0];
    public float[] Maximum { get; init; } = [0, 0, 0];
    public float[] Direction { get; init; } = [0, 1, 0];
    public float AngleDegrees { get; init; } = 45;
    public uint First { get; init; }
    public uint Every { get; init; } = 1;
    public uint Run { get; init; } = 1;
}

/// <summary>How a Copy to Points step places its copies; the numbers are those of CopyRule in LbGeometryPlan.h.</summary>
internal sealed record GeometryCopyRule
{
    /// <summary>0: the places of the second input, 1: points the runtime hands over.</summary>
    public uint Source { get; init; }
    public uint Slot { get; init; }
    public uint Count { get; init; }
    public bool Moving { get; init; }
    public bool Align { get; init; } = true;
    public bool Animated { get; init; }
    public uint Seed { get; init; }
    public float[] Scale { get; init; } = [1, 1];
    public float[] RotationFrom { get; init; } = [0, 0, 0];
    public float[] RotationTo { get; init; } = [0, 0, 0];
    /// <summary>The user columns that get the number of each copy and the place of its point, or -1.</summary>
    public int CopyColumn { get; init; } = -1;
    public int CenterColumn { get; init; } = -1;
}

/// <summary>How a Sweep step makes its skin; the numbers are those of SweepRule in LbGeometryPlan.h.</summary>
internal sealed record GeometrySweepRule
{
    public const int CurveSamples = 65;
    public uint Path { get; init; }
    public uint Section { get; init; }
    public uint Segments { get; init; } = 32;
    public uint Sides { get; init; } = 12;
    public bool Capped { get; init; }
    public bool Tile { get; init; }
    /// <summary>Bit 0: radius and twist change while playing, bit 1: start and end.</summary>
    public uint Animated { get; init; }
    /// <summary>Path 3: which of the Point Sets of the model.</summary>
    public uint Slot { get; init; }
    /// <summary>Path 3: the game may move the curve while the model plays.</summary>
    public bool Moving { get; init; }
    public float Length { get; init; } = 1;
    public float[] PathRadius { get; init; } = [.5f, .5f];
    public float Turns { get; init; } = 1;
    public float SweepDegrees { get; init; } = 360;
    public float TileLength { get; init; } = 1;
    /// <summary>Radius, twist, start, end.</summary>
    public float[] Values { get; init; } = [.1f, 0, 0, 1];
    public float[] RadiusCurve { get; init; } = new float[CurveSamples];
    public float[] TwistCurve { get; init; } = new float[CurveSamples];
}

/// <summary>One step of a geometry plan. Inputs are the numbers of earlier steps.</summary>
internal sealed record GeometryStep(GeometryOperation Operation, params uint[] Inputs)
{
    public int Group { get; init; } = -1;
    public bool InvertGroup { get; init; }
    public ProceduralRecipe? Shape { get; init; }
    public ProceduralModifier? Modifier { get; init; }
    public GeometryGroupRule? Rule { get; init; }
    public GeometryCopyRule? Copies { get; init; }
    public GeometrySweepRule? Sweep { get; init; }
    /// <summary>PointSet: which of the Point Sets of the model has the triangles. Its counts are known when it is there.</summary>
    public uint MeshSlot { get; init; }
    /// <summary>PointSet: the set has lines, and the mesh is the surface inside them.</summary>
    public GeometryFill? Fill { get; init; }
}

/// <summary>
/// Writes a geometry plan as an LFGP packet (docs/design/geometry-plan.md). GeometryPlanPacket.cpp reads the same fields
/// in the same order; GeometryPlanPacketFixture.h is a packet both sides are tested with.
/// </summary>
internal static class GeometryPlanWriter
{
    internal const uint Magic = 0x5047464c; // LFGP
    internal const uint Version = 1;
    internal const int MaximumInputs = 8, MaximumGroups = 16;
    private const uint Tangents = 2, AnimatedBase = 8, AnimatedModifier = 16;

    /// <summary>The steps of a geometry graph, one for each row; <paramref name="wired"/> has a bit for each connected value of a node.</summary>
    internal static GeometryStep[] Steps(IReadOnlyList<GeometryRow> rows, Func<Guid, uint> wired)
    {
        var sets = ProceduralGeometryGraph.PointSetRows(rows).Select(row => row.PointSet).ToArray();
        uint Slot(GeometryRow row) => row.PointSet is null ? 0u : (uint)Array.IndexOf(sets, row.PointSet);
        var selected = GeometryPart.Selected(rows);
        return [.. rows.Select((row, index) =>
        {
            var inputs = row.Inputs.Select(input => (uint)input).ToArray();
            if (row.Shape is { } shape) return new GeometryStep(GeometryOperation.Shape) { Shape = shape };
            if (row.Modifier is { } modifier) return new GeometryStep(GeometryOperation.Modifier, inputs)
            {
                Modifier = wired(row.Id) != 0 ? modifier with { Flags = modifier.Flags | AnimatedModifier } : modifier,
                // One that is off goes past the part: it may be one that adds points.
                Group = GeometryBudget.Enabled(modifier) ? GroupOf(rows, selected[index]) : -1
            };
            if (row.Part is { } part) return new GeometryStep(GeometryOperation.Group, inputs) { Group = part.OnTriangles ? 1 : 0, Rule = Rule(part) };
            if (row.Keeps) return new GeometryStep(GeometryOperation.Keep, inputs) { Group = GroupOf(rows, selected[row.Inputs[0]]), InvertGroup = row.Rest };
            if (row.Sweep is { } sweep) return new GeometryStep(GeometryOperation.Sweep)
            {
                Sweep = new GeometrySweepRule
                {
                    Path = (uint)sweep.Path, Slot = Slot(row), Moving = sweep.Follows, Section = sweep.RuleSection, Segments = sweep.Segments, Sides = sweep.Sides, Capped = sweep.Capped,
                    Tile = sweep.Tile, Animated = sweep.Animated(wired(row.Id)), Length = sweep.Length, PathRadius = [sweep.PathRadius, sweep.PathRadiusTo],
                    Turns = sweep.Turns, SweepDegrees = sweep.SweepDegrees, TileLength = sweep.TileLength,
                    Values = [sweep.Radius, sweep.Twist, sweep.Start, sweep.End],
                    RadiusCurve = [.. Samples(sweep.RadiusCurve).Select(value => sweep.RadiusScale(value))], TwistCurve = Samples(sweep.TwistCurve)
                }
            };
            if (row.Mesh is { } mesh) return new GeometryStep(GeometryOperation.PointSet) { MeshSlot = Slot(row), Fill = mesh.Fill };
            if (row.Copies is not { } copies) return new GeometryStep(GeometryOperation.Merge, inputs);
            return new GeometryStep(GeometryOperation.CopyToPoints, inputs)
            {
                // A count of 0: as many as the Point Set has when the runtime hands its points over.
                Copies = new GeometryCopyRule { Source = copies.PointSet is null ? 0u : 1u,
                    Slot = Slot(row), Align = copies.Align, Seed = copies.Seed, Scale = [copies.ScaleFrom, copies.ScaleTo],
                    RotationFrom = copies.RotationFrom, RotationTo = copies.RotationTo,
                    CopyColumn = copies.CopyColumn, CenterColumn = copies.CenterColumn }
            };
        })];
    }

    // A part is selected up to the next one, so two groups are enough: one of points and one of triangles. A group never has both, which a Merge refuses.
    private static int GroupOf(IReadOnlyList<GeometryRow> rows, int part) => part < 0 ? -1 : rows[part].Part!.OnTriangles ? 1 : 0;

    private static GeometryGroupRule Rule(GeometryPart part) => new()
    {
        Domain = part.OnTriangles ? 1u : 0u, Invert = part.Rest,
        Test = part.By switch { GeometryPart.Box => 0u, GeometryPart.ByDirection => 1u, GeometryPart.Uv => 2u, _ => 3u },
        Minimum = part.By == GeometryPart.Uv ? [.. part.UvFrom, 0] : [.. part.Center.Zip(part.Size, (center, size) => center - size / 2)],
        Maximum = part.By == GeometryPart.Uv ? [.. part.UvTo, 0] : [.. part.Center.Zip(part.Size, (center, size) => center + size / 2)],
        Direction = part.Direction, AngleDegrees = part.Angle,
        First = part.By == GeometryPart.EveryFew ? (uint)part.First : 0, Every = part.By == GeometryPart.EveryFew ? (uint)part.Every : 1,
        Run = part.By == GeometryPart.EveryFew ? (uint)part.Run : 1
    };

    // Core reads no curve: it goes straight between these.
    private static float[] Samples(GpuCurveData curve) => [.. Enumerable.Range(0, GeometrySweepRule.CurveSamples)
        .Select(index => (float)curve.Evaluate(index / (GeometrySweepRule.CurveSamples - 1.0)))];

    internal static byte[] Encode(IReadOnlyList<GeometryStep> steps)
    {
        if (steps.Count == 0) throw new InvalidDataException("A procedural model needs a step.");
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream, Encoding.UTF8, true);
        writer.Write(Magic);
        writer.Write(Version);
        writer.Write((uint)steps.Count);
        writer.Write(0u); // the size, below
        for (var index = 0; index < steps.Count; index++) Write(writer, steps[index], index);
        writer.Seek(12, SeekOrigin.Begin);
        writer.Write((uint)stream.Length);
        return stream.ToArray();
    }

    private static void Write(BinaryWriter writer, GeometryStep step, int index)
    {
        if (step.Inputs.Length > MaximumInputs || step.Inputs.Any(input => input >= index) || step.Group is < -1 or >= MaximumGroups)
            throw new InvalidDataException($"Step {index} of a procedural model has a wrong input or group.");
        writer.Write((uint)step.Operation);
        writer.Write((uint)step.Inputs.Length);
        foreach (var input in step.Inputs) writer.Write(input);
        writer.Write(step.Group);
        writer.Write(step.InvertGroup ? 1u : 0u);
        switch (step.Operation)
        {
            case GeometryOperation.Shape: Write(writer, step.Shape!); break;
            case GeometryOperation.Modifier: Write(writer, step.Modifier!); break;
            case GeometryOperation.Group: Write(writer, step.Rule!); break;
            case GeometryOperation.CopyToPoints: Write(writer, step.Copies!); break;
            case GeometryOperation.Sweep: Write(writer, step.Sweep!); break;
            case GeometryOperation.PointSet:
                writer.Write(step.MeshSlot);
                for (var count = 0; count < 6; count++) writer.Write(0u); // points, triangles, columns, edges, boundary, places
                writer.Write(step.Fill is null ? 0u : 1u);
                writer.Write(step.Fill?.EveryInnerLine == true ? 1u : 0u);
                writer.Write(step.Fill?.Flipped == true ? 1u : 0u);
                writer.Write(step.Fill?.Precision ?? 0);
                writer.Write(step.Fill?.RuleDistance ?? 0);
                break;
        }
    }

    private static void Write(BinaryWriter writer, ProceduralRecipe shape)
    {
        writer.Write((uint)shape.Version); writer.Write((uint)shape.Shape); writer.Write(shape.SegmentsU); writer.Write(shape.SegmentsV);
        Write(writer, shape.Size, 3);
        writer.Write(shape.InnerRadius); writer.Write(shape.SweepDegrees); writer.Write(shape.Turns); writer.Write(shape.TubeRadius);
        writer.Write(shape.PivotMode);
        writer.Write((shape.Capped ? 1u : 0u) | Tangents | (shape.AnimatedBase ? AnimatedBase : 0u));
        Write(writer, shape.Pivot, 3);
        writer.Write(0u); writer.Write(0u); // no tighter limits
        writer.Write(shape.PivotVertex); writer.Write(0u);
    }

    private static void Write(BinaryWriter writer, ProceduralModifier modifier)
    {
        writer.Write((uint)modifier.Kind); writer.Write((uint)modifier.Axis); writer.Write(modifier.Flags); writer.Write(modifier.Count);
        writer.Write(modifier.Seed); writer.Write(modifier.SmoothBelow); writer.Write(0u); writer.Write(0u);
        Write(writer, modifier.Values, 16);
    }

    private static void Write(BinaryWriter writer, GeometryGroupRule rule)
    {
        writer.Write(rule.Domain); writer.Write(rule.Test); writer.Write(rule.Combine);
        writer.Write(rule.Invert ? 1u : 0u); writer.Write(rule.Animated ? 1u : 0u);
        Write(writer, rule.Minimum, 3); Write(writer, rule.Maximum, 3); Write(writer, rule.Direction, 3);
        writer.Write(rule.AngleDegrees);
        writer.Write(rule.First); writer.Write(rule.Every); writer.Write(rule.Run);
    }

    private static void Write(BinaryWriter writer, GeometryCopyRule rule)
    {
        writer.Write(rule.Source); writer.Write(rule.Slot); writer.Write(rule.Count);
        writer.Write(rule.Moving ? 1u : 0u); writer.Write(rule.Align ? 1u : 0u); writer.Write(rule.Animated ? 1u : 0u);
        writer.Write(rule.Seed);
        Write(writer, rule.Scale, 2); Write(writer, rule.RotationFrom, 3); Write(writer, rule.RotationTo, 3);
        writer.Write(rule.CopyColumn); writer.Write(rule.CenterColumn);
    }

    private static void Write(BinaryWriter writer, GeometrySweepRule rule)
    {
        writer.Write(rule.Path); writer.Write(rule.Section); writer.Write(rule.Segments); writer.Write(rule.Sides);
        writer.Write(rule.Capped ? 1u : 0u); writer.Write(rule.Tile ? 1u : 0u); writer.Write(rule.Animated);
        writer.Write(rule.Slot); writer.Write(0u); writer.Write(rule.Moving ? 1u : 0u); // 0: whether the curve is closed is known when it is there
        writer.Write(rule.Length); Write(writer, rule.PathRadius, 2); writer.Write(rule.Turns);
        writer.Write(rule.SweepDegrees); writer.Write(rule.TileLength);
        Write(writer, rule.Values, 4);
        Write(writer, rule.RadiusCurve, GeometrySweepRule.CurveSamples); Write(writer, rule.TwistCurve, GeometrySweepRule.CurveSamples);
    }

    private static void Write(BinaryWriter writer, float[] values, int count)
    {
        if (values.Length != count) throw new InvalidDataException($"A procedural model needs {count} numbers here, not {values.Length}.");
        foreach (var value in values) writer.Write(value);
    }
}
