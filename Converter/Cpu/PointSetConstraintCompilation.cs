using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// #193 Constrain Points (docs/design/constraint-domain.md §4): the Constraint domain on a Point Set. The card sits between
// the source and the Point Set Output; the Constraint then owns the set's positions and publishes the constrained set
// under the output's name. Its links are ◆ topologies whose Source is this Point Set, built by hidden Topology Points
// sets (CpuParticleCompilation.ConstraintPointSetName) at the end of each advance and read by the next one.
public sealed record PointSetConstraint(string Stretch, string Bend, int Iterations, int Substeps, double Compliance,
    double BendCompliance, double Damping, double BreakStretch, double[] Gravity, double CollideRadius, double CollideFriction, IReadOnlyList<ConstraintShape> Shapes)
{
    // Resolved against the table: the hidden link sets (first, count) and the user columns read and written (-1 none).
    public int StretchFirst { get; init; } = -1;
    public int StretchCount { get; init; }
    public int BendFirst { get; init; } = -1;
    public int BendCount { get; init; }
    /// <summary>The ◆ of the tethers ("" none), how far they reach as a share of the distance they were joined at, and their hidden link sets.</summary>
    public string Tether { get; init; } = "";
    public double TetherLength { get; init; } = 1;
    public int TetherFirst { get; init; } = -1;
    public int TetherCount { get; init; }
    public int InvMassColumn { get; init; } = -1;
    public int RestScaleColumn { get; init; } = -1;
    public int TensionColumn { get; init; } = -1;
    /// <summary>The ◇ Field whose Force, times <see cref="FieldStrength"/>, is added to Gravity at each point ("" none).</summary>
    public string Field { get; init; } = "";
    public double FieldStrength { get; init; } = 1;

    /// <summary>Whether links of ◆ <paramref name="topology"/> can break here: its lines then end at the broken ones.</summary>
    public bool Tears(string topology) => BreakStretch > 0 && (Stretch == topology || Bend == topology);
}

public static class PointSetConstraintCompilation
{
    public const string Kind = "PointSetConstrain";
    /// <summary>One Constraint Shape card in the same chain (§12); the particle stages have their own kind.</summary>
    public const string ShapeKind = "PointSetConstraintShape";
    // The Point Attributes columns the card reads (InvMass, RestScale) and writes (Tension) when the scope declares them.
    public const string InvMassColumn = "InvMass", RestScaleColumn = "RestScale", TensionColumn = "Tension";

    /// <summary>The ◆ topologies the Attribute Graph's Constrain Points cards link with.</summary>
    public static IEnumerable<string> Topologies(GraphSnapshot root) =>
        GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is { } graph
            ? graph.Nodes.Where(node => node.Kind.Value == Kind)
                .SelectMany(node => ParticleConnect.LinkParameters.Select(id => Text(node, id))).Where(name => name.Length > 0)
            : [];

    /// <summary>The Fields the Attribute Graph's Constrain Points cards read, with the card's name.</summary>
    public static IEnumerable<(string Card, string Field)> FieldReads(GraphSnapshot? attribute) =>
        (attribute?.Nodes ?? []).Where(node => node.Kind.Value == Kind).Select(node => (node.Name, Field: Text(node, "field"))).Where(read => read.Field.Length > 0);

    /// <summary>Reads and checks Constraint Shape cards (either kind), in their order. <paramref name="constraint"/> names
    /// the Constraint they belong to.</summary>
    public static IReadOnlyList<ConstraintShape> ReadShapes(IReadOnlyList<GraphNodeSnapshot> cards, string constraint) =>
        ShapeSettings(cards, constraint).Select((shape, index) =>
            ConstraintShapes.Compile(shape, $"'{cards[index].Name}' of {constraint}") with { Rows = ConstraintMatrixLowering.Rows(cards[index]) }).ToArray();

    /// <summary>The cards as authored; their number is checked here, their values by ConstraintShapes.Compile.</summary>
    public static IReadOnlyList<ConstraintShapeSettings> ShapeSettings(IReadOnlyList<GraphNodeSnapshot> cards, string constraint)
    {
        static double Number(GraphNodeSnapshot card, string id) =>
            PointSetTable.EffectiveValue(card, id) is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : double.NaN;
        static double[] Vector(GraphNodeSnapshot card, string id) => PointSetTable.EffectiveValue(card, id) is { ValueKind: JsonValueKind.Array } value
            ? value.EnumerateArray().Select(lane => lane.ValueKind == JsonValueKind.Number ? lane.GetDouble() : double.NaN).ToArray() : [];
        if (cards.Count > ConstraintShapes.Maximum)
            throw new InvalidDataException(ConstraintShapes.TooMany($"'{cards[ConstraintShapes.Maximum].Name}'", constraint) + LimitRegistry.Cite("constraint-shapes"));
        return cards.Select(card => new ConstraintShapeSettings
        {
            Shape = Text(card, "shape"), Normal = Vector(card, "normal"), Offset = Number(card, "offset"), Center = Vector(card, "center"),
            Radius = Number(card, "radius"), HalfSize = Vector(card, "halfSize"),
            Inside = PointSetTable.EffectiveValue(card, "inside").ValueKind == JsonValueKind.True
        }).ToArray();
    }

    /// <summary>Reads and checks a Constrain Points card and the Constraint Shape cards of its chain.</summary>
    public static PointSetConstraint Read(GraphNodeSnapshot node, IReadOnlyList<GraphNodeSnapshot> shapes, string pointSet)
    {
        string Label(string what) => $"Point Set '{pointSet}' Constrain Points {what}";
        double Real(string id, string label, bool signed = false)
        {
            var value = PointSetTable.EffectiveValue(node, id);
            var number = value.ValueKind == JsonValueKind.Number ? value.GetDouble() : double.NaN;
            if (!double.IsFinite(number) || (!signed && number < 0))
                throw new InvalidDataException(Label(signed ? $"{label} must be a finite number." : $"{label} must be 0 or more."));
            return number;
        }
        int Whole(string id, int maximum, string label)
        {
            var number = Real(id, label);
            if (Math.Truncate(number) != number || number < 1 || number > maximum)
                throw new InvalidDataException(Label($"{label} must be a whole number from 1 to {maximum}."));
            return (int)number;
        }
        double[] Vector(string id, string label)
        {
            var value = PointSetTable.EffectiveValue(node, id);
            var lanes = value.ValueKind == JsonValueKind.Array ? value.EnumerateArray().Select(item => item.ValueKind == JsonValueKind.Number ? item.GetDouble() : double.NaN).ToArray() : [];
            if (lanes.Length != 3 || lanes.Any(lane => !double.IsFinite(lane))) throw new InvalidDataException(Label($"{label} must be a finite vector."));
            return lanes;
        }
        var stretch = Text(node, "stretchTopology");
        if (stretch.Length == 0)
            throw new InvalidDataException(Label("needs its links: pick a ◆ topology whose Source is this Point Set under Stretch links (for example Source → Point Order → Topology Output)."));
        var bend = Text(node, "bendTopology");
        if (bend == stretch) throw new InvalidDataException(Label($": ◆ {stretch} is picked as both Stretch and Bend links."));
        var tether = Text(node, "tetherTopology");
        if (tether.Length > 0 && (tether == stretch || tether == bend))
            throw new InvalidDataException(Label($": ◆ {tether} is picked as Tether links and as {(tether == stretch ? "Stretch" : "Bend")} links."));
        var tetherLength = Real("tetherLength", "Tether Length");
        if (tetherLength == 0) throw new InvalidDataException(Label("Tether Length must be above 0."));
        var damping = Real("damping", "Damping");
        if (damping > 1) throw new InvalidDataException(Label("Damping must be from 0 to 1."));
        var breakStretch = Real("breakStretch", "Break Stretch");
        if (breakStretch is > 0 and <= 1) throw new InvalidDataException(Label("Break Stretch is 0 (never break) or above 1."));
        var friction = Real("collideFriction", "Collide friction");
        if (friction > 1) throw new InvalidDataException(Label("Collide friction must be from 0 to 1."));
        return new PointSetConstraint(stretch, bend, Whole("iterations", 32, "Iterations"), Whole("substeps", 8, "Substeps"),
            Real("compliance", "Compliance"), Real("bendCompliance", "Bend Compliance"), damping, breakStretch, Vector("gravity", "Gravity"),
            Real("collideRadius", "Collide radius"), friction, ReadShapes(shapes, $"Point Set '{pointSet}'"))
        {
            Tether = tether, TetherLength = tetherLength,
            Field = Text(node, "field"), FieldStrength = Real("fieldStrength", "Field Strength", signed: true)
        };
    }

    /// <summary>Finds the hidden link sets of set <paramref name="index"/>'s constraint and the columns it uses.</summary>
    public static PointSetConstraint Resolve(PointSetConstraint constraint, IReadOnlyList<PointSetDefinition> sets, int index,
        IReadOnlyList<PointAttributeColumns.Column> columns)
    {
        var name = sets[index].Name;
        (int First, int Count) Links(string topology, string role)
        {
            var first = -1;
            for (var k = 0; k < sets.Count && first < 0; k++)
                if (sets[k].Name == CpuParticleCompilation.ConstraintPointSetName(topology, 0)) first = k;
            if (first < 0) throw new InvalidDataException($"Point Set '{name}' Constrain Points {role} links: there is no topology ◆ {topology}.");
            var count = 0;
            while (first + count < sets.Count && sets[first + count].Name == CpuParticleCompilation.ConstraintPointSetName(topology, count))
            {
                var route = sets[first + count].TopologyRoute ?? throw new InvalidDataException($"Point Set '{name}': ◆ {topology} is not built.");
                if (route.PointSet != index)
                    throw new InvalidDataException($"Point Set '{name}' Constrain Points {role} links: ◆ {topology} joins other points. Pick a topology whose Source is '{name}'.");
                if (route.Rule is "trail" or "radial")
                    throw new InvalidDataException($"Point Set '{name}' Constrain Points {role} links: ◆ {topology} uses a {(route.Rule == "trail" ? "Trail" : "Radial")}, which joins no point pairs.");
                count++;
            }
            return (first, count);
        }
        int Column(string column, int width)
        {
            for (var k = 0; k < columns.Count; k++)
                if (columns[k].Name == column)
                    return columns[k].Width == width ? k : throw new InvalidDataException($"Point Set '{name}': attribute '{column}' must be a Float for Constrain Points.");
            return -1;
        }
        var stretch = Links(constraint.Stretch, "Stretch");
        var bend = constraint.Bend.Length == 0 ? (First: -1, Count: 0) : Links(constraint.Bend, "Bend");
        var tether = constraint.Tether.Length == 0 ? (First: -1, Count: 0) : Links(constraint.Tether, "Tether");
        return constraint with
        {
            StretchFirst = stretch.First, StretchCount = stretch.Count, BendFirst = bend.First, BendCount = bend.Count,
            TetherFirst = tether.First, TetherCount = tether.Count,
            InvMassColumn = Column(InvMassColumn, 1), RestScaleColumn = Column(RestScaleColumn, 1), TensionColumn = Column(TensionColumn, 1)
        };
    }

    /// <summary>The table bytes after the sort (Core readSuffix): u8 0, u8 1 and the settings (ConstrainedPoints::read), u8 2 and
    /// the same with a Field's row and strength after them.</summary>
    public static void Write(BinaryWriter writer, string pointSet, PointSetConstraint? constraint, WorldFieldTable fields)
    {
        var field = constraint is { Field.Length: > 0 } ? FieldRow(fields, constraint.Field, pointSet) : -1;
        writer.Write((byte)(constraint is null ? 0 : field >= 0 ? 2 : 1));
        if (constraint is null) return;
        writer.Write((uint)constraint.StretchFirst);
        writer.Write((uint)constraint.StretchCount);
        writer.Write(constraint.BendCount == 0 ? uint.MaxValue : (uint)constraint.BendFirst);
        writer.Write((uint)constraint.BendCount);
        writer.Write(constraint.TetherCount == 0 ? uint.MaxValue : (uint)constraint.TetherFirst);
        writer.Write((uint)constraint.TetherCount);
        writer.Write((uint)constraint.Iterations);
        writer.Write((uint)constraint.Substeps);
        foreach (var value in new[] { constraint.Compliance, constraint.BendCompliance, constraint.Damping, constraint.BreakStretch }) writer.Write(value);
        foreach (var value in constraint.Gravity) writer.Write(value);
        writer.Write(constraint.CollideRadius);
        writer.Write(constraint.CollideFriction);
        writer.Write(constraint.TetherLength);
        WriteShapes(writer, constraint.Shapes);
        writer.Write(constraint.InvMassColumn);
        writer.Write(constraint.RestScaleColumn);
        writer.Write(constraint.TensionColumn);
        if (field < 0) return;
        writer.Write(field);
        writer.Write(constraint.FieldStrength);
    }

    private static int FieldRow(WorldFieldTable fields, string name, string pointSet)
    {
        if (fields.Find(name) is >= 0 and var row) return row;
        var card = $"Point Set '{pointSet}' Constrain Points Field: ";
        if (fields.SceneDepth(name) is not null)
            throw new InvalidDataException($"{card}◇ {name} is a Scene Depth Field, which has no force. Pick a Field that pushes.");
        throw new InvalidDataException(card + (fields.Fields.Count == 0
            ? $"there is no ◇ {name}: this effect has no Fields. Add it to the World Field graph first."
            : $"there is no ◇ {name} (has: {string.Join(", ", fields.Fields.Select(item => item.Name))})."));
    }

    // Core readConstraintShapes.
    internal static void WriteShapes(BinaryWriter writer, IReadOnlyList<ConstraintShape> shapes)
    {
        writer.Write(shapes.Count);
        foreach (var shape in shapes)
        {
            writer.Write(shape.Kind | (shape.Rows is null ? 0u : 8u));
            foreach (var lane in shape.Center.Concat(shape.Size)) writer.Write(lane);
            foreach (var row in shape.Rows ?? []) writer.Write(row.ToByteArray(bigEndian: true));
        }
    }

    private static string Text(GraphNodeSnapshot node, string id) =>
        PointSetTable.EffectiveValue(node, id) is { ValueKind: JsonValueKind.String } value ? (value.GetString() ?? "").Trim() : "";
}
