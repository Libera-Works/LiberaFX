using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// SDF Field (#111, docs/design/sdf.md): shapes chained through SDF Shape nodes. A grid of distances is one of them: a Point Set (#513), or
// the whole Field when it plays its bake.
public enum WorldFieldSdfForce : byte { Repel = 0, Attract = 1, Flow = 2, None = 3 }
public enum WorldFieldSdfOperation : byte { Union = 0, Subtract = 1, Intersect = 2, SmoothUnion = 3, SmoothSubtract = 4, SmoothIntersect = 5 }
public enum WorldFieldSdfPrimitive : byte { Sphere = 0, Box = 1, Capsule = 2, Torus = 3, Plane = 4, Grid = 5 }

/// <summary>One shape in the Field's local space; Rotation is a unit quaternion (x, y, z, w).</summary>
public sealed record WorldFieldSdfShape(WorldFieldSdfOperation Operation, WorldFieldSdfPrimitive Primitive, double Smooth,
    (double X, double Y, double Z) Center, (double X, double Y, double Z, double W) Rotation, (double X, double Y, double Z) Size)
{
    public IReadOnlyList<WorldFieldLiveNumber> Live { get; init; } = [];
    /// <summary>Grid: an LFBK Sdf (one channel, cubic cells).</summary>
    public byte[]? Grid { get; init; }
    /// <summary>Grid: the Point Set that it is made of (PointSetDistances.Resolve).</summary>
    public WorldFieldSdfPoints? Points { get; init; }
}

public sealed record WorldFieldSdf(WorldFieldSdfForce Force, double Hover, IReadOnlyList<WorldFieldSdfShape> Shapes);

public sealed partial record WorldFieldTable
{
    public const string SdfKind = "WorldFieldSdf";
    public const string SdfShapeKind = "WorldFieldSdfShape";
    public const int MaxSdfShapes = 32;
    /// <summary>Of one grid along an axis, and of all grids of a Field (Core kLbMaxSdfAxisCells, kLbMaxSdfCells).</summary>
    public const int MaxSdfAxisCells = 256, MaxSdfCells = 262144;

    private static WorldFieldDefinition ReadSdf(GraphNodeSnapshot node, string name, double strength, (double, double, double) offset)
    {
        var source = Choice(node, "source", 1, name, "Source must be 0 (shapes) or 1 (baked)");
        var force = Choice(node, "forceMode", 3, name, "Force mode must be 0 (repel), 1 (attract), 2 (flow) or 3 (none)");
        var radius = Number(node, "radius", 1);
        if (!(radius > 0) || !double.IsFinite(radius) || radius > 1e6) throw new InvalidDataException($"Field '{name}' Radius must be more than 0 and at most 1000000.");
        var hover = Number(node, "hover", 0);
        if (!(Math.Abs(hover) <= 1e6)) throw new InvalidDataException($"Field '{name}' Hover must be -1000000 to 1000000 metres.");
        var direction = Vector(node, "direction", (1, 0, 0));
        if (force == 2 && direction is (0, 0, 0)) throw new InvalidDataException($"Field '{name}' Flow direction must not be zero.");
        if (Math.Max(Math.Abs(direction.Item1), Math.Max(Math.Abs(direction.Item2), Math.Abs(direction.Item3))) > 1e6)
            throw new InvalidDataException($"Field '{name}' Flow direction is out of range.");
        var baked = source == 1 ? BakedSdf(node, name) : null;
        // Shapes are resolved from the wires once every row exists (ResolveSdfShapes).
        return Row(name, WorldFieldKind.Sdf, radius, strength, offset) with
        {
            Direction = direction,
            Sdf = new WorldFieldSdf((WorldFieldSdfForce)force, hover, baked is null ? [] :
                [new(WorldFieldSdfOperation.Union, WorldFieldSdfPrimitive.Grid, 0, (0, 0, 0), (0, 0, 0, 1), (0, 0, 0)) { Grid = baked }])
        };
    }

    // The node's hidden bakedData (base64 LFBK): a one-channel Sdf grid, cubic cells.
    private static byte[] BakedSdf(GraphNodeSnapshot node, string name)
    {
        var text = node.Parameters?.FirstOrDefault(item => item.Id == "bakedData")?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString() : null;
        if (string.IsNullOrEmpty(text))
            throw new InvalidDataException($"SDF Field '{name}' plays baked data but has none. Press Bake SDF first, or set Source to Shapes.");
        byte[] bytes;
        try { bytes = Convert.FromBase64String(text); }
        catch (FormatException) { throw new InvalidDataException($"SDF Field '{name}' has damaged baked data."); }
        var h = Services.Bake.BakeFile.Read(bytes).Header;
        var cell = h.BoxSize[0] / h.Dims[0];
        if (h.Kind != Services.Bake.BakeFile.BakeKind.Sdf || h.Channels != 1 || h.Frames != 1 || h.Dims.Any(axis => axis > MaxSdfAxisCells) || h.CellsPerFrame > MaxSdfCells || !(cell > 0) ||
            Enumerable.Range(0, 3).Any(k => Math.Abs(h.BoxSize[k] / h.Dims[k] - cell) > cell * 1e-6))
            throw new InvalidDataException($"SDF Field '{name}': the baked data must be a one-channel SDF grid with cubic cells, at most {MaxSdfAxisCells} a side and {MaxSdfCells} in all." + LimitRegistry.Cite("sdf-grid-cells"));
        return bytes;
    }

    /// <summary>The SDF Shape chain wired into an SDF Field's Shapes, first shape first.</summary>
    public static IReadOnlyList<WorldFieldSdfShape> SdfShapes(GraphSnapshot graph, Guid sdfNode, string name)
    {
        var nodes = graph.Nodes.ToDictionary(node => node.Id);
        var chain = new List<GraphNodeSnapshot>();
        var visited = new HashSet<Guid>();
        Guid? Input(Guid node, string port) =>
            graph.Connections.FirstOrDefault(edge => edge.TargetNodeId == node && edge.TargetPortId == port)?.SourceNodeId;
        for (var at = Input(sdfNode, "shapes"); at is { } id; at = Input(id, "previous"))
        {
            if (!nodes.TryGetValue(id, out var shape) || shape.Kind.Value != SdfShapeKind)
                throw new InvalidDataException($"SDF Field '{name}': its Shapes chain reaches a node that is not an SDF Shape.");
            if (!visited.Add(id)) throw new InvalidDataException($"SDF Field '{name}': its SDF Shape chain loops. Remove the loop.");
            chain.Add(shape);
            if (chain.Count > MaxSdfShapes) throw new InvalidDataException($"SDF Field '{name}' has more than {MaxSdfShapes} shapes.");
        }
        chain.Reverse();
        return chain.Select(shape => ReadSdfShape(shape, name)).ToArray();
    }

    private static WorldFieldSdfShape ReadSdfShape(GraphNodeSnapshot node, string name)
    {
        var primitive = Choice(node, "primitive", 5, name, "SDF Shape must be 0 (sphere), 1 (box), 2 (capsule), 3 (torus), 4 (plane) or 5 (Point Set)");
        var operation = Choice(node, "operation", 5, name, "SDF Shape Operation must be 0 to 5");
        var smooth = Number(node, "smooth", 0.25);
        if (!(smooth >= 0 && smooth <= 1e6)) throw new InvalidDataException($"SDF Field '{name}': Smooth must be 0 to 1000000 metres.");
        var center = Vector(node, "center");
        var rotation = Vector(node, "rotation");
        var size = Vector(node, "size", (0.5, 0.5, 0.5));
        foreach (var value in new[] { center.Item1, center.Item2, center.Item3, rotation.Item1, rotation.Item2, rotation.Item3 })
            if (!(Math.Abs(value) <= 1e6)) throw new InvalidDataException($"SDF Field '{name}': a shape's Centre or Rotation is out of range.");
        foreach (var value in new[] { size.Item1, size.Item2, size.Item3 })
            if (!(value >= 0 && value <= 1e6)) throw new InvalidDataException($"SDF Field '{name}': a shape's Size must be 0 to 1000000.");
        return new WorldFieldSdfShape((WorldFieldSdfOperation)operation, (WorldFieldSdfPrimitive)primitive, smooth, center,
            Quaternion(rotation.Item1, rotation.Item2, rotation.Item3), size)
        {
            // A Point Set has the size that it has.
            Live = primitive == (int)WorldFieldSdfPrimitive.Grid ? [.. Wired(node).Where(live => live.Number != WorldFieldNumber.ShapeSize)] : Wired(node),
            Points = primitive == (int)WorldFieldSdfPrimitive.Grid ? ReadSdfPoints(node, name) : null
        };
    }

    private static WorldFieldSdfPoints ReadSdfPoints(GraphNodeSnapshot node, string name)
    {
        var points = Text(node, "pointSet").Trim();
        if (points.Length == 0) throw new InvalidDataException($"SDF Field '{name}': choose the Point Set of its SDF Shape '{node.Name}'.");
        var cells = Number(node, "cells", 0);
        if (cells != 0 && !(cells >= 8 && cells <= MaxSdfAxisCells - 2 * Services.Bake.SdfBaker.MarginCells))
            throw new InvalidDataException($"SDF Field '{name}': Cells must be 8 to {MaxSdfAxisCells - 2 * Services.Bake.SdfBaker.MarginCells}, or 0 for the cells that fit the shape.");
        var thickness = Number(node, "thickness", 0.05);
        if (!(thickness >= 0 && thickness <= 1e6)) throw new InvalidDataException($"SDF Field '{name}': Thickness must be 0 to 1000000 metres.");
        return new(points, (int)Math.Round(cells), thickness);
    }

    /// <summary>Euler degrees (X, then Y, then Z, about the fixed axes) as a unit quaternion (x, y, z, w).</summary>
    public static (double X, double Y, double Z, double W) Quaternion(double xDegrees, double yDegrees, double zDegrees)
    {
        double Half(double degrees) => degrees * Math.PI / 360;
        var (sx, cx) = Math.SinCos(Half(xDegrees));
        var (sy, cy) = Math.SinCos(Half(yDegrees));
        var (sz, cz) = Math.SinCos(Half(zDegrees));
        // q = qz × qy × qx
        return (cz * cy * sx - sz * sy * cx, cz * sy * cx + sz * cy * sx, sz * cy * cx - cz * sy * sx, cz * cy * cx + sz * sy * sx);
    }

    private static WorldFieldDefinition ResolveSdfShapes(GraphSnapshot graph, WorldFieldDefinition field, Guid node)
    {
        var sdf = field.Sdf!;
        if (sdf.Shapes.Count > 0) return field; // it plays its bake
        var shapes = SdfShapes(graph, node, field.Name);
        if (shapes.Count == 0) throw new InvalidDataException($"SDF Field '{field.Name}' needs an SDF Shape wired to Shapes (or Source set to Baked).");
        return field with { Sdf = sdf with { Shapes = shapes } };
    }

    // v11 tail for SDF (LbCpuParticlePackage.cpp readFieldKind; docs/design/sdf.md §3).
    private static void WriteSdf(BinaryWriter writer, WorldFieldSdf sdf)
    {
        writer.Write((byte)sdf.Force);
        writer.Write(sdf.Hover);
        writer.Write((uint)sdf.Shapes.Count);
        foreach (var shape in sdf.Shapes)
        {
            writer.Write((byte)shape.Operation);
            writer.Write((byte)shape.Primitive);
            writer.Write(shape.Smooth);
            writer.Write(shape.Center.X);
            writer.Write(shape.Center.Y);
            writer.Write(shape.Center.Z);
            writer.Write(shape.Rotation.X);
            writer.Write(shape.Rotation.Y);
            writer.Write(shape.Rotation.Z);
            writer.Write(shape.Rotation.W);
            writer.Write(shape.Size.X);
            writer.Write(shape.Size.Y);
            writer.Write(shape.Size.Z);
            if (shape.Primitive != WorldFieldSdfPrimitive.Grid) continue;
            var grid = shape.Grid ?? throw new InvalidOperationException($"The distances of the Point Set '{shape.Points?.Name}' were not made.");
            writer.Write((uint)grid.Length);
            writer.Write(grid);
        }
    }
}
