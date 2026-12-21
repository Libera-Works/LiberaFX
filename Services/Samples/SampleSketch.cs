using LiberaFx.Services.Bake;

namespace LiberaFx.Services.Samples;

/// <summary>Small pictures for the comment frames of a sample (#358), drawn from the points that the sample really uses.</summary>
internal static class SampleSketch
{
    private const int Width = 320, Height = 240, Edge = 16;

    /// <summary>A line through the points, seen from the front; what is farther away (+Z) is darker.</summary>
    public static byte[] Line(IReadOnlyList<(double X, double Y, double Z)> points, bool closed, double[] colour)
    {
        var path = new List<(double X, double Y, double Z)>();
        for (var i = 0; i < points.Count - (closed ? 0 : 1); i++)
        {
            var (a, b) = (points[i], points[(i + 1) % points.Count]);
            for (var k = 0; k < 24; k++) path.Add((a.X + (b.X - a.X) * k / 24, a.Y + (b.Y - a.Y) * k / 24, a.Z + (b.Z - a.Z) * k / 24));
        }
        return Draw(path, colour, 2);
    }

    public static byte[] Dots(IReadOnlyList<(double X, double Y, double Z)> points, double[] colour) => Draw(points, colour, 2.2);

    private static byte[] Draw(IReadOnlyList<(double X, double Y, double Z)> points, double[] colour, double radius)
    {
        var (left, right) = (points.Min(p => p.X), points.Max(p => p.X));
        var (low, high) = (points.Min(p => p.Y), points.Max(p => p.Y));
        var far = points.Max(p => Math.Abs(p.Z));
        var scale = Math.Min((Width - 2 * Edge) / Math.Max(1e-6, right - left), (Height - 2 * Edge) / Math.Max(1e-6, high - low));
        var cover = new double[Width * Height];
        foreach (var (x, y, z) in points)
        {
            var (cx, cy) = (Width / 2d + (x - (left + right) / 2) * scale, Height / 2d - (y - (low + high) / 2) * scale);
            var light = far > 1e-6 ? .7 - .3 * z / far : 1;
            for (var py = Math.Max(0, (int)(cy - radius - 1)); py <= Math.Min(Height - 1, (int)(cy + radius + 1)); py++)
                for (var px = Math.Max(0, (int)(cx - radius - 1)); px <= Math.Min(Width - 1, (int)(cx + radius + 1)); px++)
                {
                    var distance = Math.Sqrt((px + .5 - cx) * (px + .5 - cx) + (py + .5 - cy) * (py + .5 - cy));
                    ref var pixel = ref cover[py * Width + px];
                    pixel = Math.Max(pixel, light * Math.Clamp(radius + .5 - distance, 0, 1));
                }
        }
        var brightest = colour.Take(3).Max();
        var rgba = new byte[Width * Height * 4];
        for (var i = 0; i < cover.Length; i++)
        {
            for (var c = 0; c < 3; c++) rgba[i * 4 + c] = (byte)Math.Round(255 * Math.Sqrt(colour[c] / brightest));
            rgba[i * 4 + 3] = (byte)Math.Round(255 * cover[i]);
        }
        return PngWriter.Rgba8(Width, Height, rgba);
    }
}
