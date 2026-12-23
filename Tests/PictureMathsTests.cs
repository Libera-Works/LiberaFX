using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Procedural;
using LiberaFx.Views.Procedural;
using static NoiseCardTests;

/// <summary>
/// #114: the maths nodes of every graph in a picture's graph: their numbers against the same maths written here, also for vectors as
/// large as a register, tiny ones and zero, and their names, which are those of the shared nodes. <see cref="Create"/> makes the
/// effect whose texture has all of them, for the comparison of the CPU picture with an engine's.
/// </summary>
internal static class PictureMathsTests
{
    /// <summary>The effect that --procedural-fixtures writes.</summary>
    public const string Name = "PictureMaths";
    /// <summary>The effect that is green where an engine gets the numbers written here, and red where not, as with <see cref="TileCellFixture"/>.</summary>
    public const string NumbersName = "PictureMathsNumbers";
    private const float Limit = 65504;
    private const uint Abs = 63, Fraction = 65, Sin = 66, Cos = 67, Break = 73;

    private static readonly float[][] Vectors =
    [
        [.3f, -.4f, 1.2f, .5f], [3, 4, 12, 84], [-2.75f, .5f, 7.25f, -1], [0, 0, 0, 0], [0, 0, 0, 2], [Limit, -Limit, Limit, Limit], [60000, 25000, 1, 0],
        [1e-6f, 2e-6f, -2e-6f, 0], [3e-12f, 0, 4e-12f, 0], [1, 0, 0, 0], [0, -1, 0, 0], [Limit, 1e-6f, 0, 0]
    ];

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static ProceduralPixelOperation Op(uint kind, uint a, uint b = 0, uint c = 0, int mode = 0, params float[] values)
    {
        var op = ProceduralResourceSchema.CreatePixel(kind, a) with { InputB = b, InputC = c, Mode = mode };
        return op with { Values = [.. op.Values.Select((value, index) => index < values.Length ? values[index] : value)] };
    }

    /// <summary>With a folder it also writes pictures of the cards.</summary>
    public static void Run(string? folder)
    {
        TestEnvironment.NativeLibrary();
        Names();
        Screen(folder);
        foreach (var a in Vectors)
        {
            One("Abs", Abs, a, MathF.Abs);
            One("Fraction", Fraction, a, x => x - MathF.Floor(x));
            One("Sin", Sin, a, MathF.Sin);
            One("Cos", Cos, a, MathF.Cos);
            // Values of the node in place of wires.
            Is("Divide by a value", [Op(ProceduralResourceSchema.DivideKind, 1, values: [4])], a, a, [.. a.Select(x => x / 4)]);
            Is("Divide by 0", [Op(ProceduralResourceSchema.DivideKind, 1, values: [0])], a, a, [0, 0, 0, 0]);
            Is("Clamp to values", [Op(ProceduralResourceSchema.ClampKind, 1, values: [-.25f, 2])], a, a, [.. a.Select(x => Math.Clamp(x, -.25f, 2))]);
            Is("Step at a value", [Op(ProceduralResourceSchema.StepKind, 1, values: [.5f])], a, a, [.. a.Select(x => x >= .5f ? 1f : 0)]);
            Is("Remap", [Op(ProceduralResourceSchema.RemapKind, 1, values: [-1, 3, 10, 20])], a, a, [.. a.Select(x => Limited(10 + (x + 1) / 4 * 10))]);
            Is("Remap without width", [Op(ProceduralResourceSchema.RemapKind, 1, values: [2, 2, 10, 20])], a, a, [10, 10, 10, 10]);
            Is("Mask", [Op(ProceduralResourceSchema.MaskKind, 1, values: [3, 1, 1, 0])], a, a, [a[3], a[1], a[1], a[0]]);
            for (var lane = 0; lane < 4; ++lane)
                Is($"Break {lane}", [Op(Break, 1)], a, a, [a[lane], a[lane], a[lane], a[lane]], lane);
            for (var mode = 0; mode < 3; ++mode)
            {
                var part = a.Take(mode + 2).Select(x => (double)x).ToArray();
                var length = Math.Sqrt(part.Sum(x => x * x));
                var shown = Limited(length);
                Is($"Length {mode + 2}", [Op(ProceduralResourceSchema.LengthKind, 1, mode: mode)], a, a, [shown, shown, shown, shown]);
                float Unit(int lane) => lane < part.Length ? length == 0 ? 0 : (float)(part[lane] / length) : lane == 3 ? 1 : 0;
                Is($"Normalize {mode + 2}", [Op(ProceduralResourceSchema.NormalizeKind, 1, mode: mode)], a, a, [Unit(0), Unit(1), Unit(2), Unit(3)]);
            }
            foreach (var b in Vectors)
            {
                Is("Divide", [Op(ProceduralResourceSchema.DivideKind, 1, 2)], a, b, [.. a.Zip(b, (x, y) => y == 0 ? 0 : Limited((double)x / y))]);
                Is("Step", [Op(ProceduralResourceSchema.StepKind, 1, 2)], a, b, [.. a.Zip(b, (x, y) => x >= y ? 1f : 0)]);
                for (var mode = 0; mode < 3; ++mode)
                {
                    var dot = a.Zip(b, (x, y) => (double)x * y).Take(mode + 2).ToArray();
                    // The products of the lanes after the second go through a register first, which limits them: only sums that fit are compared.
                    if (dot.Any(x => Math.Abs(x) > Limit)) continue;
                    var sum = Limited(dot.Sum());
                    Is($"Dot {mode + 2}", [Op(ProceduralResourceSchema.DotKind, 1, 2, mode: mode)], a, b, [sum, sum, sum, sum], room: dot.Max(Math.Abs));
                }
                double[] products = [(double)a[1] * b[2], (double)a[2] * b[1], (double)a[2] * b[0], (double)a[0] * b[2], (double)a[0] * b[1], (double)a[1] * b[0]];
                if (products.All(x => Math.Abs(x) <= Limit))
                    Is("Cross", [Op(ProceduralResourceSchema.CrossKind, 1, 2)], a, b,
                        [Limited(products[0] - products[1]), Limited(products[2] - products[3]), Limited(products[4] - products[5]), 1], room: products.Max(Math.Abs));
            }
        }
        TileCellFixture.Colours(Checks(false), out var green, out var red);
        Require(green > 16000 && red == 0, $"Core does not get the numbers of the engines' check: {green} green and {red} red pixels");
        TileCellFixture.Colours(Checks(true), out green, out red);
        Require(green == 0 && red > 16000, $"a wrong number is not seen: {green} green and {red} red pixels");
        SpawnableGroupPackage.Compile(CreateNumbers());
        var recipe = Picture();
        ProceduralResourceSchema.Validate(recipe, "ProceduralTexture");
        var pixels = NoiseKindPictures.Render(recipe, 64).Pixels;
        Require(pixels.Chunk(4).Select(pixel => BitConverter.ToInt32(pixel)).Distinct().Count() > 200, "the picture of all maths nodes has contrast");
        Console.WriteLine("Picture maths passed: 14 nodes, names of the shared nodes, values and wires, large, tiny and zero vectors.");

        void One(string name, uint kind, float[] a, Func<float, float> value) => Is(name, [Op(kind, 1)], a, a, [.. a.Select(value)]);
    }

    private static float Limited(double value) => (float)Math.Clamp(value, -Limit, Limit);

    // The node behind two constants. The compiler calculates none of these steps itself: the numbers are Core's.
    private static void Is(string name, ProceduralPixelOperation[] node, float[] a, float[] b, float[] expected, int output = 0, double room = 0)
    {
        var got = At(Material([Op(1, 0, values: a), Op(1, 0, values: b), Op(node[0].Kind, 1, node[0].InputB, node[0].InputC, node[0].Mode, node[0].Values)], PixelSource.Of(3, output)), .3f, .7f);
        for (var lane = 0; lane < 4; ++lane)
            Require(Math.Abs(got[lane] - expected[lane]) <= 2e-6 * Math.Max(Math.Max(Math.Abs(expected[lane]), room), name is "Sin" or "Cos" or "Remap" ? 50 : 1e-12),
                $"{name} of ({string.Join(", ", a)}) and ({string.Join(", ", b)}): channel {lane} is {got[lane]:R}, not {expected[lane]:R}");
    }

    // The cards: numbers for the inputs without a wire, and a wire takes the number's place.
    private static void Screen(string? folder)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
        ProceduralPixelOperation[] operations = [Op(ProceduralResourceSchema.NoiseKind, 0), Op(ProceduralResourceSchema.ClampKind, 1, values: [.2f, .8f]),
            Op(ProceduralResourceSchema.NormalizeKind, 2, mode: 1), Op(ProceduralResourceSchema.MaskKind, 3, values: [1, 0, 2, 3]), Op(ProceduralResourceSchema.RemapKind, 4)];
        graph.ApplyProceduralRecipe(graph.GetNode(id), new ProceduralRecipe { Operations = operations, OutputRegister = 5 });
        ProceduralPixelOperation[] Now() => ProceduralResourceSchema.ReadEffective(graph.CreateSnapshot().Nodes.Single(node => node.Id == id)).Operations;
        Require(Now().Select(op => (op.Kind, op.Mode, string.Join(",", op.Values))).SequenceEqual(operations.Select(op => (op.Kind, op.Mode, string.Join(",", op.Values)))), "maths nodes come back as they were saved");
        var view = new ProceduralWorkspaceView();
        var window = new Window { Content = view, Width = 1100, Height = 1100, ShowActivated = false };
        window.Show();
        try
        {
            view.Open(graph, id);
            string Label(uint kind, int value) => LocalizationService.Shared.GetOrDefault(ProceduralResourceSchema.PixelLabelKey(kind, ProceduralResourceSchema.PixelParameterName((int)kind, value)!),
                ProceduralResourceSchema.PixelLabelName(kind, ProceduralResourceSchema.PixelParameterName((int)kind, value)!));
            foreach (var op in operations[1..])
            {
                view.SelectStage(op.Id);
                Pump(window, () => Labels(view).Contains(ImageNodeText.Title(ProceduralResourceSchema.PixelNames[op.Kind])), "the card has the node's name");
                if (folder is not null) Save(ProceduralResourceSchema.PixelNames[op.Kind]);
            }
            view.SelectStage(operations[1].Id);
            string[] numbers = [Label(ProceduralResourceSchema.ClampKind, 0), Label(ProceduralResourceSchema.ClampKind, 1)];
            Pump(window, () => numbers.All(Labels(view).Contains), "Clamp shows its two numbers");
            Require(!Now()[1].Values.SequenceEqual(new float[12]) && PictureCards.Uses(Now()[1], 0) && !PictureCards.Uses(Now()[1] with { InputB = 1 }, 0) && PictureCards.Uses(Now()[1] with { InputB = 1 }, 1),
                "a wire takes the place of its number");
        }
        finally { view.CloseWorkspace(); window.Close(); }

        void Save(string name)
        {
            Directory.CreateDirectory(folder);
            var settled = DateTime.UtcNow.AddSeconds(1);
            Pump(window, () => DateTime.UtcNow > settled, "settle");
            using var bitmap = new RenderTargetBitmap(new PixelSize(1100, 1100), new Vector(96, 96));
            bitmap.Render(view);
            bitmap.Save(Path.Combine(folder, $"maths-{name}-{LocalizationService.Shared.SelectedLanguage.Id}.png"), PngBitmapEncoderOptions.Default);
        }
    }

    private static void Names()
    {
        var text = LocalizationService.Shared;
        for (var kind = ProceduralResourceSchema.DivideKind; kind <= Break; ++kind)
        {
            var name = ProceduralResourceSchema.PixelNames[kind];
            var image = GraphNodeDefinition.Find(new("Image" + name))!;
            Require(ImageNodeText.Title(name) == text.GetOrDefault(image.DisplayNameKey, image.Name), name + " has one name in cards and Nodes");
            Require(image.DescriptionKey is { } key && text.Get(key) != key, name + " has a text");
            Require(image.InputPorts!.All(port => !string.IsNullOrEmpty(port.Name)) && image.OutputPorts!.All(port => !string.IsNullOrEmpty(port.Name)), name + " has names at its pins");
        }
        foreach (var shared in new[] { "Divide", "Clamp", "Abs", "Step", "Fraction", "Sin", "Cos" })
            Require(GraphNodeDefinition.Find(new(shared))! is var other && ImageNodeText.Title(shared) == text.GetOrDefault(other.DisplayNameKey, other.Name), shared + " is called as in the other graphs");
    }

    /// <summary>A picture that reads every maths node, each with a UV or a noise, so nothing is calculated before.</summary>
    public static ProceduralRecipe Picture()
    {
        var operations = new List<ProceduralPixelOperation>();
        uint Add(ProceduralPixelOperation op) { operations.Add(op); return (uint)operations.Count; }
        var noise = Add(Op(ProceduralResourceSchema.NoiseKind, 0));
        // Red and green go from -2 to 2 over the picture.
        var wide = Add(Op(ProceduralResourceSchema.RemapKind, 0, values: [0, 1, -2, 2]));
        var turned = Add(Op(ProceduralResourceSchema.MaskKind, wide, values: [1, 0, 0, 1]));
        uint[] parts =
        [
            Add(Op(ProceduralResourceSchema.DivideKind, wide, values: [3])), Add(Op(ProceduralResourceSchema.ClampKind, wide, values: [-.5f, .75f])),
            Add(Op(Abs, wide)), Add(Op(ProceduralResourceSchema.StepKind, noise, values: [.5f])), Add(Op(Fraction, wide)),
            Add(Op(Sin, wide)), Add(Op(Cos, wide)), Add(Op(ProceduralResourceSchema.DotKind, wide, noise, mode: 1)),
            Add(Op(ProceduralResourceSchema.CrossKind, wide, turned)), Add(Op(ProceduralResourceSchema.LengthKind, wide, mode: 0)), Add(Op(ProceduralResourceSchema.NormalizeKind, wide, mode: 2)),
            PixelSource.Of(Add(Op(Break, turned)), 1)
        ];
        // Every part counts a twelfth, so none hides another.
        var sum = parts[0];
        foreach (var part in parts[1..]) sum = Add(Op(17, sum, part));
        var result = Add(Op(ProceduralResourceSchema.RemapKind, sum, values: [-12, 12, 0, 1]));
        return ProceduralResourceSchema.Default("ProceduralTexture") with { Operations = [.. operations], OutputRegister = result };
    }

    public static GraphSnapshot CreateNumbers() => TileCellFixture.Create(() => Checks(false));

    // One check for each node; the differences are squared and added. 0 below a difference of 0.003 (a GPU's sine may be 0.001 off), 1 above 0.01.
    private static List<ProceduralPixelOperation> Checks(bool wrong)
    {
        var operations = new List<ProceduralPixelOperation>();
        uint Add(ProceduralPixelOperation op) { operations.Add(op); return (uint)operations.Count; }
        uint Row(params float[] values) => Add(Op(1, 0, values: values));
        var sum = 0u;
        void Expect(uint got, params float[] wanted)
        {
            var apart = Add(Op(19, got, Row(wanted)));
            var square = Add(Op(18, apart, apart));
            sum = sum == 0 ? square : Add(Op(17, sum, square));
        }
        var (a, b) = (Row(.3f, -.4f, 1.25f, -2.5f), Row(2, .5f, -1, 4));
        Expect(Add(Op(ProceduralResourceSchema.DivideKind, a, b)), .15f, -.8f, -1.25f, -.625f);
        Expect(Add(Op(ProceduralResourceSchema.DivideKind, b, values: [0])), 0, 0, 0, 0);
        Expect(Add(Op(ProceduralResourceSchema.ClampKind, a, values: [-.25f, 1])), .3f, -.25f, 1, -.25f);
        Expect(Add(Op(ProceduralResourceSchema.RemapKind, a, values: [-1, 1, 0, 1])), .65f, .3f, 1.125f, -.75f);
        Expect(Add(Op(Abs, a)), .3f, .4f, 1.25f, 2.5f);
        Expect(Add(Op(ProceduralResourceSchema.StepKind, a, values: [.3f])), 1, 0, 1, 0);
        Expect(Add(Op(Fraction, a)), .3f, .6f, .25f, .5f);
        Expect(Add(Op(Sin, a)), .29552f, -.38942f, .94898f, -.59847f);
        Expect(Add(Op(Cos, a)), .95534f, .92106f, .31532f, -.80114f);
        Expect(Add(Op(ProceduralResourceSchema.DotKind, a, b, mode: 2)), -10.85f, -10.85f, -10.85f, -10.85f);
        Expect(Add(Op(ProceduralResourceSchema.CrossKind, a, b)), -.225f, 2.8f, .95f, 1);
        Expect(Add(Op(ProceduralResourceSchema.LengthKind, Row(1, -2, 2, 4), mode: 2)), 5, 5, 5, 5);
        // Squares beyond the range of a register, and beyond that of a 16 bit float at the other end.
        Expect(Add(Op(ProceduralResourceSchema.NormalizeKind, Row(-60000, 0, 45000, 9), mode: 1)), -.8f, 0, .6f, 1);
        Expect(Add(Op(ProceduralResourceSchema.NormalizeKind, Row(3e-6f, -4e-6f), mode: 0)), .6f, -.8f, 0, 1);
        Expect(Add(Op(ProceduralResourceSchema.NormalizeKind, Row(0, 0, 0, 0), mode: 2)), 0, 0, 0, 0);
        Expect(Add(Op(ProceduralResourceSchema.MaskKind, a, values: [2, 0, 0, 1])), 1.25f, .3f, .3f, -.4f);
        Expect(PixelSource.Of(Add(Op(Break, a)), 2), 1.25f, 1.25f, 1.25f, wrong ? 1.27f : 1.25f);
        // The largest of the channels, in all of them.
        var channels = Enumerable.Range(0, 4).Select(channel => Add(Op(28, sum, values: [channel]))).ToArray();
        var worst = channels.Aggregate((left, right) => Add(Op(21, left, right)));
        Add(Op(26, worst, values: [1e-5f, 1e-4f]));
        return operations;
    }

    public static GraphSnapshot Create()
    {
        var sample = ProceduralSamples.Create("Slash");
        return sample with { Nodes = [.. sample.Nodes.Select(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralTexture"
            ? ProceduralGraph.WithRecipe(node with { ChildGraph = null }, Picture()) : node)] };
    }
}
