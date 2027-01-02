using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Native;

namespace LiberaFx.Converter.Cpu;

/// <summary>The Point Set of an SDF Shape: its name, the cells along its longest side (0: chosen here) and the thickness of what has no inside.</summary>
public sealed record WorldFieldSdfPoints(string Name, int Cells, double Thickness);

/// <summary>
/// #513 (docs/design/shape-fields.md): the distances of a Point Set that is a shape of an SDF Field. They are made here, once, of the points and
/// triangles that Core builds for the set; the effect only reads them.
/// </summary>
internal static class PointSetDistances
{
    private const int MaximumKept = 32;
    private static readonly Dictionary<string, byte[]> Kept = new(StringComparer.Ordinal);
    private static int _made;
    /// <summary>How many grids were really made, for tests.</summary>
    internal static int Made => Volatile.Read(ref _made);

    /// <summary>The table with the grids of its Point Set shapes. <paramref name="scope"/>: the effect that owns both tables.</summary>
    public static WorldFieldTable Resolve(WorldFieldTable fields, PointSetTable sets, GraphSnapshot scope)
    {
        if (!fields.Fields.Any(field => field.Sdf?.Shapes.Any(shape => shape is { Points: not null, Grid: null }) == true)) return fields;
        return fields with { Fields = [.. fields.Fields.Select(field => field.Sdf is not { } sdf ? field : field with { Sdf = Resolve(field.Name, sdf, sets, scope) })] };
    }

    private static WorldFieldSdf Resolve(string field, WorldFieldSdf sdf, PointSetTable sets, GraphSnapshot scope)
    {
        var shapes = sdf.Shapes.Select(shape => shape is { Points: { } points, Grid: null } ? shape with { Grid = Of(field, points, sets, scope) } : shape).ToArray();
        var cells = shapes.Where(shape => shape.Grid is not null).Sum(shape => BakeFile.Read(shape.Grid!).Header.CellsPerFrame);
        if (cells > WorldFieldTable.MaxSdfCells)
            throw new InvalidDataException($"SDF Field '{field}': its Point Set shapes have {cells} cells, and {WorldFieldTable.MaxSdfCells} is the most. Lower Cells on the SDF Shapes, or set it to 0." +
                LimitRegistry.Cite("sdf-grid-cells"));
        return sdf with { Shapes = shapes };
    }

    private static byte[] Of(string field, WorldFieldSdfPoints points, PointSetTable sets, GraphSnapshot scope)
    {
        var index = sets.Sets.Select((set, at) => (set, at)).Where(item => item.set.Name == points.Name).Select(item => item.at).DefaultIfEmpty(-1).First();
        if (index < 0)
            throw new InvalidDataException($"SDF Field '{field}': an SDF Shape names the Point Set '{points.Name}', which is not in the Attribute Graph of this effect.");
        RequireStill(field, index, sets);
        var table = CpuParticleCompilation.PointSetAlone(sets, index, scope, out var own);
        var key = Convert.ToHexString(SHA256.HashData([.. table, .. Encoding.UTF8.GetBytes(FormattableString.Invariant($"|{own}|{points.Cells}|{points.Thickness:R}"))]));
        lock (Kept)
            if (Kept.TryGetValue(key, out var known)) return known;
        var mesh = Read(field, points.Name, table, own);
        var grid = SdfBaker.BakeSurface(mesh, points.Cells, points.Thickness, Convert.FromHexString(key));
        Interlocked.Increment(ref _made);
        lock (Kept)
        {
            if (Kept.Count >= MaximumKept) Kept.Clear();
            Kept[key] = grid;
        }
        return grid;
    }

    // The set and all that it reads must be known now and stay as they are.
    private static void RequireStill(string field, int index, PointSetTable sets)
    {
        var open = new Stack<int>([index]);
        var seen = new HashSet<int>();
        while (open.TryPop(out var at))
        {
            if (!seen.Add(at)) continue;
            var set = sets.Sets[at];
            var why = set switch
            {
                { EngineMesh: not null } => "is a model of the engine, which is not known here. Use Bake from mesh file on the SDF Field",
                { CurveSlot: not null } => "is a curve of the level, which is not known here. Use a Derived Field on the curve",
                { PointSlot: not null } or { Shared: not null } or { Bones: not null } => "gets its points from the game while it plays. Collect them with a Field",
                { ParticleSystem: not null } or { Spray: not null } => "is made of particles. Use a Particle Field",
                { TopologyRoute: not null } or { Topology: not null } or { BrokenOf: >= 0 } => "is made of lines that change while playing. Use a Derived Field on the topology",
                { Changes: true } or { Constraint: not null } =>
                    "changes its shape while playing, and its distances are made once. Let it stand still: to move or turn it as a whole, wire Centre or Rotation of the SDF Shape",
                _ => null
            };
            if (why is not null)
                throw new InvalidDataException($"SDF Field '{field}': the Point Set '{set.Name}' {why}.");
            foreach (var read in set.ModelReads) open.Push(read);
        }
    }

    private static SdfBaker.Mesh Read(string field, string name, byte[] table, int index)
    {
        var read = CoreLibrary.Function<ReadTable>("libera_point_set_table_read");
        var status = read(table, (ulong)table.Length, (uint)index, null, 0, out var floats, null, 0, out var count, out _);
        if (status is not (0 or 4 /* InsufficientWork: how much there is */))
            throw new InvalidDataException($"SDF Field '{field}': the Point Set '{name}' cannot be built (native result {status}).");
        if (floats == 0) throw new InvalidDataException($"SDF Field '{field}': the Point Set '{name}' has no points, so there is nothing to hit.");
        var points = new float[floats];
        var indices = new uint[count];
        status = read(table, (ulong)table.Length, (uint)index, points, floats, out floats, indices, count, out count, out var primitive);
        if (status != 0) throw new InvalidDataException($"SDF Field '{field}': the Point Set '{name}' cannot be built (native result {status}).");
        var vertices = new (double, double, double)[points.Length / BakeFile.PointChannels];
        for (var at = 0; at < vertices.Length; at++)
            vertices[at] = (points[at * BakeFile.PointChannels], points[at * BakeFile.PointChannels + 1], points[at * BakeFile.PointChannels + 2]);
        // A line is a triangle with two equal corners, a point one with three.
        var triangles = (BakeFile.Primitive)primitive switch
        {
            BakeFile.Primitive.Triangles => indices.Chunk(3).Select(corner => ((int)corner[0], (int)corner[1], (int)corner[2])),
            BakeFile.Primitive.Lines => indices.Chunk(2).Select(end => ((int)end[0], (int)end[1], (int)end[1])),
            _ => Enumerable.Range(0, vertices.Length).Select(at => (at, at, at))
        };
        return new(vertices, [.. triangles]);
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int ReadTable(byte[] table, ulong tableBytes, uint index, [Out] float[]? points, ulong pointCapacity, out ulong pointFloats,
        [Out] uint[]? indices, ulong indexCapacity, out ulong indexCount, out uint primitive);
}
