using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Assets;

/// <summary>
/// #542: the two ready-made groups for snow crystals, made only of image nodes (docs/design/snow-crystals.md). The bundled files are what this
/// code makes (--regenerate-modules).
/// </summary>
internal static class SnowCrystalGraphLibrary
{
    public static readonly Guid CrystalId = Guid.Parse("54200000-0000-4000-8000-000000000001"), LookId = Guid.Parse("54200000-0000-4000-8000-000000000002");
    private static readonly Guid KindType = Guid.Parse("54200000-0000-4000-8000-000000000101");
    /// <summary>Settings of the Result that go with Snow Crystal. Pictures is the same number as Crystals.</summary>
    public const int Steps = 100000, Cells = 162;
    // The crystal reaches this far into the cells, and this far into its square of the texture.
    private const float Reach = .74f, Filled = .94f;

    public static GroupAsset Create(Guid id) => id == CrystalId ? Asset(id, "Snow Crystal", Crystal()) : id == LookId ? Asset(id, "Snow Crystal Look", Look())
        : throw new ArgumentOutOfRangeException(nameof(id));
    /// <summary>A use of one of the bundled groups, with values of its own by name.</summary>
    public static StandardModuleInstance Place(Guid id, string? name, params (string Setting, object Value)[] settings) =>
        StandardModuleInstance.Create(new StandardGroupAssetLibrary().Load(id), Guid.NewGuid(), name, 0, 0, settings);
    private static GroupAsset Asset(Guid id, string name, GraphSnapshot graph) => new(GroupAssetLibrary.CurrentFormatVersion, id, name, 1, true, graph) { Origin = GroupAssetOrigin.Standard };

    // ---- Snow Crystal

    // The rule of Gravner and Griffeath (2008): vapour spreads, freezes at the rim, and a cell becomes ice when it has enough water.
    // A cell holds X vapour, or for ice -1 less how far the crystal reached when it froze; Y water at the rim; Z ice; W how far the crystal
    // reaches by now, handed from cell to cell.
    private static GraphSnapshot Crystal()
    {
        var b = new Builder("SnowCrystal");
        b.Block("Settings", "Seed and number choose the crystal. White noise gives its own numbers.\nシードと番号で、どの結晶になるかが決まります。その結晶だけの数は、ホワイトノイズから取ります。");
        var seed = b.Input("GroupInputInt32", "Seed", "int", 1, "Another number makes other crystals. 0 to 4095.", 0, 4095);
        var kind = b.Input(GraphEnumBranchSchema.GroupInputKind(KindType), "Kind", GraphEnumBranchSchema.EnumPortType(KindType), 0, "Mixed: every crystal has its own weather. Or only plates, stars or ferns.");
        var changes = b.Input("GroupInputFloat", "Changes of weather", "float", 3d, "How often the weather changes while a crystal grows. More changes make more detail.", 1, 6, 1);
        var crystals = b.Input("GroupInputInt32", "Crystals", "int", 4, "How many crystals stand side by side in the texture. Pictures of the Result is the same number.", 1, 64);
        var cells = b.Input("GroupInputFloat", "Cells", "float", (double)Cells, "The same number as Cells of the Result.", 32, 256, 1);
        var last = b.LastPicture("This cell", 0, 0);
        var number = last.Out("number");
        V Own(string name, V row) => b.Noise(name, b.Two((number + row * 64 + .5f) / 4096, (seed + .5f) / 4096));
        // Four numbers from one.
        V Four(string name, V one) => b.Fraction(one * b.Constant(1, 37.17f, 91.73f, 177.31f), name);

        b.Block("Weather", "How far the crystal reaches says which weather it has now. All six arms have the same one, so they are equal. First a small plate, then one climate after the other, and sometimes a broad spell.\n" +
            "結晶がどこまで伸びたかで、今の天気が決まります。6 本の腕は同じ天気なので、同じ形になります。最初は小さな板で、そのあと天気が次々に変わり、ときどき幅の広い時期が入ります。");
        var reach = last.W;
        var cellsBeside = new V[6];
        (int Right, int Up)[] beside = [(1, 0), (0, 1), (-1, 1), (-1, 0), (0, -1), (1, -1)];
        for (var n = 0; n < 6; n++) { cellsBeside[n] = b.LastPicture("Cell beside " + (n + 1), beside[n].Right, beside[n].Up); reach = b.Max(reach, cellsBeside[n].W); }
        var own = Four("Own numbers", Own("Own number", b.Constant(0)));
        var more = Four("More numbers", Own("Another number", b.Constant(1)));
        var first = own.X * .13f + .03f;
        var started = b.AtLeast(reach, first);
        var along = b.Saturate((reach - first) / (1 - first));
        var spell = started * (1 + b.Floor(b.Min(along * (1 + (along - 1) * more.X) * changes, changes - .01f)));
        var narrow = 2 + 3 * b.Fraction((b.Floor(own.Z * 3) + spell * (1 + b.AtLeast(own.W, .5f))) / 3 + .01f); // leaves, star or fern, never the same twice
        var chosen = b.AtLeast(kind, 1.5f);
        narrow = b.Pick(narrow, kind + 1, chosen);
        var broadFrom = more.Y * .9f + .3f;
        var broad = b.AtLeast(reach, broadFrom) * (1 - b.AtLeast(reach, broadFrom + .1f + b.AtLeast(broadFrom, .72f)));
        broad = b.Max(broad, b.AtLeast(kind, .5f)) * (1 - chosen);
        var wide = b.Fraction((b.AtLeast(more.Z, .5f) + spell) * .5f) * 2; // a plate and broad branches in turn
        var climate = b.Pick(b.AtLeast(own.Y, .5f), b.Pick(narrow, wide, broad), started);
        // Plate, broad branches, leaves, star, fern. Red: vapour. Green: water that a tip needs. Blue: water that a hollow needs. Alpha: what freezes at once.
        var air = b.Ramp("Five climates", climate, (0, .44f, 1.75f, .2f, .004f), (.5f, .38f, 1.4f, .2f, .003f), (1.5f, .48f, 1.4f, .1f, .001f), (2.5f, .38f, 1.18f, .1f, .001f), (3.5f, .6f, 1.15f, .1f, .0005f));
        var melting = b.Ramp("What melts again", climate, (0, .05f, 0, 0, 0), (.5f, .06f, 0, 0, 0), (1.5f, .05f, 0, 0, 0), (2.5f, .04f, 0, 0, 0), (3.5f, .015f, 0, 0, 0)).X;
        var moved = Four("This spell moved a little", Own("Number of this spell", spell + 2));
        air *= moved * b.Constant(.11f, .08f, 0, 1) + b.Constant(.95f, .97f, 1, .6f);
        melting *= moved.Z * .4f + .8f;

        b.Block("One step", "Vapour spreads between a cell and its six neighbours. At the rim some of it freezes, some stays water and a little goes back to the air.\n" +
            "水蒸気が、セルと隣の 6 つのセルの間に広がります。氷のふちでは、一部が凍り、一部は水のまま残り、少しだけ空気に戻ります。");
        V vapour = default, ice = default;
        for (var n = 0; n < 6; n++)
        {
            var (open, frozen) = (b.Max(cellsBeside[n].X, 0), 1 - b.AtLeast(cellsBeside[n].X, 0));
            (vapour, ice) = n == 0 ? (open, frozen) : (vapour + open, ice + frozen);
        }
        var (mine, wasWater, wasIce) = (last.X, last.Y, last.Z);
        var comes = (mine * (ice + 1) + vapour) / 7;
        var water = wasWater + (1 - air.W) * comes;
        var solid = wasIce + air.W * comes;
        var needs = b.Pick(b.Pick(b.Constant(1), air.Z, 1 - b.AtLeast(comes, .02f / 7)), air.Y, 1 - b.AtLeast(ice, 2.5f)) * (1 - b.AtLeast(ice, 3.5f));
        var rim = b.AtLeast(ice, .5f);
        var (melts, thaws) = (water * melting, solid * 1e-5f);

        b.Block("Next", "Ice stays ice and keeps when it froze. Outside there is always the air of this weather. When the tips are far enough, nothing changes any more, and the steps end.\n" +
            "氷は氷のままで、いつ凍ったかを覚えています。外側は、いつも今の天気の空気です。腕が十分に伸びると何も変わらなくなり、繰り返しが終わります。");
        var radius = cells * Reach;
        var isIce = 1 - b.AtLeast(mine, 0);
        var place = (b.Uv() - .5f) * b.Two(cells * 2, cells * (-2 / .866025404f));
        var away = b.Floor(place.X + place.Y * .5f + .5f) / radius; // in the calculated twelfth this is the number of cells to the middle
        var now = b.Pick(b.Four(comes, wasWater, wasIce, reach), b.Four(melts + thaws, water - melts, solid - thaws, reach), rim);
        var reached = b.Max(reach, away); // not only away: a side branch froze later than the arm beside it, and with away alone a half grown crystal is a whole one cut along a hexagon
        now = b.Pick(now, b.Four(-1 - reached, b.Constant(0), water + solid, reached), rim * b.AtLeast(water, needs));
        now = b.Pick(now, b.Four(air.X, b.Constant(0), b.Constant(0), reach), b.AtLeast(away, (cells - .5f) / radius));
        now = b.Pick(now, b.Four(mine, wasWater, wasIce, reach), isIce);
        // What is left of the vapour and the water is taken away at the end: nobody reads it, and a rim without numbers is not kept in the package.
        var finished = b.Four(mine * isIce, b.Constant(0), wasIce * isIce, last.W);
        b.Output("Next", b.Pick(now, finished, b.AtLeast(last.W, 1 - .25f / radius)));
        var middle = 1 - b.AtLeast(b.Radial(), 1e-4f);
        b.Output("Start", b.Pick(b.Constant(.42f, 0, 0, 0), b.Constant(-1, 0, 1, 0), middle));

        b.Block("Finished crystals", "After the last step, once for each pixel of the texture. Red: when the place froze. Green and blue: the slope of the ice. Alpha: 0 outside, 0.5 to 1 on the ice.\n" +
            "最後の回のあと、テクスチャの 1 ピクセルごとに 1 度だけ計算します。赤はいつ凍ったか、緑と青は氷の傾き、アルファは外が 0、氷の上が 0.5～1 です。");
        var columns = Columns(b, crystals);
        var tiles = b.Uv() * columns;
        var square = b.Floor(tiles);
        var which = square.X + square.Y * columns;
        var inside = (tiles - square - .5f) * (Reach / Filled) + .5f;
        V[] soft = new V[7], sharp = new V[7];
        for (var n = 0; n < 7; n++)
        {
            var (right, up) = n == 0 ? (0, 0) : beside[n - 1];
            soft[n] = b.LastPicture("Ice " + (n + 1), right, up, inside, which, "blend");
            sharp[n] = b.LastPicture("Time " + (n + 1), right, up, inside, which, "nearest");
        }
        // For each of the seven places: X the ice, Y its height, Z whether it froze, W when.
        V[] of = new V[7];
        for (var n = 0; n < 7; n++)
        {
            var here = b.Saturate(-1 * soft[n].X);
            var froze = b.AtLeast(-1 * sharp[n].X, .9f);
            of[n] = b.Four(here, here * (soft[n].Z * .36f + .5f), froze, froze * (-1 * sharp[n].X - 1));
        }
        var all = of[0];
        for (var n = 1; n < 7; n++) all += of[n];
        all = all * b.Constant(1 / 7f, 1 / 7f, 1, 1);
        var slope = (of[1] - of[4]) * .22f + (of[2] - of[5] + of[6] - of[3]) * .11f;
        var rises = (of[2] - of[5] + of[3] - of[6]) * .19f;
        var shape = b.Saturate((all.X - .5f) / .3f + .5f);
        var thick = b.Saturate((all.Y / b.Max(all.X, .2f) - .5f) / .8f);
        var when = b.Pick(b.Constant(1), all.W / b.Max(all.Z, 1), b.AtLeast(all.Z, .5f));
        b.Output("Color", b.Four(b.Saturate(when), b.Saturate(slope.Y * .5f + .5f), b.Saturate(rises.Y * .5f + .5f), b.Saturate(shape * (thick * .5f + .5f))));
        return b.Snapshot;
    }

    private static V Columns(Builder b, V crystals)
    {
        var root = b.Power(crystals, .5f) - .001f;
        return b.Floor(root) + 1;
    }

    // ---- Snow Crystal Look

    private static GraphSnapshot Look()
    {
        var b = new Builder("SnowCrystalLook");
        b.Block("Which crystal", "The Particle Seed chooses the crystal, how it is turned, and whether it is mirrored.\nパーティクルのシードで、どの結晶か、どれだけ回すか、左右を反転するかが決まります。");
        var growth = b.Input("GroupInputFloat", "Growth", "float", 1d, "0: nothing yet. 1: the whole crystal. Wire the particle's age through a Curve to let it grow.", 0, 1);
        var turn = b.Input("GroupInputFloat", "Turn", "float", 0d, "Turns the crystal, in whole turns. The light stays in its place, which a turned sprite cannot do.");
        var light = b.Input("GroupInputVector4", "Light direction", "vector4", new[] { -.6, .8, 0, 0 }, "Where the light comes from in the picture: X right, Y up.");
        var colour = b.Input("GroupInputColor", "Colour", "color", new[] { .93, .975, 1, 1 }, "The bright side of the ice. Its alpha is the opacity.");
        var fresh = b.Input("GroupInputFloat", "Fresh ice", "float", 1d, "How bright the edge is where the crystal grows now.", 0, 4);
        var crystals = b.Input("GroupInputInt32", "Crystals", "int", 4, "The same number as Crystals of Snow Crystal.", 1, 64);
        var below = b.Input("GroupInputFloat", "Soft dot below", "float", 32d, "A crystal smaller than so many pixels is drawn as a soft dot, because its thin arms would glitter. 0: never.", 0, 256);
        var own = b.Fraction(b.Seed() * b.Constant(7.13f, 31.71f, 97.37f, 211.93f), "Own numbers");
        var angle = (turn + own.X) * 6.28318531f;
        var (sin, cos) = (b.Sin(angle), b.Cos(angle));
        var mirror = b.AtLeast(own.Y, .5f) * 2 - 1;
        // The place and the direction of the light are turned together: a material has few registers.
        var unit = light / b.Max(b.Power(light.X * light.X + light.Y * light.Y, .5f), .001f);
        var from = b.Uv() - .5f;
        var turned = (b.Four(from.X, -1 * from.Y, unit.X, unit.Y) * cos + b.Four(-1 * from.Y, -1 * from.X, unit.Y, -1 * unit.X) * sin) * b.Four(mirror, b.Constant(1), mirror, b.Constant(1));
        var columns = Columns(b, crystals);
        var number = b.Floor(own.Z * crystals);
        var row = b.Floor((number + .5f) / columns);
        var inside = b.Clamp(turned * b.Constant(1, -1, 0, 0) + .5f, .01f, .99f);
        var picture = b.Texture((inside + b.Two(number - row * columns, row)) / columns);

        b.Block("Light", "The slope of the ice against the light, steep edges and thick ice are white; thin ice is blue and lets more through.\n光に向いた傾き、急なふち、厚い氷は白くなります。薄い氷は青く、後ろが透けます。");
        var slope = (picture * 2 - 1) * 5;
        var lit = b.Clamp(-1 * (slope.Y * turned.Z + slope.Z * turned.W), -.25f, 1.3f);
        var steep = b.Min(b.Power(slope.Y * slope.Y + slope.Z * slope.Z, .5f), 1);
        var thick = b.Saturate(slope.W / 5);
        var left = growth * 1.02f - picture.X;
        var young = b.Saturate(1 - left * 10) * fresh * b.Saturate((1 - growth) * 20);
        var white = .16f + .22f * thick + .62f * lit + .34f * steep + .55f * young;

        b.Block("Crystal or dot", "What is older than Growth can be seen. Where the crystal gets smaller than Soft dot below, it fades into a soft dot.\nGrowth より前に凍った所だけが見えます。「小さな点にする大きさ」より小さく見えるときは、やわらかい点に変わります。");
        var shape = b.Smoothstep(picture.W, .26f, .5f) * b.Saturate(left * 80);
        var deep = b.Constant(.2f, .42f, .74f, 1);
        var tone = b.Power(b.Saturate(white), .85f);
        var ice = b.Pick(deep * colour, colour, tone) + b.Saturate(white - 1) * b.Constant(.6f, .6f, .6f, 0);
        var opacity = shape * b.Saturate(.36f + .72f * white);
        var size = b.PixelSize();
        var far = b.Saturate((b.Power(size.X * size.Y, .5f) * below - .75f) * 2); // the mean of both sides: a tilted flake is narrow, and still a crystal
        var dot = b.Saturate(1 - b.Radial() * 2 / b.Max(growth, .05f));
        dot = dot * dot * (3 - 2 * dot) * .6f;
        var seen = b.Pick(ice, colour * .9f, far);
        b.Output("Color", b.Four(seen.X, seen.Y, seen.Z, b.Pick(opacity, dot, far) * colour.W));
        return b.Snapshot;
    }

    // ---- A value of the graph, with arithmetic

    private readonly record struct V(Builder Graph, Guid Node, string? Port)
    {
        public V Out(string port) => this with { Port = port };
        public V X => Graph.Lane(this, 0);
        public V Y => Graph.Lane(this, 1);
        public V Z => Graph.Lane(this, 2);
        public V W => Graph.Lane(this, 3);
        public static V operator +(V a, V b) => a.Graph.Node("ImageAdd", null, [a, b]);
        public static V operator -(V a, V b) => a.Graph.Node("ImageSubtract", null, [a, b]);
        public static V operator *(V a, V b) => a.Graph.Node("ImageMultiply", null, [a, b]);
        public static V operator /(V a, V b) => a.Graph.Node("ImageDivide", null, [a, b]);
        public static V operator +(V a, float b) => a + a.Graph.Constant(b);
        public static V operator +(float a, V b) => b + a;
        public static V operator -(V a, float b) => a - a.Graph.Constant(b);
        public static V operator -(float a, V b) => b.Graph.Constant(a) - b;
        public static V operator *(V a, float b) => a * a.Graph.Constant(b);
        public static V operator *(float a, V b) => b * a;
        public static V operator /(V a, float b) => a * (1 / b);
        public static V operator /(float a, V b) => b.Graph.Constant(a) / b;
    }

    private sealed class Builder(string module)
    {
        private readonly List<GraphNodeSnapshot> _nodes = [];
        private readonly List<GraphConnectionSnapshot> _wires = [];
        private readonly List<GroupExposedItem> _exposed = [];
        private readonly List<(Guid Id, string Title, string Text)> _blocks = [];
        private readonly Dictionary<Guid, Guid> _frames = [];
        // The same step twice is one node, in each block for itself.
        private readonly Dictionary<string, V> _known = [];

        private Guid Id(string name) => new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.{module}.v1:{name}")).AsSpan(0, 16), bigEndian: true);
        public void Block(string title, string text) => _blocks.Add((Id("block:" + title), title, text));

        /// <summary>The graph with a frame around each block. A graph of a picture has no named reroutes, so the values go from block to block by wire.</summary>
        public GraphSnapshot Snapshot
        {
            get
            {
                var comment = GraphNodeDefinition.Find(GraphNodeKind.Comment)!;
                var nodes = Project.SnapshotLayout.Arrange([.. _nodes, .. _blocks.Select(block => new GraphNodeSnapshot(block.Id, comment.Kind, block.Title, 0, 0, comment.PortType, comment.PortCategory,
                    Parameters: [Value("text", "string", block.Text)]))], _wires, _frames);
                return new(nodes, _wires.ToArray()) { ExposedItems = _exposed.ToArray() };
            }
        }

        private static NodeParameterSnapshot Value(string id, string type, object value) => new(id, type, JsonSerializer.SerializeToElement(value));

        private V Put(string kind, string name, IReadOnlyList<NodeParameterSnapshot> values, string? port)
        {
            var definition = GraphNodeDefinition.Find(new(kind))!;
            var id = Id($"node:{_nodes.Count}:{kind}");
            _nodes.Add(new(id, definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, Parameters: values));
            _frames[id] = _blocks[^1].Id;
            return new(this, id, port);
        }

        public V Node(string kind, string? name, V[] inputs, params (string Id, string Type, object Value)[] values)
        {
            var definition = GraphNodeDefinition.Find(new(kind))!;
            var key = $"{_blocks.Count}|{kind}|{string.Join('|', inputs.Select(input => input.Node + "." + input.Port))}|{JsonSerializer.Serialize(values.Select(value => value.Value))}";
            if (name is null && _known.TryGetValue(key, out var known)) return known;
            var made = Put(kind, name ?? definition.Name, [.. values.Select(value => Value(value.Id, value.Type, value.Value))], "value");
            for (var n = 0; n < inputs.Length; n++) _wires.Add(new(inputs[n].Node, made.Node, definition.InputPorts![n].Id, inputs[n].Port));
            return _known[key] = made;
        }

        public V Input(string kind, string name, string type, object value, string description, double? least = null, double? most = null, double? step = null)
        {
            var input = Put(kind, name, [Value("value", type, value)], null);
            _exposed.Add(new(Id("exposed:" + name), name, description, "Snow", _exposed.Count, "parameter", [new(input.Node, "value")], least, most, step));
            return input;
        }
        public void Output(string name, V source) => _wires.Add(new(source.Node, Put("GroupOutputVector4", name, [], null).Node, null, source.Port));

        public V Lane(V of, int lane)
        {
            // Nodes that have an output for each channel give it themselves.
            var source = _nodes.Single(node => node.Id == of.Node);
            return of.Port == "value" && source.Kind.Value is "ImageLastPicture" or "ImagePixelSize" && lane < (source.Kind.Value == "ImagePixelSize" ? 2 : 4)
                ? of.Out("xyzw"[lane].ToString()) : Node("ImageChannel", null, [of], ("channel", "int", lane));
        }
        public V Constant(float all) => Constant(all, all, all, all);
        public V Constant(float red, float green, float blue, float alpha) =>
            Node("ImageConstant", null, [], ("red", "float", red), ("green", "float", green), ("blue", "float", blue), ("alpha", "float", alpha));
        public V Uv() => Node("ImageUV", null, []);
        public V Seed() => Node("ImageParticleSeed", null, []);
        public V PixelSize() => Node("ImagePixelSize", null, []);
        public V Radial() => Node("ImageRadial", null, [Uv()], ("centerU", "float", .5f), ("centerV", "float", .5f), ("scale", "float", 1f));
        public V Two(V x, V y) => Node("ImageComposeVector2", null, [x, y]);
        public V Four(V x, V y, V z, V w) => Node("ImageComposeVector4", null, [x, y, z, w]);
        public V Max(V a, V b) => Node("ImageMax", null, [a, b]);
        public V Max(V a, float b) => Max(a, Constant(b));
        public V Min(V a, V b) => Node("ImageMin", null, [a, b]);
        public V Min(V a, float b) => Min(a, Constant(b));
        public V Power(V a, float b) => Node("ImagePower", null, [a], ("power", "float", b));
        public V Clamp(V a, float least, float most) => Min(Max(a, least), most);
        public V Sin(V a) => Node("ImageSin", null, [a]);
        public V Cos(V a) => Node("ImageCos", null, [a]);
        public V Saturate(V a) => Node("ImageSaturate", null, [a]);
        public V Fraction(V a, string? name = null) => Node("ImageFraction", name, [a]);
        public V Floor(V a) => a - Fraction(a);
        /// <summary>a where t is 0, b where it is 1.</summary>
        public V Pick(V a, V b, V t) => a + (b - a) * t;
        /// <summary>1 where a is b or more, else 0.</summary>
        public V AtLeast(V a, V b) => Node("ImageStep", null, [a, b]);
        public V AtLeast(V a, float b) => AtLeast(a, Constant(b));
        public V Smoothstep(V a, float from, float to) => Node("ImageSmoothstep", null, [a], ("lower", "float", from), ("upper", "float", to));
        public V Texture(V uv) => Node("ImageTextureSample", "Crystals", [uv]);
        public V Noise(string name, V uv) => Node("ImageNoise", name, [uv], ("noise", "string", "white"), ("scaleU", "int", 4096), ("scaleV", "int", 4096), ("seed", "int", 542));
        public V LastPicture(string name, int right, int up, V? uv = null, V? picture = null, string between = "nearest") =>
            Node("ImageLastPicture", name, uv is { } place ? [place, picture!.Value] : [], ("cellsRight", "int", right), ("cellsUp", "int", up), ("betweenCells", "string", between));
        public V Ramp(string name, V at, params (float At, float Red, float Green, float Blue, float Alpha)[] keys)
        {
            var op = PictureColorRamp.Write(ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.ColorRampKind, 0),
                keys.Select(key => new PictureColorKey(key.At, key.Red, key.Green, key.Blue, key.Alpha)), Array.IndexOf(ProceduralResourceSchema.PixelMode(ProceduralResourceSchema.ColorRampKind)!.Value.Names, "step"));
            var ramp = Node("ImageColorRamp", name, [at]);
            var index = _nodes.FindIndex(node => node.Id == ramp.Node);
            _nodes[index] = _nodes[index] with { Parameters = ProceduralPixelGraph.WithOperation(_nodes[index], op) };
            return ramp;
        }
    }
}
