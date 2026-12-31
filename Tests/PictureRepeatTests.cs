using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using System.Text.Json;

namespace LiberaFx.Tests;

/// <summary>
/// #542: a Procedural Texture that repeats, from the saved graph to the pixels, against the same rule written out here without any of its shortcuts.
/// Core's own test (PixelRepeatTests.cpp) compares the quick way with the interpreter, bit by bit.
/// </summary>
internal static partial class PictureRepeatTests
{
    private const uint Constant = 1, Uv = 0, Time = 2, Radial = 5, Add = 17, Multiply = 18, Subtract = 19, Min = 20, Max = 21, Compose2 = 40, StepKind = ProceduralResourceSchema.StepKind,
        Last = ProceduralResourceSchema.LastPictureKind, Noise = ProceduralResourceSchema.NoiseKind;
    private const int NumberOutput = 5;
    private static readonly ILookup<Guid, GraphConnectionSnapshot> NoWires = Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId);

    public static void Run()
    {
        Square();
        SixFold();
        SnowCrystal();
        Blended();
        SeveralPictures();
        Kept();
        Refused();
        Graph();
        Export();
        Editor();
        Console.WriteLine("Repeated pictures passed: square and six-fold steps against a plain calculation, a snow crystal, blending, several pictures, the store, refusals, the graph, an export, the editor beside them.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Repeated pictures: " + message);
    }

    private static void Refuses(Action action, params string[] parts)
    {
        try { action(); }
        catch (InvalidDataException error)
        {
            foreach (var part in parts) Require(error.Message.Contains(part, StringComparison.Ordinal), $"'{error.Message}' does not say '{part}'.");
            return;
        }
        throw new InvalidOperationException("Repeated pictures: this is not refused: " + string.Join(", ", parts));
    }

    private static ProceduralPixelOperation Op(uint kind, uint a = 0, uint b = 0, params float[] values)
    {
        var op = ProceduralResourceSchema.CreatePixel(kind, 0) with { InputA = a, InputB = b };
        values.CopyTo(op.Values, 0);
        return op;
    }

    private static ProceduralPixelOperation Beside(int right, int up, int between = 1) => Op(Last, 0, 0, right, up) with { Mode = between };

    /// <summary>A list of operations that grows; each call gives the row.</summary>
    private sealed class Steps
    {
        public List<ProceduralPixelOperation> All { get; } = [];
        public uint Add(ProceduralPixelOperation op) { All.Add(op); return (uint)All.Count; }
        public uint Sum(IEnumerable<uint> rows) => rows.Aggregate((a, b) => Add(Op(PictureRepeatTests.Add, a, b)));
        public ProceduralRecipe Recipe(uint output, ProceduralRepeat? repeat) => new() { Operations = [.. All], OutputRegister = output, Repeat = repeat };
    }

    private static GraphNodeSnapshot Texture(ProceduralRecipe recipe, string kind = "ProceduralTexture")
    {
        var definition = GraphNodeDefinition.Find(new(kind))!;
        return ProceduralGraph.WithRecipe(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory), recipe);
    }

    private static PixelProgram Program(ProceduralRecipe recipe)
    {
        // Through the saved graph, so the slots and the settings are read back too.
        var texture = Texture(recipe);
        return PixelProgramCompiler.Compile("ProceduralTexture", ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(texture)), texture, NoWires);
    }

    private static Func<float, float, float[]> Picture(ProceduralRecipe recipe)
    {
        var evaluator = new ProceduralPixelEvaluator(Program(recipe).Encode("ProceduralTexture", recipe), new float[ProceduralPixelEvaluator.ParticleValues]);
        return (u, v) =>
        {
            var rgba = new float[4];
            evaluator.Sample(u, v, 0, rgba);
            return rgba;
        };
    }

    // The game of life: whole numbers, so every cell must be right.
    private static void Square()
    {
        const int cells = 20, count = 30;
        foreach (var keepsStart in new[] { false, true })
        {
            var steps = new Steps();
            // Start: a noise above a border, so 0 and 1.
            var noise = steps.Add(Op(Noise, 0, 0, 9, 9) with { Mode = 0, Seed = 7 });
            var start = steps.Add(Op(StepKind, noise, 0, .55f));
            var around = new List<uint>();
            for (var up = -1; up <= 1; ++up)
                for (var right = -1; right <= 1; ++right)
                    if (right != 0 || up != 0) around.Add(steps.Add(Beside(right, up)));
            var sum = steps.Sum(around);
            var own = steps.Add(Beside(0, 0));
            // Alive with three neighbours, or with two if it was alive: sum + own / 2 is from 2.5 to 3.5.
            var half = steps.Add(Op(Multiply, own, steps.Add(Op(Constant, 0, 0, .5f, .5f, .5f, .5f))));
            var number = steps.Add(Op(Add, sum, half));
            var next = steps.Add(Op(Subtract, steps.Add(Op(StepKind, number, 0, 2.25f)), steps.Add(Op(StepKind, number, 0, 3.75f))));
            var repeat = new ProceduralRepeat { Start = start, Next = next, Steps = count, Cells = cells, KeepsStart = keepsStart };
            var first = Picture(steps.Recipe(start, null));
            var made = Picture(steps.Recipe(steps.Add(Beside(0, 0)), repeat));
            var up2 = Picture(steps.Recipe(steps.Add(Beside(3, 2)), repeat));

            float At(int cell) => (cell + .5f) / cells;
            var plain = new int[cells, cells];
            for (var y = 0; y < cells; ++y) for (var x = 0; x < cells; ++x) plain[x, y] = (int)first(At(x), At(y))[0];
            for (var step = 0; step < count; ++step)
            {
                var after = new int[cells, cells];
                for (var y = 0; y < cells; ++y)
                    for (var x = 0; x < cells; ++x)
                    {
                        var alive = 0;
                        for (var dy = -1; dy <= 1; ++dy)
                            for (var dx = -1; dx <= 1; ++dx)
                            {
                                var (a, b) = (x + dx, y + dy);
                                if (dx == 0 && dy == 0) continue;
                                alive += !keepsStart ? plain[(a + cells) % cells, (b + cells) % cells]
                                    : a is >= 0 and < cells && b is >= 0 and < cells ? plain[a, b] : (int)first(At(a), At(b))[0];
                            }
                        after[x, y] = alive == 3 || alive == 2 && plain[x, y] == 1 ? 1 : 0;
                    }
                plain = after;
            }
            var living = 0;
            for (var y = 0; y < cells; ++y)
                for (var x = 0; x < cells; ++x)
                {
                    living += plain[x, y];
                    Require(made(At(x), At(y)).All(value => value == plain[x, y]), $"cell {x}, {y} is {made(At(x), At(y))[0]}, not {plain[x, y]} (keeps start: {keepsStart}).");
                    var (a, b) = keepsStart ? (Math.Clamp(x + 3, 0, cells - 1), Math.Clamp(y - 2, 0, cells - 1)) : ((x + 3) % cells, (y - 2 + cells) % cells);
                    Require(up2(At(x), At(y))[0] == plain[a, b], $"three cells right of and two above {x}, {y} (keeps start: {keepsStart}).");
                }
            Require(living is > 10 and < cells * cells / 2, $"the pattern lives ({living}).");
        }
    }

    // Ice beside exactly one ice cell freezes (Packard's rule): a crystal in whole numbers.
    private static (Steps Steps, ProceduralRepeat Repeat) Crystal(int cells, int count)
    {
        var steps = new Steps();
        var start = steps.Add(Op(Subtract, steps.Add(Op(Constant)), steps.Add(Op(StepKind, steps.Add(Op(Radial, 0, 0, .5f, .5f, 1)), 0, .1f / cells))));
        var sum = steps.Sum(new[] { (1, 0), (-1, 0), (0, 1), (0, -1), (1, -1), (-1, 1) }.Select(place => steps.Add(Beside(place.Item1, place.Item2))));
        var one = steps.Add(Op(Subtract, steps.Add(Op(StepKind, sum, 0, .5f)), steps.Add(Op(StepKind, sum, 0, 1.5f))));
        var next = steps.Add(Op(Max, steps.Add(Beside(0, 0)), one));
        return (steps, new() { Start = start, Next = next, Steps = count, Cells = cells, SixFold = true });
    }

    private static HashSet<(int, int)> PlainCrystal(int count)
    {
        var ice = new HashSet<(int X, int Y)> { (0, 0) };
        for (var step = 0; step < count; ++step)
        {
            var beside = new Dictionary<(int, int), int>();
            foreach (var (x, y) in ice)
                foreach (var (dx, dy) in new[] { (1, 0), (-1, 0), (0, 1), (0, -1), (1, -1), (-1, 1) }) beside[(x + dx, y + dy)] = beside.GetValueOrDefault((x + dx, y + dy)) + 1;
            ice.UnionWith(beside.Where(cell => cell.Value == 1).Select(cell => cell.Key));
        }
        return ice;
    }

    private static (float U, float V) Place(int cells, float x, float y) => (.5f + (x + y * .5f) / (2 * cells), .5f - y * .866025404f / (2 * cells));

    private static void SixFold()
    {
        const int cells = 40, count = 30;
        var (steps, repeat) = Crystal(cells, count);
        var ice = PlainCrystal(count);
        var random = new Random(3);
        foreach (var between in new[] { 0, 1 })
        {
            var made = Picture(steps.Recipe(steps.Add(Beside(0, 0, between)), repeat));
            var beside = Picture(steps.Recipe(steps.Add(Beside(2, 3, between)), repeat));
            for (var x = -cells; x <= cells; ++x)
                for (var y = -cells; y <= cells; ++y)
                {
                    if (Math.Abs(x + y) > cells) continue;
                    var (u, v) = Place(cells, x, y);
                    var wanted = ice.Contains((x, y)) ? 1 : 0;
                    Require(MathF.Abs(made(u, v)[0] - wanted) < 2e-3f, $"cell {x}, {y} is {made(u, v)[0]}, not {wanted} (between cells: {between}).");
                    if (between == 1) // off its middle it is still the nearest one
                        Require(made(u + (random.NextSingle() - .5f) * .8f / (2 * cells), v)[0] == wanted, $"near the middle of cell {x}, {y}.");
                    if (Math.Abs(x + 2) + Math.Abs(y + 3) < cells)
                        Require(MathF.Abs(beside(u, v)[0] - (ice.Contains((x + 2, y + 3)) ? 1 : 0)) < 2e-3f, $"two cells right of and three above {x}, {y}.");
                }
            Require(made(.01f, .01f)[0] == 0 && made(.99f, .99f)[0] == 0, "around the hexagon is what its rim is.");
        }
        Require(ice.Count > 500, "the crystal grows.");
        // The empty rings outside of the crystal are not kept.
        var rows = Program(steps.Recipe(steps.Add(Beside(0, 0)), repeat)).Constants.Length;
        Require(rows < (count + 4) * (count + 4) / 16 + 60, $"{rows} rows are kept.");
    }

    // One step of a ramp: between cells it goes on evenly.
    private static void Blended()
    {
        const int cells = 16;
        var steps = new Steps();
        var uv = steps.Add(Op(Uv));
        var same = steps.Add(Beside(0, 0));
        var repeat = new ProceduralRepeat { Start = uv, Next = same, Steps = 5, Cells = cells, KeepsStart = true };
        var smooth = Picture(steps.Recipe(steps.Add(Beside(0, 0, 0)), repeat));
        for (var n = 0; n <= 40; ++n)
        {
            var (u, v) = (n / 40f, 1 - n * n / 1600f);
            var rgba = smooth(u, v);
            Require(MathF.Abs(rgba[0] - Math.Clamp(u, .5f / cells, 1 - .5f / cells)) < 1e-4f && MathF.Abs(rgba[1] - Math.Clamp(v, .5f / cells, 1 - .5f / cells)) < 1e-4f, $"the blend at {u}, {v} is {rgba[0]}, {rgba[1]}.");
        }
        var hexagons = Picture(steps.Recipe(steps.Add(Beside(0, 0, 0)), repeat with { SixFold = true, Start = steps.Add(Op(Radial, 0, 0, .5f, .5f, 1)) }));
        for (var n = 0; n < 60; ++n)
        {
            var (u, v) = (.5f + .35f * MathF.Cos(n), .5f + .35f * MathF.Sin(n));
            // The distance to the middle is a cone: the blend is a little above it.
            Require(hexagons(u, v)[0] is > .3499f and < .3535f, $"the blend of hexagons at {u}, {v} is {hexagons(u, v)[0]}.");
        }
    }

    // Each picture has its own number from the first step on, and is chosen afterwards. Many cells need more than one curve.
    private static void SeveralPictures()
    {
        const int cells = 160, pictures = 3;
        var steps = new Steps();
        var number = PixelSource.Of(steps.Add(Beside(0, 0)), NumberOutput);
        var start = steps.Add(Op(Add, number, steps.Add(Op(Uv))));
        var chosen = steps.Add(Op(Constant));
        var next = steps.Add(Op(Add, steps.Add(Beside(1, 0)), steps.Add(Op(Constant, 0, 0, 2, 2, 2, 2))));
        for (var picture = 0; picture < pictures; ++picture)
        {
            steps.All[(int)chosen - 1] = steps.All[(int)chosen - 1] with { Values = [picture, 0, 0, 0, .. new float[8]] };
            var read = steps.Add(Beside(0, 0) with { InputB = chosen });
            var repeat = new ProceduralRepeat { Start = start, Next = next, Steps = 4, Cells = cells, Pictures = pictures };
            var made = Picture(steps.Recipe(read, repeat));
            foreach (var (x, y) in new[] { (0, 0), (17, 3), (159, 159), (120, 88), (0, 89), (155, 89), (90, 90) })
            {
                var rgba = made((x + .5f) / cells, (y + .5f) / cells);
                Require(MathF.Abs(rgba[0] - (picture + 8 + ((x + 4) % cells + .5f) / cells)) < 1e-3f && MathF.Abs(rgba[1] - (picture + 8 + (y + .5f) / cells)) < 1e-3f, $"picture {picture} at {x}, {y} is {rgba[0]}, {rgba[1]}.");
            }
            Require(Picture(steps.Recipe(PixelSource.Of(read, NumberOutput), repeat))(.5f, .5f)[0] == picture, "the number that is read.");
            Require(Picture(steps.Recipe(PixelSource.Of(read, 2), repeat))(.5f / cells, .5f / cells).All(value => MathF.Abs(value - (picture + 8 + .5f / cells)) < 1e-3f), "one channel is in all four.");
        }
    }

    private static void Kept()
    {
        var (steps, repeat) = Crystal(24, 20);
        // A seed of its own, so that no earlier run of this test has made it.
        var marked = steps.Add(Op(Multiply, repeat.Start, steps.Add(Op(Constant, 0, 0, 1, Random.Shared.NextSingle(), 1, 1))));
        repeat = repeat with { Start = marked };
        var recipe = steps.Recipe(steps.Add(Beside(0, 0)), repeat);
        var before = PictureRepeats.Calculated;
        var bytes = Program(recipe).Encode("ProceduralTexture", recipe);
        Require(PictureRepeats.Calculated == before + 1, "the first time it is calculated.");
        Require(Program(recipe).Encode("ProceduralTexture", recipe).AsSpan().SequenceEqual(bytes) && PictureRepeats.Calculated == before + 1, "then it is known.");
        // Another colour of the result is no other crystal.
        var tinted = steps.Recipe(steps.Add(Op(Multiply, steps.Add(Beside(0, 0)), steps.Add(Op(Constant, 0, 0, .2f, .5f, 1, 1)))), repeat);
        _ = Program(tinted);
        Require(PictureRepeats.Calculated == before + 1, "a change after the steps does not calculate them again.");
        PictureRepeats.Forget();
        Require(Program(recipe).Encode("ProceduralTexture", recipe).AsSpan().SequenceEqual(bytes) && PictureRepeats.Calculated == before + 1, "after a start it comes from the file.");
        // A file that is damaged is made again.
        foreach (var file in Directory.GetFiles(PictureRepeats.Folder)) File.WriteAllBytes(file, File.ReadAllBytes(file)[..20]);
        PictureRepeats.Forget();
        Require(Program(recipe).Encode("ProceduralTexture", recipe).AsSpan().SequenceEqual(bytes) && PictureRepeats.Calculated == before + 2, "a damaged file.");
        _ = Program(steps.Recipe((uint)recipe.Operations.Length, repeat with { Steps = 19 }));
        Require(PictureRepeats.Calculated == before + 3, "one step less is another picture.");
        // Nothing reads the last picture: nothing runs.
        _ = Program(steps.Recipe(1, repeat with { Steps = 18 }));
        Require(PictureRepeats.Calculated == before + 3 && ProceduralPixelCompilation.Compile(steps.Recipe(1, repeat)) is { Repeat: null, Operations.Length: 1 }, "steps that nobody reads do not run.");
    }

    private static void Refused()
    {
        var steps = new Steps();
        var start = steps.Add(Op(Constant));
        var last = steps.Add(Beside(0, 0) with { Name = "Old ice" });
        var next = steps.Add(Op(Multiply, last, start) with { Name = "Shrinks" });
        var repeat = new ProceduralRepeat { Start = start, Next = next, Steps = 3, Cells = 8 };
        Refuses(() => Program(steps.Recipe(next, null)), "'Shrinks' reads 'Old ice'", "Repeat");
        Refuses(() => Program(steps.Recipe(last, null)), "The Result reads 'Old ice'");
        Refuses(() => Program(steps.Recipe(last, repeat with { Start = next })), "'Old ice'", "Start");
        Refuses(() => Program(steps.Recipe(last, repeat with { Start = 0 })), "nothing is wired to Start");
        Refuses(() => Program(steps.Recipe(last, repeat with { Next = 0 })), "nothing is wired to Next");
        Refuses(() => Program(steps.Recipe(last, repeat with { Steps = 0 })), "0 steps", "[limit repeated-picture");
        Refuses(() => Program(steps.Recipe(last, repeat with { Cells = 257 })), "257 cells", "[limit repeated-picture");
        var many = new Steps();
        var (uv, number) = (many.Add(Op(Uv)), PixelSource.Of(many.Add(Beside(0, 0)), NumberOutput));
        Refuses(() => Program(many.Recipe(2, new() { Start = many.Add(Op(Add, uv, number)), Next = 2, Steps = 1, Cells = 256, Pictures = 2 })), "65536", "Last Picture", "cells");
        Refuses(() => Program(steps.Recipe(last, repeat with { Pictures = 65 })), "65 pictures", "[limit repeated-picture");
        var time = steps.Add(Op(Time) with { Name = "Clock" });
        Refuses(() => Program(steps.Recipe(last, repeat with { Next = steps.Add(Op(Add, last, time) with { Name = "Moves" }) })), "'Clock' moves with the time", "Next");
        var moved = steps.Add(Beside(0, 0) with { Name = "Elsewhere", InputA = steps.Add(Op(Uv)) });
        Refuses(() => Program(steps.Recipe(last, repeat with { Next = moved })), "'Elsewhere' has a wire", "Next");
        _ = Program(steps.Recipe(moved, repeat)); // after the steps a UV is fine
        Refuses(() => Program(steps.Recipe(steps.Add(Beside(17, 0) with { Name = "Far" }), repeat)), "'Far'", "-16 to 16");
        steps.All.RemoveAt(steps.All.Count - 1);
        Refuses(() => ProceduralResourceSchema.ReadEffective(Texture(steps.Recipe(last, null), "ProceduralMaterial")), "'Old ice'", "a material does not repeat");
        Refuses(() => ProceduralResourceSchema.ReadEffective(Texture(new Steps { All = { Op(Constant) } }.Recipe(1, repeat with { Start = 1, Next = 1 }), "ProceduralMaterial")), "Repeat of the Result belongs to a Procedural Texture");
        // A wire from the effect graph changes while the effect plays, and the steps have run long before.
        var texture = Texture(steps.Recipe(last, repeat));
        var recipe = ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(texture));
        var wired = recipe.Operations.First(op => op.Kind == Constant).Id;
        Refuses(() => PixelProgramCompiler.Compile("ProceduralTexture", recipe, texture, (id, block) => id == wired && block == 0 ? 1u : 0), "has a wire from the effect graph", "Start");
    }

    // A whole effect: a sprite whose material reads two repeated textures. Its package has their finished pictures, and no engine needs to know a new step.
    private static void Export()
    {
        var before = PictureRepeats.Calculated;
        var (one, other) = (Crystal(14, 9), Crystal(15, 11));
        // Not there from an earlier run.
        var tint = Op(Constant, 0, 0, 1, Random.Shared.NextSingle(), 1, 1);
        GraphNodeSnapshot Repeats((Steps Steps, ProceduralRepeat Repeat) made) =>
            Texture(made.Steps.Recipe(made.Steps.Add(Beside(0, 0, 0)), made.Repeat with { Start = made.Steps.Add(Op(Multiply, made.Repeat.Start, made.Steps.Add(tint with { Id = Guid.NewGuid() }))) }));
        GraphNodeSnapshot[] textures = [Repeats(one), Repeats(other)];
        var material = new ProceduralRecipe { Operations = [Op(30, 0, 0, 0), Op(30, 0, 0, 1), Op(Add, 1, 2)], OutputRegister = 3 };
        var graph = MaterialParameterFixtures.RendererGraph("cpu-sprite", material);
        var owner = graph.Nodes.Single(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial").Id;
        graph = graph with { Nodes = [.. graph.Nodes, .. textures], Connections = [.. graph.Connections, .. textures.Select((texture, slot) => new GraphConnectionSnapshot(texture.Id, owner, "texture" + slot, "value"))] };
        using var render = JsonDocument.Parse(SpawnableGroupPackage.Compile(graph).RootRenderConfiguration);
        Require(PictureRepeats.Calculated == before + 2, "each texture is calculated once for an export.");
        foreach (var texture in textures)
        {
            var bytes = render.RootElement.GetProperty("proceduralResources").EnumerateArray().Single(resource => resource.GetProperty("nodeId").GetGuid() == texture.Id).GetProperty("definition").GetBytesFromBase64();
            var steps = BitConverter.ToUInt32(bytes, 32);
            Require(steps > 10 && Enumerable.Range(0, (int)steps).All(step => BitConverter.ToSingle(bytes, 48 + step * 32) != (float)PixelStepKind.LastPicture), "an engine gets no step that it does not know.");
        }
    }

    private static void Graph()
    {
        var (steps, repeat) = Crystal(12, 9);
        repeat = repeat with { Pictures = 2, KeepsStart = true };
        var recipe = steps.Recipe(steps.Add(Op(Multiply, steps.Add(Beside(0, 0, 0)), steps.Add(Op(Constant)))), repeat);
        var texture = Texture(recipe);
        var read = ProceduralResourceSchema.ReadEffective(texture);
        Require(read.Repeat == repeat && read.Operations.Length == recipe.Operations.Length, "the graph keeps the steps.");
        Require(ProceduralResourceSchema.ReadEffective(Texture(steps.Recipe(1, null))).Repeat is null, "and there are none without them.");
        // The picture of a node that reads the last one is made after the steps; another has none.
        var ids = texture.ChildGraph!.Nodes.ToDictionary(node => node.Id);
        var product = texture.ChildGraph.Nodes.Last(node => node.Kind.Value == "ImageMultiply");
        var shown = ProceduralGraph.Showing(texture, product.Id);
        Require(ProceduralResourceSchema.ReadEffective(shown) is { Repeat.Steps: 9 } && ProceduralTexturePreview.Render(shown, 0, default, 32).Pixels.Any(value => value > 0), "the picture of a node after the steps.");
        var plain = texture.ChildGraph.Nodes.First(node => node.Kind.Value == "ImageConstant");
        Require(ProceduralResourceSchema.ReadEffective(ProceduralGraph.Showing(texture, plain.Id)).Repeat is null, "the picture of a node before them.");
    }
}
