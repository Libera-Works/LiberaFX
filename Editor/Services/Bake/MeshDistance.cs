namespace LiberaFx.Services.Bake;

/// <summary>
/// Signed distance to a triangle mesh (#111 SDF bake): the nearest triangle through a bounding volume tree, the
/// sign by three skewed rays, of which two must agree, so a small hole or a ray grazing an edge does not flip it. A body whose
/// triangles agree on their direction: inside where the faces turn round the place in sum, so bodies may overlap (#513). Another
/// mesh: inside where the ray crosses an odd number of them.
/// </summary>
internal sealed class MeshDistance
{
    private readonly double[] _v; // 9 doubles a triangle: a, b, c
    private readonly List<Node> _nodes = [];
    private readonly int[] _order;

    private struct Node
    {
        public double MinX, MinY, MinZ, MaxX, MaxY, MaxZ;
        public int Left, Right, First, Count; // a leaf has Count > 0
    }

    private static readonly (double X, double Y, double Z)[] Rays =
    [
        Normalize(1, 0.000173, 0.000291), Normalize(-0.000213, 1, 0.000137), Normalize(0.000119, -0.000247, 1)
    ];

    public MeshDistance(SdfBaker.Mesh mesh)
    {
        _v = new double[mesh.Triangles.Count * 9];
        for (var t = 0; t < mesh.Triangles.Count; ++t)
        {
            var (a, b, c) = mesh.Triangles[t];
            var corners = new[] { mesh.Vertices[a], mesh.Vertices[b], mesh.Vertices[c] };
            for (var k = 0; k < 3; ++k)
            {
                _v[t * 9 + k * 3] = corners[k].X;
                _v[t * 9 + k * 3 + 1] = corners[k].Y;
                _v[t * 9 + k * 3 + 2] = corners[k].Z;
            }
        }
        _order = Enumerable.Range(0, mesh.Triangles.Count).ToArray();
        Build(0, _order.Length);
        Closed = IsClosed();
    }

    /// <summary>The triangles go round one or more bodies, all in the same direction.</summary>
    public bool Closed { get; }

    public double Unsigned(double x, double y, double z)
    {
        return Math.Sqrt(Nearest(x, y, z).Squared);
    }

    // Beside a face of a body, a ray and the one against it count the same turns; beside a sheet, one of them meets it and the other does not.
    // Asked beside up to 256 faces. Edges say less: two neighbours can be divided differently.
    private bool IsClosed()
    {
        const int asked = 256;
        var count = _order.Length;
        if (count == 0) return false;
        var root = _nodes[0];
        var beside = 1e-3 * Math.Max(root.MaxX - root.MinX, Math.Max(root.MaxY - root.MinY, root.MaxZ - root.MinZ));
        var (faces, whole) = (0, 0);
        for (var t = 0; t < count; t += Math.Max(1, count / asked))
        {
            var o = t * 9;
            double e1x = _v[o + 3] - _v[o], e1y = _v[o + 4] - _v[o + 1], e1z = _v[o + 5] - _v[o + 2];
            double e2x = _v[o + 6] - _v[o], e2y = _v[o + 7] - _v[o + 1], e2z = _v[o + 8] - _v[o + 2];
            double nx = e1y * e2z - e1z * e2y, ny = e1z * e2x - e1x * e2z, nz = e1x * e2y - e1y * e2x;
            var length = Math.Sqrt(nx * nx + ny * ny + nz * nz);
            if (!(length > 0)) continue; // a line or a point
            faces++;
            var step = beside / length;
            double x = (_v[o] + _v[o + 3] + _v[o + 6]) / 3 + nx * step, y = (_v[o + 1] + _v[o + 4] + _v[o + 7]) / 3 + ny * step,
                z = (_v[o + 2] + _v[o + 5] + _v[o + 8]) / 3 + nz * step;
            var same = 0;
            foreach (var ray in Rays)
            {
                int crossings = 0, turns = 0, back = 0;
                Cross(0, x, y, z, ray, ref crossings, ref turns);
                Cross(0, x, y, z, (-ray.X, -ray.Y, -ray.Z), ref crossings, ref back);
                if (turns == back) same++;
            }
            if (same == Rays.Length) whole++;
        }
        return faces > 0 && whole >= .9 * faces;
    }

    public double Signed(double x, double y, double z)
    {
        var unsigned = Unsigned(x, y, z);
        var inside = 0;
        foreach (var ray in Rays)
        {
            var (crossings, turns) = (0, 0);
            Cross(0, x, y, z, ray, ref crossings, ref turns);
            if (Closed ? turns != 0 : (crossings & 1) == 1) inside++;
        }
        return inside >= 2 ? -unsigned : unsigned;
    }

    /// <summary>The nearest triangle, and the square of the distance to it.</summary>
    public (double Squared, int Triangle) Nearest(double x, double y, double z)
    {
        var (best, triangle) = (double.PositiveInfinity, 0);
        Nearest(0, x, y, z, ref best, ref triangle);
        return (best, triangle);
    }

    private int Build(int first, int count)
    {
        var node = new Node { Left = -1, Right = -1 };
        double minX = double.PositiveInfinity, minY = minX, minZ = minX, maxX = double.NegativeInfinity, maxY = maxX, maxZ = maxX;
        for (var i = first; i < first + count; ++i)
            for (var k = 0; k < 3; ++k)
            {
                var at = _order[i] * 9 + k * 3;
                minX = Math.Min(minX, _v[at]); maxX = Math.Max(maxX, _v[at]);
                minY = Math.Min(minY, _v[at + 1]); maxY = Math.Max(maxY, _v[at + 1]);
                minZ = Math.Min(minZ, _v[at + 2]); maxZ = Math.Max(maxZ, _v[at + 2]);
            }
        (node.MinX, node.MinY, node.MinZ, node.MaxX, node.MaxY, node.MaxZ) = (minX, minY, minZ, maxX, maxY, maxZ);
        var index = _nodes.Count;
        _nodes.Add(node);
        if (count <= 8)
        {
            node.First = first;
            node.Count = count;
            _nodes[index] = node;
            return index;
        }
        // Split at the median centroid along the longest axis.
        var axis = maxX - minX >= maxY - minY && maxX - minX >= maxZ - minZ ? 0 : maxY - minY >= maxZ - minZ ? 1 : 2;
        Array.Sort(_order, first, count, Comparer<int>.Create((a, b) => Centroid(a, axis).CompareTo(Centroid(b, axis))));
        var half = count / 2;
        node.Left = Build(first, half);
        node.Right = Build(first + half, count - half);
        _nodes[index] = node;
        return index;
    }

    private double Centroid(int triangle, int axis) => _v[triangle * 9 + axis] + _v[triangle * 9 + 3 + axis] + _v[triangle * 9 + 6 + axis];

    private static double BoxDistanceSquared(in Node node, double x, double y, double z)
    {
        var dx = Math.Max(Math.Max(node.MinX - x, 0), x - node.MaxX);
        var dy = Math.Max(Math.Max(node.MinY - y, 0), y - node.MaxY);
        var dz = Math.Max(Math.Max(node.MinZ - z, 0), z - node.MaxZ);
        return dx * dx + dy * dy + dz * dz;
    }

    private void Nearest(int index, double x, double y, double z, ref double best, ref int triangle)
    {
        var node = _nodes[index];
        if (BoxDistanceSquared(node, x, y, z) >= best) return;
        if (node.Count > 0)
        {
            for (var i = node.First; i < node.First + node.Count; ++i)
                if (Squared(Closest(_order[i], x, y, z), x, y, z) is var distance && distance < best) (best, triangle) = (distance, _order[i]);
            return;
        }
        var left = BoxDistanceSquared(_nodes[node.Left], x, y, z);
        var right = BoxDistanceSquared(_nodes[node.Right], x, y, z);
        if (left <= right)
        {
            Nearest(node.Left, x, y, z, ref best, ref triangle);
            Nearest(node.Right, x, y, z, ref best, ref triangle);
        }
        else
        {
            Nearest(node.Right, x, y, z, ref best, ref triangle);
            Nearest(node.Left, x, y, z, ref best, ref triangle);
        }
    }

    // turns: a crossing out of the body counts up, one into it down.
    private void Cross(int index, double x, double y, double z, (double X, double Y, double Z) ray, ref int crossings, ref int turns)
    {
        var node = _nodes[index];
        if (!RayHitsBox(node, x, y, z, ray)) return;
        if (node.Count == 0)
        {
            Cross(node.Left, x, y, z, ray, ref crossings, ref turns);
            Cross(node.Right, x, y, z, ray, ref crossings, ref turns);
            return;
        }
        for (var i = node.First; i < node.First + node.Count; ++i)
        {
            var side = RayHitsTriangle(_order[i], x, y, z, ray);
            if (side == 0) continue;
            crossings++;
            turns += side;
        }
    }

    private static bool RayHitsBox(in Node node, double x, double y, double z, (double X, double Y, double Z) d)
    {
        double low = 0, high = double.PositiveInfinity;
        bool Slab(double origin, double direction, double min, double max)
        {
            if (Math.Abs(direction) < 1e-300) return origin >= min && origin <= max;
            var t0 = (min - origin) / direction;
            var t1 = (max - origin) / direction;
            if (t0 > t1) (t0, t1) = (t1, t0);
            low = Math.Max(low, t0);
            high = Math.Min(high, t1);
            return low <= high;
        }
        return Slab(x, d.X, node.MinX, node.MaxX) && Slab(y, d.Y, node.MinY, node.MaxY) && Slab(z, d.Z, node.MinZ, node.MaxZ);
    }

    // Möller–Trumbore, hits strictly in front of the origin: 1 or -1 by the side that the ray comes from, 0 without a hit.
    private int RayHitsTriangle(int t, double x, double y, double z, (double X, double Y, double Z) d)
    {
        var o = t * 9;
        double e1x = _v[o + 3] - _v[o], e1y = _v[o + 4] - _v[o + 1], e1z = _v[o + 5] - _v[o + 2];
        double e2x = _v[o + 6] - _v[o], e2y = _v[o + 7] - _v[o + 1], e2z = _v[o + 8] - _v[o + 2];
        double px = d.Y * e2z - d.Z * e2y, py = d.Z * e2x - d.X * e2z, pz = d.X * e2y - d.Y * e2x;
        var det = e1x * px + e1y * py + e1z * pz;
        if (Math.Abs(det) < 1e-18) return 0;
        var inv = 1 / det;
        double sx = x - _v[o], sy = y - _v[o + 1], sz = z - _v[o + 2];
        var u = (sx * px + sy * py + sz * pz) * inv;
        if (u < 0 || u > 1) return 0;
        double qx = sy * e1z - sz * e1y, qy = sz * e1x - sx * e1z, qz = sx * e1y - sy * e1x;
        var v = (d.X * qx + d.Y * qy + d.Z * qz) * inv;
        if (v < 0 || u + v > 1) return 0;
        return (e2x * qx + e2y * qy + e2z * qz) * inv > 0 ? Math.Sign(det) : 0;
    }

    private static double Squared((double X, double Y, double Z) place, double x, double y, double z)
    {
        double dx = x - place.X, dy = y - place.Y, dz = z - place.Z;
        return dx * dx + dy * dy + dz * dz;
    }

    /// <summary>The place on a triangle that is nearest to a point (by Voronoi regions).</summary>
    public (double X, double Y, double Z) Closest(int t, double px, double py, double pz)
    {
        var o = t * 9;
        double ax = _v[o], ay = _v[o + 1], az = _v[o + 2];
        double abx = _v[o + 3] - ax, aby = _v[o + 4] - ay, abz = _v[o + 5] - az;
        double acx = _v[o + 6] - ax, acy = _v[o + 7] - ay, acz = _v[o + 8] - az;
        double apx = px - ax, apy = py - ay, apz = pz - az;
        double d1 = abx * apx + aby * apy + abz * apz, d2 = acx * apx + acy * apy + acz * apz;
        double cx, cy, cz;
        if (d1 <= 0 && d2 <= 0) (cx, cy, cz) = (ax, ay, az);
        else
        {
            double bpx = px - _v[o + 3], bpy = py - _v[o + 4], bpz = pz - _v[o + 5];
            double d3 = abx * bpx + aby * bpy + abz * bpz, d4 = acx * bpx + acy * bpy + acz * bpz;
            double cpx = px - _v[o + 6], cpy = py - _v[o + 7], cpz = pz - _v[o + 8];
            double d5 = abx * cpx + aby * cpy + abz * cpz, d6 = acx * cpx + acy * cpy + acz * cpz;
            double vc = d1 * d4 - d3 * d2, vb = d5 * d2 - d1 * d6, va = d3 * d6 - d5 * d4;
            if (d3 >= 0 && d4 <= d3) (cx, cy, cz) = (_v[o + 3], _v[o + 4], _v[o + 5]);
            else if (d6 >= 0 && d5 <= d6) (cx, cy, cz) = (_v[o + 6], _v[o + 7], _v[o + 8]);
            else if (vc <= 0 && d1 >= 0 && d3 <= 0)
            {
                var s = d1 / (d1 - d3);
                (cx, cy, cz) = (ax + abx * s, ay + aby * s, az + abz * s);
            }
            else if (vb <= 0 && d2 >= 0 && d6 <= 0)
            {
                var s = d2 / (d2 - d6);
                (cx, cy, cz) = (ax + acx * s, ay + acy * s, az + acz * s);
            }
            else if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0)
            {
                var s = (d4 - d3) / (d4 - d3 + (d5 - d6));
                (cx, cy, cz) = (_v[o + 3] + (_v[o + 6] - _v[o + 3]) * s, _v[o + 4] + (_v[o + 7] - _v[o + 4]) * s, _v[o + 5] + (_v[o + 8] - _v[o + 5]) * s);
            }
            else
            {
                var denominator = 1 / (va + vb + vc);
                double v = vb * denominator, w = vc * denominator;
                (cx, cy, cz) = (ax + abx * v + acx * w, ay + aby * v + acy * w, az + abz * v + acz * w);
            }
        }
        return (cx, cy, cz);
    }

    private static (double, double, double) Normalize(double x, double y, double z)
    {
        var length = Math.Sqrt(x * x + y * y + z * z);
        return (x / length, y / length, z / length);
    }
}
