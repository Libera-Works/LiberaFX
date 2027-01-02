namespace LiberaFx.Models.Graph;

/// <summary>
/// The vertices and triangles every node of a Procedural Model makes, against the limits of the runtime. The counts are
/// those of GeometryPlanLayout.cpp, which checks them again; here the error names the node. The number of nodes has no limit
/// of its own (#356): the memory that they keep has one.
/// </summary>
public static class GeometryBudget
{
    /// <summary>LIBERA_PROCEDURAL_MAX_WORK_BYTES, and the least that the runtime keeps: two Steps of LbGeometryPlan.h a node, and for each
    /// vertex of a node that changes the position at the start and the one of now.</summary>
    private const ulong MemoryBytes = 32 * 1024 * 1024, StepBytes = 2 * 1032, MovingVertexBytes = 2 * 12;
    private const int Mirror = 9, Array = 10, Subdivide = 11, Solidify = 12;

    /// <summary>Edges, boundary and places (vertices that a seam splits count once) are upper bounds.</summary>
    private readonly record struct Counts(ulong Vertices, ulong Triangles, ulong Edges, ulong Boundary, ulong Places)
    {
        public static Counts operator +(Counts a, Counts b) =>
            new(a.Vertices + b.Vertices, a.Triangles + b.Triangles, a.Edges + b.Edges, a.Boundary + b.Boundary, a.Places + b.Places);
        public static Counts operator *(Counts a, ulong n) => new(a.Vertices * n, a.Triangles * n, a.Edges * n, a.Boundary * n, a.Places * n);
    }

    /// <param name="wired">One bit for each value of a node that has a wire, so that the model changes while playing.</param>
    public static void Check(IReadOnlyList<GeometryRow> rows, Func<Guid, uint> wired)
    {
        var counts = new Counts[rows.Count];
        var changes = Changing(rows, wired);
        GeometryPart.Check(rows, changes);
        var bytes = 0ul;
        for (var index = 0; index < rows.Count; index++)
        {
            var row = rows[index];
            if (row.Shape is { } shape)
            {
                counts[index] = Shape(shape);
                if (shape.PivotMode == 7 && shape.PivotVertex >= counts[index].Vertices)
                    throw new InvalidDataException($"The pivot vertex of '{row.Name}' is outside its shape.");
            }
            else if (row.Sweep is { } sweep)
            {
                counts[index] = Sweep(sweep, sweep.Animated(wired(row.Id)));
            }
            else if (row.Mesh is not null) // how much a Point Set has is known when the model is built; the runtime checks it
                counts[index] = default;
            else if (row.Copies is { } copies)
                counts[index] = counts[row.Inputs[0]] * (copies.PointSet is null ? counts[row.Inputs[1]].Places : 1);
            else
                counts[index] = row.Inputs.Select(input => counts[input]).Aggregate((a, b) => a + b);
            if (row.Modifier is { } step && Enabled(step))
                for (var level = 0; level < (step.Kind == Subdivide ? (int)step.Count : 1); level++)
                {
                    counts[index] = Modified(step, counts[index]);
                    // Refused before the next level multiplies the counts again.
                    Limit(row, counts[index], changes[index]);
                }
            Limit(row, counts[index], changes[index]);
            // A disabled modifier, a Part and a Merge of one geometry hand on what they get.
            var passes = row.Modifier is { } modifier ? !Enabled(modifier) : row.Copies is null && !row.Keeps && row.Inputs.Count == 1;
            bytes += StepBytes + (changes[index] && !passes ? counts[index].Vertices * MovingVertexBytes : 0);
        }
        if (bytes > MemoryBytes)
            throw new InvalidDataException(FormattableString.Invariant(
                $"The {rows.Count:N0} nodes of the model keep {bytes / (1024.0 * 1024):N1} MiB{(changes[^1] ? ", most of it the points that change while playing" : "")}; a model can keep {MemoryBytes / (1024 * 1024)} MiB. Use fewer segments or fewer nodes.") +
                LimitRegistry.Cite("procedural-model-size"));
    }

    /// <summary>For each row, whether its geometry changes while playing.</summary>
    public static bool[] Changing(IReadOnlyList<GeometryRow> rows, Func<Guid, uint> wired)
    {
        var changes = new bool[rows.Count];
        for (var index = 0; index < rows.Count; index++)
        {
            var row = rows[index];
            changes[index] = row.Inputs.Any(input => changes[input]) || row.Shape?.AnimatedBase == true ||
                row.Sweep is { } sweep && (sweep.Follows || wired(row.Id) != 0) ||
                row.Modifier is { } modifier && Enabled(modifier) && (Changes(modifier) || wired(row.Id) != 0);
        }
        return changes;
    }

    internal static bool Enabled(ProceduralModifier modifier) => (modifier.Flags & 1) != 0;
    private static bool Changes(ProceduralModifier modifier) => (modifier.Flags & 16) != 0 || (modifier.Kind is 3 or 5 && modifier.Values[3] != 0) ||
        (modifier.Kind == 0 && modifier.Values[1] != 0);

    private static void Limit(GeometryRow row, Counts counts, bool changes)
    {
        var (vertices, triangles) = changes ? (16384ul, 32768ul) : (65536ul, 131072ul);
        if (counts.Vertices <= vertices && counts.Triangles <= triangles) return;
        var (made, limit, what) = counts.Vertices > vertices ? (counts.Vertices, vertices, "vertices") : (counts.Triangles, triangles, "triangles");
        throw new InvalidDataException(FormattableString.Invariant(
            $"'{row.Name}' makes {made:N0} {what}; a model that {(changes ? "changes while playing" : "stands still")} can have {limit:N0}.") + LimitRegistry.Cite("procedural-model-size"));
    }

    private static Counts Modified(ProceduralModifier modifier, Counts c) => modifier.Kind switch
    {
        Mirror when (modifier.Flags & 8) != 0 => c * 2,
        Array => c * modifier.Count,
        Subdivide => new(c.Vertices + c.Edges, c.Triangles * 4, 2 * c.Edges + 3 * c.Triangles, c.Boundary * 2, c.Places + c.Edges),
        Solidify => new(2 * c.Vertices + 4 * c.Boundary, 2 * c.Triangles + 2 * c.Boundary, 2 * c.Edges + 5 * c.Boundary, c.Boundary * 6, 2 * c.Places),
        _ => c
    };

    // sweepCounts in GeometryPlanSweep.cpp. The places of a Revolve that touches its axis are fewer: this is an upper bound.
    private static Counts Sweep(GeometrySweep sweep, uint animated)
    {
        ulong u = sweep.Sides, v = sweep.Segments;
        var meets = sweep.Meets(animated);
        var caps = sweep.HasCaps(animated) ? 2ul : 0ul;
        return new Counts((u + 1) * (v + 1) + caps * (u + 2), 2 * u * v + caps * u, 3 * u * v + u + v + caps * (2 * u + 1), 2 * (u + v) + caps * (u + 2),
            (sweep.FullRound ? u : u + 1) * (meets ? v : v + 1) + caps) * (ulong)sweep.Curves +
            new Counts(u + 1, 2 * u, 3 * u + 1, 2, sweep.FullRound ? u : u + 1) * (ulong)sweep.Corners; // one ring more each
    }

    private static Counts Shape(ProceduralRecipe shape)
    {
        var name = ProceduralResourceSchema.ShapeNames[shape.Shape];
        if (ShapeCards.IsEven(name)) return Even(shape.SegmentsU, name == "EvenHemisphere", shape.Capped);
        ulong u = shape.SegmentsU, v = shape.SegmentsV;
        var box = name is "Box" or "RoundedBox"; // boxSegments in ProceduralModelBaseTopology.cpp
        if (box) u = v = name == "Box" ? u : u + 2 * v;
        var patches = box ? 6ul : name is "Cross" or "DoubleHelix" ? 2ul : 1ul;
        var tube = name is "DoubleHelix" or "Coil";
        var caps = !shape.Capped ? 0ul : tube || name is "Cylinder" or "Cone" or "Flare" or "Spike" ? 2 * patches : name == "Hemisphere" ? 1ul : 0ul;
        var round = tube ? v : u;
        return new((u + 1) * (v + 1) * patches + caps * (round + 2), 2 * u * v * patches + caps * round,
            (3 * u * v + u + v) * patches + caps * (2 * round + 1), 2 * (u + v) * patches + caps * (round + 2), Places(name, u, v, shape.Capped));
    }

    // evenSphereCounts in ProceduralModelEvenSphere.cpp.
    private static Counts Even(ulong n, bool half, bool capped)
    {
        if (!half) return new(10 * n * n + 2, 20 * n * n, 30 * n * n, 0, 10 * n * n + 2);
        n += n % 2;
        var (vertices, triangles, round) = (5 * n * n + 5 * n / 2 + 1, 10 * n * n, 5 * n);
        var dome = new Counts(vertices, triangles, vertices + triangles - 1, round, vertices);
        return capped ? dome + new Counts(round + 2, round, 2 * round + 1, round + 2, 1) : dome;
    }

    // shapePlaces in ProceduralModelBaseTopology.cpp.
    private static ulong Places(string name, ulong u, ulong v, bool capped)
    {
        if (name is "Box" or "RoundedBox") return 6 * u * u + 2;
        var columns = name is "Ring" or "Disk" or "Torus" or "Cylinder" or "Cone" or "Flare" or "Sphere" or "Hemisphere" or "Capsule" or
            "Spike" or "FlameRing" or "Knot" ? u : u + 1;
        var rows = name is "Torus" or "Coil" or "DoubleHelix" or "Knot" ? v : v + 1;
        var places = columns * rows;
        places -= name switch // rows and columns that meet in one point
        {
            "Sphere" or "Capsule" => 2 * (columns - 1),
            "Cone" or "Spike" or "Hemisphere" or "Disk" => columns - 1,
            "Leaf" or "Slash" or "Swirl" => 2 * (rows - 1),
            _ => 0
        };
        places += !capped ? 0ul : name switch // the middle of each cap
        {
            "Cylinder" or "Flare" or "Coil" or "DoubleHelix" => 2ul,
            "Cone" or "Spike" or "Hemisphere" => 1ul,
            _ => 0ul
        };
        return name is "Cross" or "DoubleHelix" ? places * 2 : places;
    }
}
