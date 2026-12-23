using System.Globalization;
using System.Runtime.InteropServices;

namespace LiberaFx.Services.PointSets.Files;

/// <summary>
/// Reads a Wavefront OBJ: v (also with a colour), vt, vn, f, l. <see cref="FaceCut"/> cuts faces with more than three corners.
/// Groups, objects and materials do not change where a point is, so they are skipped.
/// </summary>
public static class ObjFile
{
    public static PointFileData Read(ReadOnlySpan<byte> bytes) => new Reader().Read(bytes);

    private sealed class Reader
    {
        private readonly List<double> _positions = [];
        private readonly List<float> _colors = [], _uvs = [], _normals = [];
        private bool _colored;
        private readonly List<int> _triangles = [], _lines = [];
        private readonly List<FaceCut.Fan> _fans = [];
        // The points that faces and lines use: a vertex of the file with one UV and one normal.
        private readonly Dictionary<(int V, int T, int N), int> _faceIds = [], _lineIds = [];
        private readonly List<(int V, int T, int N)> _facePoints = [], _linePoints = [];
        private readonly SortedSet<string> _unread = new(StringComparer.Ordinal);
        private int _line;

        public PointFileData Read(ReadOnlySpan<byte> bytes)
        {
            var at = bytes.StartsWith("\uFEFF"u8) ? 3 : 0;
            while (at < bytes.Length)
            {
                var line = NextLine(bytes, ref at);
                var key = Token(ref line);
                if (key.Length == 0) continue;
                if (key.SequenceEqual("v"u8)) Vertex(line);
                else if (key.SequenceEqual("vt"u8)) TextureVertex(line);
                else if (key.SequenceEqual("vn"u8)) Normal(line);
                else if (key.SequenceEqual("f"u8)) Face(line);
                else if (key.SequenceEqual("l"u8)) Polyline(line);
                else if (key.SequenceEqual("curv"u8)) _unread.Add("curv");
                else if (key.SequenceEqual("surf"u8)) _unread.Add("surf");
            }
            return Finish();
        }

        // One line of the file; a backslash at its end joins the next one.
        private ReadOnlySpan<byte> NextLine(ReadOnlySpan<byte> bytes, ref int at)
        {
            var start = at;
            var joined = false;
            while (true)
            {
                _line++;
                var length = bytes[at..].IndexOf((byte)'\n');
                var end = length < 0 ? bytes.Length : at + length;
                var line = bytes[at..end].TrimEnd((byte)'\r');
                at = Math.Min(bytes.Length, end + 1);
                if (line.Length > 0 && line[^1] == '\\' && at < bytes.Length) { joined = true; continue; }
                if (!joined) return line;
                // Copied once, with the backslashes and line ends as spaces.
                var copy = bytes[start..end].ToArray();
                foreach (ref var value in copy.AsSpan())
                    if (value is (byte)'\\' or (byte)'\r' or (byte)'\n') value = (byte)' ';
                return copy;
            }
        }

        // The next word of a line; a # ends the line.
        private static ReadOnlySpan<byte> Token(ref ReadOnlySpan<byte> line)
        {
            line = line.TrimStart(" \t\r"u8);
            if (line.Length > 0 && line[0] == '#') line = default;
            var end = line.IndexOfAny((byte)' ', (byte)'\t', (byte)'\r');
            var token = end < 0 ? line : line[..end];
            line = end < 0 ? default : line[end..];
            return token;
        }

        private InvalidDataException Fault(string what) => new($"OBJ line {_line}: {what}");

        private int Numbers(ReadOnlySpan<byte> line, Span<double> values, string what)
        {
            var count = 0;
            while (count < values.Length)
            {
                var token = Token(ref line);
                if (token.Length == 0) break;
                if (!double.TryParse(token, NumberStyles.Float, CultureInfo.InvariantCulture, out var value) || !double.IsFinite(value))
                    throw Fault($"{what}; {PointFiles.Quote(token)} is not a number.");
                values[count++] = value;
            }
            return count;
        }

        private void Vertex(ReadOnlySpan<byte> line)
        {
            Span<double> values = stackalloc double[6];
            var count = Numbers(line, values, "a vertex needs three numbers");
            if (count < 3) throw Fault("a vertex needs three numbers.");
            if (_positions.Count / 3 >= PointFiles.MaxCloudPoints) throw Fault($"the file has more than {PointFiles.MaxCloudPoints} points.");
            _positions.AddRange(values[..3]);
            // x y z r g b is the common way to write a colour. A single number after x y z is a weight.
            var colored = count == 6;
            if (colored && !_colored)
            {
                _colored = true;
                CollectionsMarshal.SetCount(_colors, _positions.Count - 3);
                CollectionsMarshal.AsSpan(_colors).Fill(1);
            }
            if (_colored)
                for (var i = 0; i < 3; i++) _colors.Add(colored ? PointFiles.Linear(values[3 + i]) : 1);
        }

        private void TextureVertex(ReadOnlySpan<byte> line)
        {
            Span<double> values = stackalloc double[2];
            values.Clear();
            if (Numbers(line, values, "a texture vertex needs numbers") < 1) throw Fault("a texture vertex needs numbers.");
            _uvs.Add((float)values[0]);
            _uvs.Add((float)(1 - values[1])); // an OBJ counts V from the bottom
        }

        private void Normal(ReadOnlySpan<byte> line)
        {
            Span<double> values = stackalloc double[3];
            if (Numbers(line, values, "a normal needs three numbers") < 3) throw Fault("a normal needs three numbers.");
            for (var i = 0; i < 3; i++) _normals.Add((float)values[i]);
        }

        // v, v/t, v//n or v/t/n. Numbers count from 1; a negative one counts back from the last.
        private (int V, int T, int N) Corner(ReadOnlySpan<byte> token)
        {
            var slash = token.IndexOf((byte)'/');
            var v = Index(slash < 0 ? token : token[..slash], _positions.Count / 3, "vertex");
            if (slash < 0) return (v, -1, -1);
            token = token[(slash + 1)..];
            slash = token.IndexOf((byte)'/');
            var texture = slash < 0 ? token : token[..slash];
            var normal = slash < 0 ? default : token[(slash + 1)..];
            return (v, texture.Length == 0 ? -1 : Index(texture, _uvs.Count / 2, "texture vertex"),
                normal.Length == 0 ? -1 : Index(normal, _normals.Count / 3, "normal"));
        }

        private int Index(ReadOnlySpan<byte> text, int count, string what)
        {
            if (!int.TryParse(text, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out var index) || index == 0)
                throw Fault($"a corner needs the number of a {what}; {PointFiles.Quote(text)} is none.");
            index = index < 0 ? count + index : index - 1;
            return index >= 0 && index < count ? index : throw Fault($"a corner uses a {what} that is not defined yet.");
        }

        private int Point((int V, int T, int N) corner, Dictionary<(int, int, int), int> ids, List<(int, int, int)> points)
        {
            if (ids.TryGetValue(corner, out var id)) return id;
            if (points.Count >= PointFiles.MaxPoints)
                throw Fault($"the model has more than {PointFiles.MaxPoints} points. Make it simpler in the tool that wrote it.");
            ids.Add(corner, id = points.Count);
            points.Add(corner);
            return id;
        }

        private void Face(ReadOnlySpan<byte> line)
        {
            int first = -1, last = -1, corners = 0, start = _triangles.Count;
            for (var token = Token(ref line); token.Length > 0; token = Token(ref line))
            {
                var point = Point(Corner(token), _faceIds, _facePoints);
                if (++corners == 1) first = point;
                else if (corners > 2)
                {
                    if (_triangles.Count / 3 >= PointFiles.MaxTriangles) throw Fault($"the model has more than {PointFiles.MaxTriangles} triangles.");
                    _triangles.AddRange([first, last, point]);
                }
                last = point;
            }
            if (corners < 3) throw Fault("a face needs three corners.");
            if (corners > 3) _fans.Add(new(start, corners));
        }

        private void Polyline(ReadOnlySpan<byte> line)
        {
            int last = -1, corners = 0;
            for (var token = Token(ref line); token.Length > 0; token = Token(ref line))
            {
                var point = Point(Corner(token), _lineIds, _linePoints);
                if (++corners > 1)
                {
                    if (_lines.Count / 2 >= PointFiles.MaxTriangles) throw Fault($"the model has more than {PointFiles.MaxTriangles} lines.");
                    _lines.AddRange([last, point]);
                }
                last = point;
            }
            if (corners < 2) throw Fault("a line needs two points.");
        }

        private PointFileData Finish()
        {
            if (_positions.Count == 0) throw new InvalidDataException("The OBJ file has no vertices.");
            var faces = _triangles.Count > 0;
            var points = faces ? _facePoints : _linePoints;
            if (faces && _lines.Count > 0) _unread.Add("l");
            if (points.Count == 0) // a cloud
                return new PointFileData
                {
                    Format = "OBJ", Positions = [.. _positions], Unread = [.. _unread],
                    // Tools write the normals of a cloud in the order of its points.
                    Normals = _normals.Count == _positions.Count ? [.. _normals] : null,
                    Colors = _colored ? Colors(Enumerable.Range(0, _positions.Count / 3), _positions.Count / 3) : null
                };
            var positions = new double[points.Count * 3];
            var normals = points.Exists(point => point.N >= 0) ? new float[points.Count * 3] : null;
            var uvs = points.Exists(point => point.T >= 0) ? new float[points.Count * 2] : null;
            for (var i = 0; i < points.Count; i++)
            {
                var (v, t, n) = points[i];
                for (var lane = 0; lane < 3; lane++)
                {
                    positions[i * 3 + lane] = _positions[v * 3 + lane];
                    if (normals is not null && n >= 0) normals[i * 3 + lane] = _normals[n * 3 + lane];
                }
                if (uvs is not null && t >= 0) (uvs[i * 2], uvs[i * 2 + 1]) = (_uvs[t * 2], _uvs[t * 2 + 1]);
            }
            var unsure = FaceCut.Repair(_triangles, _fans, positions);
            return new PointFileData
            {
                Format = "OBJ", UnsureFaces = unsure, Positions = positions, Normals = normals, Uvs = uvs, Unread = [.. _unread],
                Colors = _colored ? Colors(points.Select(point => point.V), points.Count) : null,
                Triangles = [.. _triangles], Lines = faces ? [] : [.. _lines], Vertices = points.Select(point => point.V).ToArray()
            };
        }

        private float[] Colors(IEnumerable<int> vertices, int count)
        {
            var colors = new float[count * 4];
            var at = 0;
            foreach (var vertex in vertices)
            {
                for (var lane = 0; lane < 3; lane++) colors[at++] = _colors[vertex * 3 + lane];
                colors[at++] = 1;
            }
            return colors;
        }
    }
}
