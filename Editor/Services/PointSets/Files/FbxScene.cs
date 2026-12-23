using LiberaFx.Services.Files;

namespace LiberaFx.Services.PointSets.Files;

/// <summary>
/// Where the parts of an FBX stand (#115), in the axes and the unit of the file. The place of a part is made of a move, a turn and a scale
/// with pivots and offsets around them, and the file says how it takes the scale of its parent along.
/// </summary>
internal sealed class FbxScene
{
    // Names and numbers of the parts take room. A scene for an effect has far fewer.
    private const int MostParts = 200_000;

    private sealed class Part
    {
        public required string Kind;
        public required Dictionary<string, double[]> Values;
        public long Parent;
        public long FirstChild;
        public State State;
        public bool Shown = true;
        // Its turn alone, and its turn with every scale, both with those of its parents; and its move.
        public double[] Turn = Same, Whole = Same, Move = [0, 0, 0];
    }

    private enum State { New, Open, Done }
    private static readonly double[] Same = [1, 0, 0, 0, 1, 0, 0, 0, 1];
    private static readonly HashSet<string> Wanted = new(StringComparer.Ordinal)
    {
        "Lcl Translation", "Lcl Rotation", "Lcl Scaling", "RotationOffset", "RotationPivot", "ScalingOffset", "ScalingPivot", "PreRotation", "PostRotation", "RotationOrder", "RotationActive",
        "InheritType", "GeometricTranslation", "GeometricRotation", "GeometricScaling"
    };

    private readonly Dictionary<long, Part> _parts = [];
    private readonly Dictionary<long, FbxRecord> _shapes = [];
    private readonly List<long> _order = [];
    private readonly Dictionary<long, List<long>> _uses = [];

    /// <summary>What the file has and nobody reads.</summary>
    public SortedSet<string> Unread { get; } = new(StringComparer.Ordinal);
    public bool Moves { get; private set; }

    public static FbxScene Read(FbxFile file)
    {
        var scene = new FbxScene();
        FbxRecord? objects = null, connections = null;
        Dictionary<string, double[]> usual = [];
        foreach (var record in file.Top())
            switch (record.Name)
            {
                case "Definitions": usual = Usual(file, record); break;
                case "Objects": objects = record; break;
                case "Connections": connections = record; break;
            }
        if (objects is { } things) scene.Objects(file, things, usual);
        if (connections is { } wires) scene.Connect(file, wires);
        return scene;
    }

    /// <summary>The meshes in the order of the file, each with the places where it stands.</summary>
    public IEnumerable<(FbxRecord Mesh, IReadOnlyList<double[]> Places)> Meshes()
    {
        foreach (var shape in _order)
        {
            if (!_uses.TryGetValue(shape, out var parts)) continue;
            var places = new List<double[]>();
            foreach (var part in parts)
            {
                Solve(part);
                if (_parts[part].Shown) places.Add(Place(_parts[part]));
            }
            if (places.Count > 0) yield return (_shapes[shape], places);
        }
    }

    // ---- reading ----

    // What a part has when it says nothing itself.
    private static Dictionary<string, double[]> Usual(FbxFile file, FbxRecord definitions)
    {
        foreach (var type in file.Children(definitions))
            if (type.Name == "ObjectType" && file.Text(type, 0) == "Model" && file.Child(type, "PropertyTemplate") is { } template) return Values(file, template, [], Wanted);
        return [];
    }

    /// <summary>The named numbers of a record, up to three each, on top of others.</summary>
    public static Dictionary<string, double[]> Values(FbxFile file, FbxRecord record, Dictionary<string, double[]> usual, IReadOnlySet<string> wanted)
    {
        var values = new Dictionary<string, double[]>(usual, StringComparer.Ordinal);
        if (file.Child(record, "Properties70") is not { } list) return values;
        foreach (var row in file.Children(list))
            if (row.Name == "P" && row.Count > 4 && file.Text(row, 0) is var name && wanted.Contains(name))
                values[name] = [file.Number(row, 4), file.Number(row, 5), file.Number(row, 6)];
        return values;
    }

    private void Objects(FbxFile file, FbxRecord objects, Dictionary<string, double[]> usual)
    {
        foreach (var record in file.Children(objects))
        {
            if (record.Name is "AnimationCurve") Moves = true;
            if (record.Name is not ("Geometry" or "Model" or "Deformer")) continue;
            var kind = file.Text(record, 2);
            if (record.Name == "Deformer") { Moves |= kind is "Skin" or "BlendShape"; continue; }
            if (file.Id(record, 0) is not { } id) throw FbxFile.Fault(record, "it has no number.");
            if (_parts.Count + _shapes.Count >= MostParts) throw new InvalidDataException($"FBX: the scene has more than {MostParts} parts. Export a simpler one.");
            if (record.Name == "Model") _parts.TryAdd(id, new() { Kind = kind, Values = Values(file, record, usual, Wanted) });
            else if (kind == "Mesh") { if (_shapes.TryAdd(id, record)) _order.Add(id); }
            else if (kind != "Shape") Unread.Add(kind.Length == 0 ? "Geometry" : FbxFile.Short(kind)); // a shape belongs to a mesh that changes
        }
    }

    private void Connect(FbxFile file, FbxRecord connections)
    {
        var count = 0;
        foreach (var record in file.Children(connections))
        {
            if (record.Name != "C" || file.Text(record, 0) != "OO" || file.Id(record, 1) is not { } child || file.Id(record, 2) is not { } parent || !_parts.TryGetValue(parent, out var above)) continue;
            if (_parts.TryGetValue(child, out var part))
            {
                if (part.Parent != 0) continue;
                part.Parent = parent;
                if (above.FirstChild == 0) above.FirstChild = child;
            }
            else if (_shapes.ContainsKey(child))
            {
                if (++count > MostParts) throw new InvalidDataException($"FBX: the scene has more than {MostParts} parts. Export a simpler one.");
                if (!_uses.TryGetValue(child, out var uses)) _uses.Add(child, uses = []);
                uses.Add(parent);
            }
        }
    }

    // ---- places ----

    // From the part up to one whose place is known, then down again: a long chain takes no stack.
    private void Solve(long id)
    {
        var chain = new Stack<long>();
        for (var at = id; at != 0 && _parts[at].State != State.Done; at = _parts[at].Parent)
        {
            if (_parts[at].State == State.Open) throw new InvalidDataException("FBX: a part of the scene is its own parent.");
            _parts[at].State = State.Open;
            chain.Push(at);
        }
        while (chain.TryPop(out var at))
        {
            var part = _parts[at];
            var above = part.Parent == 0 ? null : _parts[part.Parent];
            // Of the steps of detail only the first, the finest, is a shape of its own.
            part.Shown = above is null || above.Shown && (above.Kind != "LodGroup" || above.FirstChild == at);
            Solve(part, above);
            part.State = State.Done;
        }
    }

    private static void Solve(Part part, Part? above)
    {
        double[] Lane(string name, double usual = 0) => part.Values.GetValueOrDefault(name) ?? [usual, usual, usual];
        var scale = Lane("Lcl Scaling", 1);
        // The order and the turns before and after count only when the part says that they do.
        var active = Lane("RotationActive")[0] != 0;
        var turn = Turned(Lane("Lcl Rotation"), active ? (int)Math.Clamp(Lane("RotationOrder")[0], 0, 6) : 0);
        if (active) turn = Times(Times(Turned(Lane("PreRotation"), 0), turn), Flipped(Turned(Lane("PostRotation"), 0)));

        // The middle of the part: through the scale around its pivot, the turn around the other one, and the moves.
        var (rotate, resize) = (Lane("RotationPivot"), Lane("ScalingPivot"));
        var (rotateBy, resizeBy, move) = (Lane("RotationOffset"), Lane("ScalingOffset"), Lane("Lcl Translation"));
        var middle = new double[3];
        for (var lane = 0; lane < 3; lane++) middle[lane] = resize[lane] - resize[lane] * scale[lane] + resizeBy[lane] - rotate[lane];
        middle = Times(turn, middle, 1);
        for (var lane = 0; lane < 3; lane++) middle[lane] += move[lane] + rotateBy[lane] + rotate[lane];

        var (parentTurn, parentWhole, parentMove) = (above?.Turn ?? Same, above?.Whole ?? Same, above?.Move ?? [0, 0, 0]);
        var parentScale = Times(Flipped(parentTurn), parentWhole);
        part.Turn = Times(parentTurn, turn);
        part.Whole = (int)Lane("InheritType")[0] switch
        {
            1 => Times(Times(parentWhole, turn), Sized(scale)),
            // The own scale of the parent stays with the parent.
            2 when above is not null => Times(Times(part.Turn, Times(parentScale, Sized(Array.ConvertAll(above.Values.GetValueOrDefault("Lcl Scaling") ?? [1, 1, 1], size => size == 0 ? 1 : 1 / size)))), Sized(scale)),
            _ => Times(Times(part.Turn, parentScale), Sized(scale))
        };
        part.Move = Times(parentWhole, middle, 1);
        for (var lane = 0; lane < 3; lane++) part.Move[lane] += parentMove[lane];
    }

    // The place of the mesh itself, column by column: its own offset does not reach the parts below.
    private static double[] Place(Part part)
    {
        double[] Lane(string name, double usual = 0) => part.Values.GetValueOrDefault(name) ?? [usual, usual, usual];
        var whole = Times(part.Whole, Times(Turned(Lane("GeometricRotation"), 0), Sized(Lane("GeometricScaling", 1))));
        var move = Times(part.Whole, Lane("GeometricTranslation"), 1);
        return [whole[0], whole[3], whole[6], 0, whole[1], whole[4], whole[7], 0, whole[2], whole[5], whole[8], 0, move[0] + part.Move[0], move[1] + part.Move[1], move[2] + part.Move[2], 1];
    }

    // Three rows of three.
    private static double[] Times(double[] a, double[] b, int columns = 3)
    {
        var product = new double[3 * columns];
        for (var row = 0; row < 3; row++)
            for (var column = 0; column < columns; column++)
                for (var i = 0; i < 3; i++) product[row * columns + column] += a[row * 3 + i] * b[i * columns + column];
        return product;
    }

    private static double[] Flipped(double[] m) => [m[0], m[3], m[6], m[1], m[4], m[7], m[2], m[5], m[8]];
    private static double[] Sized(double[] size) => [size[0], 0, 0, 0, size[1], 0, 0, 0, size[2]];

    // Turns about X, Y and Z in degrees. The first of an order comes first.
    private static double[] Turned(double[] degrees, int order)
    {
        double[] About(int axis)
        {
            var (sin, cos) = Math.SinCos(degrees[axis] * Math.PI / 180);
            return axis switch { 0 => [1, 0, 0, 0, cos, -sin, 0, sin, cos], 1 => [cos, 0, sin, 0, 1, 0, -sin, 0, cos], _ => [cos, -sin, 0, sin, cos, 0, 0, 0, 1] };
        }
        var (first, second, third) = order switch { 1 => (0, 2, 1), 2 => (1, 2, 0), 3 => (1, 0, 2), 4 => (2, 0, 1), 5 => (2, 1, 0), _ => (0, 1, 2) };
        return Times(About(third), Times(About(second), About(first)));
    }
}
