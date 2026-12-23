using System.Buffers.Binary;
using System.Globalization;
using System.Text;

namespace LiberaFx.Services.PointSets.Files;

/// <summary>
/// Reads a PLY: text, or binary in both byte orders. Points come from "vertex", triangles from "face", lines from "edge". Every
/// count of the header is checked against the bytes that are left before anything is allocated.
/// </summary>
public static class PlyFile
{
    private const int MaxHeaderBytes = 1 << 16, MaxProperties = 256, MaxElements = 64;

    private enum Number { Int8, UInt8, Int16, UInt16, Int32, UInt32, Float, Double }
    private static int Size(Number type) => type switch { Number.Int8 or Number.UInt8 => 1, Number.Int16 or Number.UInt16 => 2, Number.Double => 8, _ => 4 };
    private sealed record Property(string Name, Number Type, Number? CountType);
    private sealed record Element(string Name, long Count, List<Property> Properties);
    private sealed record Points(double[] Positions, float[]? Normals, float[]? Colors, float[]? Uvs, PointFileValue[] Values);

    private enum Body { Text, Little, Big }

    /// <summary>Reads a file, with the numbers of the values named in <paramref name="wanted"/>.</summary>
    public static PointFileData Read(ReadOnlySpan<byte> bytes, IReadOnlySet<string>? wanted = null)
    {
        var (body, elements, start) = Header(bytes);
        var reader = new Values(bytes, start, body);
        Points? points = null;
        List<int> triangles = [], lines = [];
        var fans = new List<FaceCut.Fan>();
        var unread = new List<string>();
        foreach (var element in elements)
        {
            reader.Expect(element);
            switch (element.Name)
            {
                case "vertex" when points is null:
                    points = ReadPoints(ref reader, element, unread, wanted);
                    break;
                case "face":
                    ReadFaces(ref reader, element, triangles, fans, unread);
                    break;
                case "edge":
                    ReadEdges(ref reader, element, lines, unread);
                    break;
                case "tristrips":
                    throw new InvalidDataException("The PLY file keeps its faces as triangle strips, which are not read. Write it again with plain faces.");
                default:
                    unread.Add(element.Name);
                    Skip(ref reader, element);
                    break;
            }
        }
        if (points is null || points.Positions.Length == 0) throw new InvalidDataException("The PLY file has no points.");
        var count = points.Positions.Length / 3;
        CheckIndices(triangles, count, "face");
        CheckIndices(lines, count, "edge");
        if (triangles.Count > 0 && lines.Count > 0)
        {
            lines.Clear();
            unread.Add("edge");
        }
        var unsure = FaceCut.Repair(triangles, fans, points.Positions);
        return new PointFileData
        {
            Format = "PLY", UnsureFaces = unsure, Values = points.Values, Positions = points.Positions, Normals = points.Normals, Colors = points.Colors, Uvs = points.Uvs,
            Triangles = [.. triangles], Lines = [.. lines], Unread = unread.Distinct(StringComparer.Ordinal).ToArray()
        };
    }

    private static void CheckIndices(List<int> indices, int count, string element)
    {
        foreach (var index in indices)
            if ((uint)index >= (uint)count) throw new InvalidDataException($"PLY: a corner of '{element}' names point {index}, and the file has {count}.");
    }

    private static string Short(string name) => PointFiles.Quote(Encoding.Latin1.GetBytes(name));

    private static (Body, List<Element>, int Start) Header(ReadOnlySpan<byte> bytes)
    {
        var at = 0;
        var line = 0;
        Body? body = null;
        var elements = new List<Element>();
        InvalidDataException Fault(string what) => new($"PLY header, line {line}: {what}");
        Number Type(string name) => name switch
        {
            "char" or "int8" => Number.Int8, "uchar" or "uint8" => Number.UInt8, "short" or "int16" => Number.Int16,
            "ushort" or "uint16" => Number.UInt16, "int" or "int32" => Number.Int32, "uint" or "uint32" => Number.UInt32,
            "float" or "float32" => Number.Float, "double" or "float64" => Number.Double,
            _ => throw Fault($"{Short(name)} is not a type of number.")
        };
        if (bytes.Length < 4 || !bytes.StartsWith("ply"u8) || bytes[3] is not ((byte)'\n' or (byte)'\r' or (byte)' '))
            throw new InvalidDataException("This is not a PLY file: it does not begin with 'ply'.");
        while (true)
        {
            var rest = bytes[Math.Min(at, MaxHeaderBytes)..Math.Min(bytes.Length, MaxHeaderBytes)];
            var end = rest.IndexOfAny((byte)'\n', (byte)'\r');
            if (end < 0) throw new InvalidDataException("The PLY header has no end. The file is cut or damaged.");
            line++;
            var words = Encoding.Latin1.GetString(rest[..end]).Split((char[])[' ', '\t'], StringSplitOptions.RemoveEmptyEntries);
            // A line ends with \n, \r\n or \r. A binary body begins right after the end of "end_header".
            at += end + (rest[end] == '\r' && end + 1 < rest.Length && rest[end + 1] == '\n' ? 2 : 1);
            if (words.Length == 0 || words[0] is "ply" or "comment" or "obj_info") continue;
            switch (words[0])
            {
                case "format":
                    body = (words.Length > 1 ? words[1] : "") switch
                    {
                        "ascii" => Body.Text, "binary_little_endian" => Body.Little, "binary_big_endian" => Body.Big,
                        _ => throw Fault("the format is not ascii, binary_little_endian or binary_big_endian.")
                    };
                    break;
                case "element":
                    if (words.Length != 3 || !long.TryParse(words[2], NumberStyles.None, CultureInfo.InvariantCulture, out var count))
                        throw Fault("an element needs a name and a count.");
                    if (elements.Count >= MaxElements) throw Fault($"there are more than {MaxElements} elements.");
                    elements.Add(new(words[1], count, []));
                    break;
                case "property":
                    if (elements.Count == 0) throw Fault("a property comes before its element.");
                    var list = words.Length == 5 && words[1] == "list";
                    if (!list && words.Length != 3) throw Fault("a property needs a type and a name.");
                    if (elements[^1].Properties.Count >= MaxProperties) throw Fault($"there are more than {MaxProperties} properties.");
                    var property = list ? new Property(words[4], Type(words[3]), Type(words[2])) : new Property(words[2], Type(words[1]), null);
                    if (property.CountType is Number.Float or Number.Double) throw Fault("the length of a list is a whole number.");
                    elements[^1].Properties.Add(property);
                    break;
                case "end_header":
                    return (body ?? throw Fault("the format is missing."), elements, at);
                default:
                    throw Fault($"{Short(words[0])} is not known.");
            }
        }
    }

    // The numbers after the header, one after the other. A text is read word by word: line ends say nothing more.
    private ref struct Values(ReadOnlySpan<byte> bytes, int start, Body body)
    {
        private readonly ReadOnlySpan<byte> _bytes = bytes;
        private readonly Body _body = body;
        private int _at = start;
        private string _element = "";
        /// <summary>The number of the row being read, for messages.</summary>
        public long Row;

        /// <summary>Refuses a count that the rest of the file cannot hold, before anybody allocates for it.</summary>
        public void Expect(Element element)
        {
            _element = element.Name;
            Row = 0;
            long left = _bytes.Length - _at, row = 0;
            foreach (var property in element.Properties)
                row += _body == Body.Text ? 2 : Size(property.CountType ?? property.Type); // a digit and a space
            if (_body == Body.Text) left++; // the last number needs no space
            if (row > 0 && element.Count > left / row)
                throw new InvalidDataException($"PLY: the header says {element.Count} of {Short(element.Name)}, and the file ends before that. It is cut or damaged.");
        }

        private readonly InvalidDataException Fault(string what) => new($"PLY: {Short(_element)} number {Row}: {what}");

        public double Next(Number type)
        {
            if (_body == Body.Text)
            {
                while (_at < _bytes.Length && _bytes[_at] is (byte)' ' or (byte)'\t' or (byte)'\n' or (byte)'\r') _at++;
                var rest = _bytes[_at..];
                var end = rest.IndexOfAny(" \t\r\n"u8);
                var word = end < 0 ? rest : rest[..end];
                if (word.Length == 0) throw Fault("the file ends here. It is cut or damaged.");
                if (!double.TryParse(word, NumberStyles.Float, CultureInfo.InvariantCulture, out var value))
                    throw Fault($"{PointFiles.Quote(word)} is not a number.");
                _at += word.Length;
                return value;
            }
            var size = Size(type);
            if (_bytes.Length - _at < size) throw Fault("the file ends here. It is cut or damaged.");
            var at = _bytes.Slice(_at, size);
            _at += size;
            var little = _body == Body.Little;
            return type switch
            {
                Number.Int8 => (sbyte)at[0],
                Number.UInt8 => at[0],
                Number.Int16 => little ? BinaryPrimitives.ReadInt16LittleEndian(at) : BinaryPrimitives.ReadInt16BigEndian(at),
                Number.UInt16 => little ? BinaryPrimitives.ReadUInt16LittleEndian(at) : BinaryPrimitives.ReadUInt16BigEndian(at),
                Number.Int32 => little ? BinaryPrimitives.ReadInt32LittleEndian(at) : BinaryPrimitives.ReadInt32BigEndian(at),
                Number.UInt32 => little ? BinaryPrimitives.ReadUInt32LittleEndian(at) : BinaryPrimitives.ReadUInt32BigEndian(at),
                Number.Float => little ? BinaryPrimitives.ReadSingleLittleEndian(at) : BinaryPrimitives.ReadSingleBigEndian(at),
                _ => little ? BinaryPrimitives.ReadDoubleLittleEndian(at) : BinaryPrimitives.ReadDoubleBigEndian(at)
            };
        }

        /// <summary>The length of a list, no longer than the rest of the file can hold.</summary>
        public int Length(Property property)
        {
            var value = Next(property.CountType!.Value);
            var least = _body == Body.Text ? 1 : Size(property.Type);
            if (!(value >= 0) || value != Math.Floor(value) || value > (_bytes.Length - _at) / least)
                throw Fault($"a list says that it has {value.ToString(CultureInfo.InvariantCulture)} values, and the file ends before that.");
            return (int)value;
        }

        public int Index(Number type)
        {
            var value = Next(type);
            return value >= 0 && value <= int.MaxValue && value == Math.Floor(value) ? (int)value : throw Fault("a corner is not the number of a point.");
        }
    }

    private static void SkipList(ref Values reader, Property property)
    {
        for (var left = reader.Length(property); left > 0; left--) reader.Next(property.Type);
    }

    private static void Skip(ref Values reader, Element element)
    {
        if (element.Properties.Count == 0) return; // nothing is stored for it, whatever its count says
        for (; reader.Row < element.Count; reader.Row++)
            foreach (var property in element.Properties)
                if (property.CountType is null) reader.Next(property.Type);
                else SkipList(ref reader, property);
    }

    private static Points ReadPoints(ref Values reader, Element element, List<string> unread, IReadOnlySet<string>? wanted)
    {
        // Where each value stands, or null when one of them is missing: half a normal is no normal.
        int[]? Find(params string[] names)
        {
            var found = names.Select(name => element.Properties.FindIndex(property => property.CountType is null && property.Name == name)).ToArray();
            return found.Contains(-1) ? null : found;
        }
        var place = Find("x", "y", "z") ?? throw new InvalidDataException("PLY: 'vertex' has no x, y and z.");
        if (element.Count > PointFiles.MaxCloudPoints)
            throw new InvalidDataException($"The PLY file has {element.Count} points. At most {PointFiles.MaxCloudPoints} are read; thin it in the tool that wrote it.");
        var normal = Find("nx", "ny", "nz") ?? Find("normal_x", "normal_y", "normal_z");
        var color = Find("red", "green", "blue") ?? Find("r", "g", "b") ?? Find("diffuse_red", "diffuse_green", "diffuse_blue");
        var alpha = color is null ? null : Find("alpha") ?? Find("a") ?? Find("diffuse_alpha");
        var uv = Find("u", "v") ?? Find("s", "t") ?? Find("texture_u", "texture_v");
        var used = new[] { place, normal, color, alpha, uv }.SelectMany(group => group ?? []).ToHashSet();
        var groups = Groups(element.Properties, used, unread);

        var count = (int)element.Count;
        var positions = new double[count * 3];
        var normals = normal is null ? null : new float[count * 3];
        var colors = color is null ? null : new float[count * 4];
        var uvs = uv is null ? null : new float[count * 2];
        var values = groups.Select(group => new PointFileValue(group.Name, group.Lanes.Length,
            wanted?.Contains(group.Name) == true ? new float[checked(count * group.Lanes.Length)] : null)).ToArray();
        var asked = Enumerable.Range(0, values.Length).Where(index => values[index].Numbers is not null).ToArray();
        var row = new double[element.Properties.Count];
        for (var i = 0; i < count; i++)
        {
            reader.Row = i;
            for (var p = 0; p < row.Length; p++)
                if (element.Properties[p] is { CountType: not null } list) SkipList(ref reader, list);
                else row[p] = reader.Next(element.Properties[p].Type);
            for (var lane = 0; lane < 3; lane++)
            {
                positions[i * 3 + lane] = row[place[lane]];
                if (normals is not null) normals[i * 3 + lane] = (float)row[normal![lane]];
                if (colors is not null) colors[i * 4 + lane] = Color(row[color![lane]], element.Properties[color[lane]].Type, screen: true);
            }
            if (colors is not null) colors[i * 4 + 3] = alpha is null ? 1 : Color(row[alpha[0]], element.Properties[alpha[0]].Type, screen: false);
            if (uvs is not null) (uvs[i * 2], uvs[i * 2 + 1]) = ((float)row[uv![0]], (float)(1 - row[uv[1]])); // V counts from the bottom
            foreach (var index in asked)
            {
                var lanes = groups[index].Lanes;
                for (var lane = 0; lane < lanes.Length; lane++) values[index].Numbers![i * lanes.Length + lane] = (float)row[lanes[lane]];
            }
        }
        return new(positions, normals, colors, uvs, values);
    }

    // The values an author can choose, in the order of the file: flow_x, flow_y and flow_z are one value "flow" with three numbers, and
    // vx, vy, vz are "v". A list, a name that is there twice and a very long name are no values.
    private static List<(string Name, int[] Lanes)> Groups(List<Property> properties, HashSet<int> used, List<string> unread)
    {
        var numbers = new Dictionary<string, int>(StringComparer.Ordinal);
        for (var index = 0; index < properties.Count; index++)
        {
            if (used.Contains(index)) continue;
            if (properties[index].CountType is not null || properties[index].Name.Length > PointFilePick.MaxFileName || !numbers.TryAdd(properties[index].Name, index))
                unread.Add(properties[index].Name);
        }
        var groups = new List<(string Name, int[] Lanes)>();
        var taken = new HashSet<int>();
        foreach (var (name, index) in numbers.OrderBy(item => item.Value))
        {
            if (taken.Contains(index)) continue;
            var stem = name.EndsWith("_x", StringComparison.Ordinal) ? name[..^2] : name is "vx" ? "v" : "";
            int[] lanes = [index];
            if (stem.Length > 0 && !numbers.ContainsKey(stem) && groups.TrueForAll(group => group.Name != stem))
            {
                var part = name[..^1];
                lanes = [index, .. "yzw".Select(letter => numbers.GetValueOrDefault(part + letter, -1)).TakeWhile(lane => lane >= 0 && !taken.Contains(lane))];
            }
            taken.UnionWith(lanes);
            groups.Add((lanes.Length > 1 ? stem : name, lanes));
        }
        return groups;
    }

    // Whole numbers are colours as a screen shows them; a number with a decimal point is linear already.
    private static float Color(double value, Number type, bool screen)
    {
        if (type is Number.Float or Number.Double) return (float)value;
        var part = value / (type == Number.UInt16 ? 65535 : 255);
        return screen ? PointFiles.Linear(part) : (float)Math.Clamp(part, 0, 1);
    }

    private static void ReadFaces(ref Values reader, Element element, List<int> triangles, List<FaceCut.Fan> fans, List<string> unread)
    {
        var corners = element.Properties.FindIndex(property => property.CountType is not null && property.Name is "vertex_indices" or "vertex_index");
        if (corners < 0)
        {
            if (element.Count > 0) throw new InvalidDataException("PLY: 'face' has no vertex_indices.");
            return;
        }
        unread.AddRange(element.Properties.Where((_, index) => index != corners).Select(property => "face " + property.Name));
        for (; reader.Row < element.Count; reader.Row++)
            for (var p = 0; p < element.Properties.Count; p++)
            {
                var property = element.Properties[p];
                if (property.CountType is null) reader.Next(property.Type);
                else if (p != corners) SkipList(ref reader, property);
                else ReadFace(ref reader, property, triangles, fans);
            }
    }

    private static void ReadFace(ref Values reader, Property property, List<int> triangles, List<FaceCut.Fan> fans)
    {
        var length = reader.Length(property);
        if (length > 3) fans.Add(new(triangles.Count, length));
        int first = 0, last = 0;
        for (var corner = 0; corner < length; corner++)
        {
            var index = reader.Index(property.Type);
            if (corner == 0) first = index;
            else if (corner > 1)
            {
                if (triangles.Count / 3 >= PointFiles.MaxTriangles)
                    throw new InvalidDataException($"The model has more than {PointFiles.MaxTriangles} triangles. Make it simpler in the tool that wrote it.");
                triangles.AddRange([first, last, index]);
            }
            last = index;
        }
    }

    private static void ReadEdges(ref Values reader, Element element, List<int> lines, List<string> unread)
    {
        var from = element.Properties.FindIndex(property => property.CountType is null && property.Name == "vertex1");
        var to = element.Properties.FindIndex(property => property.CountType is null && property.Name == "vertex2");
        if (from < 0 || to < 0)
        {
            unread.Add(element.Name);
            Skip(ref reader, element);
            return;
        }
        if (element.Count > PointFiles.MaxTriangles) throw new InvalidDataException($"The file has more than {PointFiles.MaxTriangles} lines.");
        for (; reader.Row < element.Count; reader.Row++)
        {
            int a = 0, b = 0;
            for (var p = 0; p < element.Properties.Count; p++)
            {
                var property = element.Properties[p];
                if (p == from) a = reader.Index(property.Type);
                else if (p == to) b = reader.Index(property.Type);
                else if (property.CountType is null) reader.Next(property.Type);
                else SkipList(ref reader, property);
            }
            lines.AddRange([a, b]);
        }
    }
}
