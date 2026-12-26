using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Procedural;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Procedural;

public sealed class ProceduralMeshPreviewView : Control
{
    private const int CheckerSize = 256;
    private static readonly uint[] CheckerTexture = BuildCheckerTexture();
    private ProceduralMeshPreviewFrame? _mesh;
    private EffectOrbit _orbit = new();
    private Point? _drag, _press;
    private WriteableBitmap? _bitmap;
    // The last frame's projection and per-pixel triangle ids, for picking.
    private float[] _sx = [], _sy = [];
    private int[] _triangleIds = [];
    private int _pickWidth;
    private IReadOnlySet<int> _highlightPoints = new HashSet<int>(), _highlightPrimitives = new HashSet<int>();

    internal void Show(ProceduralMeshPreviewFrame? mesh) { _mesh = mesh; InvalidateVisual(); }

    // The Point Set viewer: draw points as dots, and mark the selected points and triangles.
    public bool ShowPoints { get; set; }
    /// <summary>The mark that tells which way is up.</summary>
    public bool ShowAxis { get; set; } = true;
    /// <summary>Starts at the front of the mesh, for a model that shows its face there. Otherwise the picture looks along +Z, as text is read.</summary>
    public bool FromFront { init => _orbit = new(front: value); }
    /// <summary>The names of right, up and front: with them, arrows and a box of 1 m stand under the mesh, and the picture has room for the box.</summary>
    public (string Right, string Up, string Front)? Reference { get; set; }
    public void Highlight(IReadOnlySet<int> points, IReadOnlySet<int> primitives)
    {
        _highlightPoints = points; _highlightPrimitives = primitives; InvalidateVisual();
    }

    // A click (no drag) on the mesh: the triangle under the cursor and its nearest corner, or -1.
    public event Action<int, int>? Picked;
    public ProceduralMeshPreviewView() { ClipToBounds = true; Cursor = new Cursor(StandardCursorType.SizeAll); }

    private static uint[] BuildCheckerTexture()
    {
        var tex = new uint[CheckerSize * CheckerSize];
        const int cells = 8;
        const int cellPx = CheckerSize / cells;
        const uint light = 0xFFB8C4E0;
        const uint dark = 0xFF3D4B6B;
        const uint grid = 0xFF6B7BA0;
        const uint arrow = 0xFFF2F6FF;
        for (var y = 0; y < CheckerSize; y++)
        {
            var cy = y / cellPx;
            var ly = y % cellPx;
            for (var x = 0; x < CheckerSize; x++)
            {
                var cx = x / cellPx;
                var lx = x % cellPx;
                if (lx == 0 || ly == 0)
                {
                    tex[y * CheckerSize + x] = grid;
                    continue;
                }
                var c = ((cx + cy) & 1) == 0 ? light : dark;
                // Draw a crisp right-pointing UV arrow (→) in the center of each tile.
                var midY = cellPx / 2;
                var shaft = ly == midY && lx >= 6 && lx <= cellPx - 7;
                var head = lx >= cellPx - 11 && lx <= cellPx - 7 &&
                    Math.Abs(ly - midY) == (cellPx - 7 - lx);
                tex[y * CheckerSize + x] = (shaft || head) ? arrow : c;
            }
        }
        return tex;
    }

    public override void Render(DrawingContext context)
    {
        base.Render(context);
        context.FillRectangle(Brushes.Transparent, new Rect(Bounds.Size));
        if (_mesh is not { Positions.Length: > 0 } mesh) return;

        var width = Math.Max(1, (int)Math.Ceiling(Bounds.Width));
        var height = Math.Max(1, (int)Math.Ceiling(Bounds.Height));
        if (_bitmap is null || _bitmap.PixelSize.Width != width || _bitmap.PixelSize.Height != height)
        {
            _bitmap?.Dispose();
            _bitmap = new WriteableBitmap(new PixelSize(width, height), new Vector(96, 96),
                PixelFormat.Bgra8888, AlphaFormat.Premul);
        }

        var vertexCount = mesh.Positions.Length / 3;
        var min = new[] { double.PositiveInfinity, double.PositiveInfinity, double.PositiveInfinity };
        var max = new[] { double.NegativeInfinity, double.NegativeInfinity, double.NegativeInfinity };
        for (var i = 0; i < mesh.Positions.Length; i++)
        {
            min[i % 3] = Math.Min(min[i % 3], mesh.Positions[i]);
            max[i % 3] = Math.Max(max[i % 3], mesh.Positions[i]);
        }
        // The box stands on the ground under the middle of the mesh, wherever that is: a scan can lie far from its zero.
        var foot = new[] { (min[0] + max[0]) / 2, min[1], (min[2] + max[2]) / 2 };
        if (Reference is not null)
            for (var lane = 0; lane < 3; lane++)
            {
                min[lane] = Math.Min(min[lane], foot[lane] - (lane == 1 ? 0 : .5));
                max[lane] = Math.Max(max[lane], foot[lane] + (lane == 1 ? 1 : .5));
            }
        var centerX = (min[0] + max[0]) / 2;
        var centerY = (min[1] + max[1]) / 2;
        var centerZ = (min[2] + max[2]) / 2;
        // The sphere around the vertices, not around the box: a ring or a ball does not reach the corners of its box. It
        // does not change while the model turns.
        double Reach(double x, double y, double z) => (x - centerX) * (x - centerX) + (y - centerY) * (y - centerY) + (z - centerZ) * (z - centerZ);
        var reach = 0d;
        for (var i = 0; i + 2 < mesh.Positions.Length; i += 3) reach = Math.Max(reach, Reach(mesh.Positions[i], mesh.Positions[i + 1], mesh.Positions[i + 2]));
        if (Reference is not null)
            for (var corner = 0; corner < 8; corner++) reach = Math.Max(reach, Reach(foot[0] - .5 + (corner & 1), foot[1] + (corner >> 1 & 1), foot[2] - .5 + (corner >> 2)));
        var radius = Math.Max(.001, Math.Sqrt(reach));
        var scale = Math.Min(width, height) * .46 / radius * _orbit.Zoom;

        var sx = new float[vertexCount];
        var sy = new float[vertexCount];
        var sz = new float[vertexCount];
        for (var v = 0; v < vertexCount; v++)
        {
            var i = v * 3;
            var (right, up, near) = _orbit.Project(mesh.Positions[i] - centerX, mesh.Positions[i + 1] - centerY, mesh.Positions[i + 2] - centerZ);
            sx[v] = (float)(width * 0.5 + right * scale);
            sy[v] = (float)(height * 0.5 - up * scale);
            sz[v] = (float)near;
        }

        var pixels = new uint[width * height];
        var zbuf = new float[width * height];
        Array.Fill(zbuf, float.NegativeInfinity);
        var triangleIds = new int[width * height];
        Array.Fill(triangleIds, -1);
        var hasUv = mesh.Uvs.Length >= vertexCount * 2;

        static float Edge(float ax, float ay, float bx, float by, float cx, float cy) =>
            (cx - ax) * (by - ay) - (cy - ay) * (bx - ax);

        for (var i = 0; i + 2 < mesh.Indices.Length; i += 3)
        {
            var a = mesh.Indices[i];
            var b = mesh.Indices[i + 1];
            var c = mesh.Indices[i + 2];
            if (a < 0 || b < 0 || c < 0 || Math.Max(a, Math.Max(b, c)) >= vertexCount) continue;

            var ax = sx[a]; var ay = sy[a]; var az = sz[a];
            var bx = sx[b]; var by = sy[b]; var bz = sz[b];
            var cx = sx[c]; var cy = sy[c]; var cz = sz[c];
            var area = Edge(ax, ay, bx, by, cx, cy);
            if (MathF.Abs(area) < 1e-4f) continue;

            var minX = Math.Max(0, (int)MathF.Floor(MathF.Min(ax, MathF.Min(bx, cx))));
            var maxX = Math.Min(width - 1, (int)MathF.Ceiling(MathF.Max(ax, MathF.Max(bx, cx))));
            var minY = Math.Max(0, (int)MathF.Floor(MathF.Min(ay, MathF.Min(by, cy))));
            var maxY = Math.Min(height - 1, (int)MathF.Ceiling(MathF.Max(ay, MathF.Max(by, cy))));
            var invArea = 1f / area;

            var au = hasUv ? mesh.Uvs[a * 2] : 0f;
            var av = hasUv ? mesh.Uvs[a * 2 + 1] : 0f;
            var bu = hasUv ? mesh.Uvs[b * 2] : 0f;
            var bv = hasUv ? mesh.Uvs[b * 2 + 1] : 0f;
            var cu = hasUv ? mesh.Uvs[c * 2] : 0f;
            var cv = hasUv ? mesh.Uvs[c * 2 + 1] : 0f;

            for (var py = minY; py <= maxY; py++)
            {
                var ySample = py + 0.5f;
                for (var px = minX; px <= maxX; px++)
                {
                    var xSample = px + 0.5f;
                    var w0 = Edge(bx, by, cx, cy, xSample, ySample) * invArea;
                    var w1 = Edge(cx, cy, ax, ay, xSample, ySample) * invArea;
                    var w2 = 1f - w0 - w1;
                    if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;

                    var z = w0 * az + w1 * bz + w2 * cz;
                    var idx = py * width + px;
                    if (z <= zbuf[idx]) continue;
                    zbuf[idx] = z;
                    triangleIds[idx] = i / 3;

                    var u = w0 * au + w1 * bu + w2 * cu;
                    var v = w0 * av + w1 * bv + w2 * cv;
                    var tx = ((int)MathF.Floor((u - MathF.Floor(u)) * CheckerSize)) & (CheckerSize - 1);
                    var ty = ((int)MathF.Floor((v - MathF.Floor(v)) * CheckerSize)) & (CheckerSize - 1);
                    var texel = CheckerTexture[ty * CheckerSize + tx];
                    pixels[idx] = _highlightPrimitives.Contains(i / 3) ? Tint(texel) : texel;
                }
            }
        }

        using (var locked = _bitmap.Lock())
        {
            System.Runtime.InteropServices.Marshal.Copy(
                Array.ConvertAll(pixels, u => unchecked((int)u)), 0, locked.Address, pixels.Length);
        }
        context.DrawImage(_bitmap, new Rect(0, 0, width, height));

        // Subtle wireframe overlay so mesh topology stays clear over the UV checkerboard.
        var geometry = new StreamGeometry();
        using (var stream = geometry.Open())
        {
            var stride = Math.Max(1, (mesh.Indices.Length / 3 + 4095) / 4096) * 3;
            for (var i = 0; i + 2 < mesh.Indices.Length; i += stride)
            {
                var a = mesh.Indices[i]; var b = mesh.Indices[i + 1]; var c = mesh.Indices[i + 2];
                if (a < 0 || b < 0 || c < 0 || Math.Max(a, Math.Max(b, c)) >= vertexCount) continue;
                stream.BeginFigure(new Point(sx[a], sy[a]), false);
                stream.LineTo(new Point(sx[b], sy[b]));
                stream.LineTo(new Point(sx[c], sy[c]));
                stream.EndFigure(true);
            }
        }
        context.DrawGeometry(null, new Pen(new SolidColorBrush(Color.FromArgb(45, 255, 255, 255)), .6), geometry);
        _sx = sx; _sy = sy; _triangleIds = triangleIds; _pickWidth = width;
        if (ShowPoints)
        {
            var stride = Math.Max(1, vertexCount / 20000);
            var dot = new SolidColorBrush(Color.FromArgb(150, 230, 240, 255));
            for (var v = 0; v < vertexCount; v += stride)
                context.FillRectangle(dot, new Rect(sx[v] - 1.5, sy[v] - 1.5, 3, 3));
        }
        var accent = new SolidColorBrush(Color.FromRgb(255, 176, 32));
        foreach (var v in _highlightPoints)
            if (v >= 0 && v < vertexCount)
                context.DrawEllipse(accent, new Pen(Brushes.Black, 1), new Point(sx[v], sy[v]), 4.5, 4.5);
        if (Reference is { } names) DrawReference(names);
        if (!ShowAxis) return;
        var font = new Typeface("Arial");
        context.DrawText(new FormattedText("Y ↑", System.Globalization.CultureInfo.InvariantCulture,
            FlowDirection.LeftToRight, font, 11, Brushes.LightGreen), new Point(6, 6));

        Point Project(double x, double y, double z)
        {
            var (right, up, _) = _orbit.Project(x - centerX, y - centerY, z - centerZ);
            return new(width * .5 + right * scale, height * .5 - up * scale);
        }

        void DrawReference((string Right, string Up, string Front) reference)
        {
            var box = new Pen(new SolidColorBrush(Color.FromArgb(200, 255, 176, 32)), 1.2, new DashStyle([4, 3], 0));
            Point Corner(int corner) => Project(foot[0] - .5 + (corner & 1), foot[1] + (corner >> 1 & 1), foot[2] - .5 + (corner >> 2));
            for (var corner = 0; corner < 8; corner++)
                for (var bit = 1; bit < 8; bit <<= 1)
                    if ((corner & bit) == 0) context.DrawLine(box, Corner(corner), Corner(corner | bit));
            var length = radius * .9;
            foreach (var (name, lane, brush) in new[] { (reference.Right, 0, Brushes.Tomato), (reference.Up, 1, Brushes.LightGreen), (reference.Front, 2, Brushes.DeepSkyBlue) })
            {
                var (from, to) = (Project(foot[0], foot[1], foot[2]), Project(foot[0] + (lane == 0 ? length : 0), foot[1] + (lane == 1 ? length : 0), foot[2] + (lane == 2 ? length : 0)));
                context.DrawLine(new Pen(brush, 2), from, to);
                context.DrawEllipse(brush, null, to, 3.5, 3.5);
                context.DrawText(new FormattedText(name, System.Globalization.CultureInfo.CurrentUICulture, FlowDirection.LeftToRight, Typeface.Default, 12, brush), to + new Vector(6, -8));
            }
        }
    }

    private static uint Tint(uint texel)
    {
        uint Mix(int shift, uint target) => (((texel >> shift) & 0xFF) + target * 3) / 4 << shift;
        return 0xFF000000 | Mix(16, 255) | Mix(8, 176) | Mix(0, 32);
    }

    // The triangle under (x, y) and the corner nearest to it on screen.
    public (int Triangle, int Point) Pick(Point position)
    {
        var x = (int)position.X; var y = (int)position.Y;
        if (_mesh is null || _pickWidth == 0 || x < 0 || y < 0 || x >= _pickWidth || y * _pickWidth + x >= _triangleIds.Length)
            return (-1, -1);
        var triangle = _triangleIds[y * _pickWidth + x];
        if (triangle < 0) return (-1, -1);
        var best = -1; var bestDistance = double.MaxValue;
        for (var corner = 0; corner < 3; corner++)
        {
            var v = _mesh.Indices[triangle * 3 + corner];
            var distance = Math.Pow(_sx[v] - position.X, 2) + Math.Pow(_sy[v] - position.Y, 2);
            if (distance < bestDistance) { bestDistance = distance; best = v; }
        }
        return (triangle, best);
    }

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        base.OnPointerPressed(e);
        if (!e.GetCurrentPoint(this).Properties.IsLeftButtonPressed) return;
        _drag = _press = e.GetPosition(this); e.Pointer.Capture(this); e.Handled = true;
    }

    protected override void OnPointerMoved(PointerEventArgs e)
    {
        base.OnPointerMoved(e);
        if (_drag is not { } last) return;
        var current = e.GetPosition(this); var delta = current - last; _drag = current;
        _orbit.Drag(delta); InvalidateVisual();
    }

    protected override void OnPointerReleased(PointerReleasedEventArgs e)
    {
        base.OnPointerReleased(e);
        if (_drag is null) return;
        var position = e.GetPosition(this);
        if (_press is { } press && Math.Abs(position.X - press.X) + Math.Abs(position.Y - press.Y) < 4 && Picked is { } picked)
        {
            var (triangle, point) = Pick(position);
            picked(triangle, point);
        }
        _drag = _press = null; e.Pointer.Capture(null); e.Handled = true;
    }

    protected override void OnPointerWheelChanged(PointerWheelEventArgs e)
    {
        base.OnPointerWheelChanged(e);
        _orbit.Wheel(e.Delta.Y); InvalidateVisual(); e.Handled = true;
    }
}
