using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using static LiberaFx.Tests.PixelProgramCompilerTests;

namespace LiberaFx.Tests;

/// <summary>
/// The compiler that leaves out steps (PixelIrPasses.cs) against itself without it: both programs run in Core, which has the
/// text of the engines' shaders. A picture must have the same numbers, also far outside the usual range and
/// when its values are computed again in another order.
/// </summary>
internal static class PixelProgramOptimiserTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Sample(byte[] program, nint rows, uint rowCount, float u, float v, double time, nint sampler, nint context, float[] particle, float[] rgba);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Texture(nint context, uint slot, float u, float v, nint rgba);

    private static readonly Texture Sampler = (_, slot, u, v, rgba) =>
    {
        Marshal.Copy([.5f + .5f * MathF.Sin(u * 9 + slot), .5f + .5f * MathF.Cos(v * 7), u * v * 40 - 3, .5f + .25f * MathF.Sin(u * 3 + v * 5)], 0, rgba, 4);
        return 0;
    };
    private static readonly float[] Particle = [.37f, .8f, 2.1f, .62f, .9f, .4f, 1.7f, .55f, .. Enumerable.Range(0, 16).Select(lane => lane * .13f - .4f)];
    // The last two are far outside a picture.
    private static readonly (float U, float V, double Time)[] Places = [.. Enumerable.Range(0, 40).Select(place => (place * .618034f % 1, place * .414214f % 1, place % 3 * 1.37)),
        (-7.25f, 90.5f, 11), (3e20f, -2e30f, 4)];

    private static readonly float[] Extremes = [0, 1, -1, .5f, 1e-6f, 1e-30f, 2, -.25f, 65504, -65504, 1e5f, -4e9f, 3e38f, -3e38f];

    public static void Run(string repository)
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            var sample = Marshal.GetDelegateForFunctionPointer<Sample>(NativeLibrary.GetExport(library, "libera_procedural_pixel_sample_particle"));
            Steps();
            var (fewer, before) = (0L, 0L);
            foreach (var asset in Assets(repository))
            {
                Same(sample, $"{asset.File} {asset.Node}", asset.Program, asset.Plain);
                SameNames(asset.File, asset.Program, asset.Plain);
                (fewer, before) = (fewer + asset.Program.Steps.Length, before + asset.Plain.Steps.Length);
            }
            foreach (var kind in Kinds()) Same(sample, kind.File, kind.Program, kind.Plain);
            var fitting = 0;
            for (var seed = 0; seed < 1500; ++seed)
            {
                var (nodes, output) = Wild(seed);
                var (made, plain) = (PixelProgramCompiler.Compile(nodes, output), PixelProgramCompiler.Compile(nodes, output, optimise: false));
                Rules(made);
                SameNames($"Wild {seed}", made, plain);
                Same(sample, $"Wild {seed}", made, plain);
                Same(sample, $"Wild {seed}, wires played", Play(made, nodes, seed), Play(plain, nodes, seed));
                ++fitting;
            }
            Again(sample);
            Folds(sample);
            Console.WriteLine($"Pixel program optimiser passed: {before} steps of the assets are {fewer}, {fitting} wild graphs have the same numbers.");
        }
        finally { NativeLibrary.Free(library); }
    }

    // What goes, and that no step does the work of two nodes (#395).
    private static void Steps()
    {
        void Makes(string name, PictureNode[] nodes, params string[] steps)
        {
            var program = PixelProgramCompiler.Compile(nodes, nodes.Length);
            var got = program.Steps.Select(step => step.Kind.ToString()).ToArray();
            Require(got.Order().SequenceEqual(steps.Order()), $"{name}: {string.Join(' ', got)}, not {string.Join(' ', steps)}.");
            Rules(program);
        }
        var (a, b, c) = (Noise(2, 4, 4, 1), Noise(2, 4, 4, 2), Noise(2, 4, 4, 3));
        PictureNode Two(PictureKind kind, int left, int right) => Node(kind, [left, right]);
        PictureNode Number(float number) => Node(PictureKind.Constant, [], number, number, number, number);
        Makes("scale and offset", [a, Number(3), Number(.5f), Two(PictureKind.Multiply, 1, 2), Two(PictureKind.Add, 4, 3), Node(PictureKind.Saturate, [5])], "Noise", "Multiply", "Add", "Saturate");
        Makes("a layer over another", [a, b, c, Node(PictureKind.Invert, [3]), Two(PictureKind.Multiply, 1, 4), Two(PictureKind.Multiply, 2, 3), Two(PictureKind.Add, 5, 6)],
            "Noise", "Noise", "Noise", "Subtract", "Multiply", "Multiply", "Add");
        Makes("nothing to do", [a, Number(1), Number(0), Two(PictureKind.Multiply, 1, 2), Two(PictureKind.Add, 3, 4), Node(PictureKind.Saturate, [5])], "Noise");
        Makes("a product of four", [a, b, c, Two(PictureKind.Multiply, 1, 2), Two(PictureKind.Multiply, 4, 3), Number(.3f), Two(PictureKind.Multiply, 5, 6)], "Noise", "Noise", "Noise", "Multiply", "Multiply", "Multiply");
        Makes("the largest of three", [a, b, c, Two(PictureKind.Max, 1, 2), Two(PictureKind.Max, 3, 4)], "Noise", "Noise", "Noise", "Max", "Max");
        Makes("a power", [a, Node(PictureKind.Power, [1], 3)], "Noise", "PowerPositive");
        Makes("a power of the UV", [Node(PictureKind.Power, [0], 3)], "Max", "Power");
        // Step is 1 - Less, and Invert does not look at what the node before it does.
        Makes("an inverted Step", [a, Node(PictureKind.Step, [1, 0], .3f), Node(PictureKind.Invert, [2])], "Noise", "Less", "Subtract", "Subtract");
        Makes("inverted twice", [a, Node(PictureKind.Invert, [1]), Node(PictureKind.Invert, [2])], "Noise", "Subtract", "Subtract");
        Makes("a layer that is off", [a, b, Number(0), Two(PictureKind.Multiply, 2, 3), Two(PictureKind.Add, 1, 4)], "Noise");
        Makes("two equal nodes", [a, b, Two(PictureKind.Multiply, 1, 2), Two(PictureKind.Multiply, 1, 2), Two(PictureKind.Add, 3, 4)], "Noise", "Noise", "Multiply", "Add");
        Makes("a wire", [a, Number(3) with { Wired = [15] }, Two(PictureKind.Multiply, 1, 2), Two(PictureKind.Add, 3, 1)], "Noise", "Multiply", "Add");
    }

    // #395: a node's own value and a wire that brings the same number draw the same picture. The compiler rounds a scale or a number of tiles, or
    // limits a distance; for a wire the program does it. Halves, below 0 too, are where two ways to round differ.
    private static void Folds(Sample sample)
    {
        float[] numbers = [.5f, 1.5f, 2.5f, 3.5f, 6.5f, 12.5f, -.5f, -1.5f, -2.5f, .49999997f, 2.4999998f, 0, 7];
        (uint Kind, int Value)[] places = [.. new[] { ProceduralResourceSchema.NoiseKind, ProceduralResourceSchema.CurlNoiseKind, ProceduralResourceSchema.TilesKind }
            .SelectMany(kind => new[] { (kind, 0), (kind, 1) }), (Kind("NormalMap"), 1), (Kind("SpriteFlipbookUV"), 0)];
        static uint Kind(string name) => (uint)Array.IndexOf([.. ProceduralResourceSchema.PixelNames], name);
        foreach (var (kind, value) in places)
            for (var mode = 0; mode < (ProceduralResourceSchema.PixelMode(kind)?.Names.Length ?? 1); ++mode)
                foreach (var number in numbers)
                {
                    var made = ProceduralResourceSchema.CreatePixel(kind, 0);
                    var values = (float[])made.Values.Clone();
                    values[value] = number;
                    var recipe = new ProceduralRecipe { Operations = [made with { Values = values, Mode = mode, Stretch = value == 1 }], OutputRegister = 1 };
                    var node = new GraphNodeSnapshot(Guid.NewGuid(), new GraphNodeKind(ProceduralResourceSchema.MaterialId), "", 0, 0, "", default);
                    PixelProgram Compiled(uint wired) => PixelProgramCompiler.Compile("ProceduralMaterial", recipe, node, (_, block) => block == 0 ? wired : 0);
                    Same(sample, $"{ProceduralResourceSchema.PixelNames[(int)kind]}, mode {mode}, value {value} = {number:R}", Compiled(0), Compiled(1u << value));
                }
    }

    /// <summary>A small graph of maths with numbers that no picture has, some of them wired.</summary>
    private static (PictureNode[] Nodes, int Output) Wild(int seed)
    {
        var random = new Random(seed);
        float Any() => random.Next(3) == 0 ? random.NextSingle() * 4 - 2 : Extremes[random.Next(Extremes.Length)];
        PictureKind[] kinds = [PictureKind.Add, PictureKind.Add, PictureKind.Multiply, PictureKind.Multiply, PictureKind.Subtract, PictureKind.Min, PictureKind.Max, PictureKind.Max,
            PictureKind.Lerp, PictureKind.Power, PictureKind.Saturate, PictureKind.Invert, PictureKind.Smoothstep, PictureKind.AlphaMask, PictureKind.Channel, PictureKind.Compose3, PictureKind.Step, PictureKind.Invert];
        var nodes = new List<PictureNode>();
        var size = 4 + random.Next(20);
        for (var index = 0; index < size; ++index)
        {
            // Mostly the newest, so that chains appear; 0 is the UV.
            int Earlier() => random.Next(2) == 0 ? index : random.Next(0, index + 1);
            nodes.Add(random.Next(3) switch
            {
                0 when random.Next(2) == 0 => Node(PictureKind.Constant, [], Any(), Any(), Any(), Any()) with { Wired = [random.Next(3) == 0 ? 15u : 0] },
                0 => random.Next(3) == 0 ? Node(PictureKind.Constant, [], [.. Enumerable.Repeat(Extremes[random.Next(4)], 4)]) : Noise(random.Next(12), 4, 4, (uint)index),
                _ => kinds[random.Next(kinds.Length)] is var kind && kind == PictureKind.Channel ? Node(kind, [Earlier()], random.Next(4))
                    : Node(kind, [Earlier(), Earlier(), Earlier()], Any(), Any(), Any(), Any()) with { Wired = [kind is PictureKind.Lerp or PictureKind.Power && random.Next(4) == 0 ? 1u : 0] }
            });
        }
        return ([.. nodes], size);
    }

    // Core writes the values of the wires into their rows.
    private static PixelProgram Play(PixelProgram program, PictureNode[] nodes, int seed)
    {
        var rows = (PixelRow[])program.Constants.Clone();
        foreach (var binding in program.Bindings)
        {
            var random = new Random(seed ^ Array.FindIndex(nodes, node => node.Id == binding.Node) * 7919);
            float[] input = [.. Enumerable.Range(0, 4).Select(_ => Extremes[random.Next(Extremes.Length)])];
            float Lane(int lane) => binding.Lanes[lane] < 0 ? rows[binding.Row][lane] : input[binding.Lanes[lane]];
            rows[binding.Row] = new(Lane(0), Lane(1), Lane(2), Lane(3));
        }
        return program with { Constants = rows };
    }

    // Pictures that need more registers than they get.
    private static void Again(Sample sample)
    {
        var (searched, refused) = (0, 0);
        foreach (var size in new[] { 32, 64, 120 })
            for (var seed = 1; seed <= 25; ++seed)
            {
                var (nodes, output) = Drawn(size, seed);
                var plain = PixelProgramCompiler.Compile(nodes, output, 1024, false);
                foreach (var registers in new[] { 8, 16 })
                {
                    PixelProgram made;
                    try { made = PixelProgramCompiler.Compile(nodes, output, registers); }
                    // Its sums stay as they were drawn (#395), so a few of the largest need more than 8 values at one time.
                    catch (InvalidDataException error) when (size == 120 && registers == 8 && PixelProgramCompiler.IsLimit(error, out _)) { ++refused; continue; }
                    Rules(made);
                    Require(made.Registers <= registers, "Too many registers.");
                    Same(sample, $"Drawn {size} {seed} with {registers}", made, plain);
                    if (made.Steps.Length > PixelProgramCompiler.Compile(nodes, output, 1024).Steps.Length) ++searched;
                    // The same graph gives the same bytes, whatever its nodes' ids are.
                    PictureNode[] renamed = [.. nodes.Select(node => node with { Id = Guid.NewGuid() })];
                    Require(PixelProgramCompiler.Compile(renamed, output, registers).Encode("ProceduralMaterial", new ProceduralRecipe())
                        .AsSpan().SequenceEqual(made.Encode("ProceduralMaterial", new ProceduralRecipe())), $"Drawn {size} {seed} has two programs.");
                    SameNames($"Drawn {size} {seed}", made, plain);
                }
            }
        Require(refused <= 2, $"{refused} of 25 random graphs of 120 nodes do not fit.");
        Require(searched > 50, "The graphs must need values again to prove something.");
    }

    // The editor's costs name the author's nodes, also those whose value is known without a step.
    private static void SameNames(string name, PixelProgram made, PixelProgram plain)
    {
        Require(made.Cost.Nodes.Count == plain.Cost.Nodes.Count && made.Cost.Nodes.All(node => plain.Cost.Nodes.TryGetValue(node.Key, out var other) &&
            node.Value.Runs == other.Runs && node.Value.AskedBy.SequenceEqual(other.AskedBy)), $"{name}: a node is missing from the costs.");
        Require(Math.Abs(made.Cost.Nodes.Values.Sum(node => node.Calculations) - made.Cost.Calculations) < 1e-6 * Math.Max(1, made.Cost.Calculations), $"{name}: the calculations of the nodes do not make the whole.");
        Require(made.Cost.CanBecomeTexture == plain.Cost.CanBecomeTexture && made.Cost.UsesTime == plain.Cost.UsesTime || made.Steps.Length < plain.Steps.Length, $"{name}: another kind of picture.");
        Require(made.Bindings.Select(binding => binding.Port).ToHashSet().IsSubsetOf(plain.Bindings.Select(binding => binding.Port)), $"{name}: an unknown wire.");
    }

    private static void Same(Sample sample, string name, PixelProgram made, PixelProgram plain)
    {
        var (got, wanted) = (Draw(sample, name, made), Draw(sample, name, plain));
        for (var index = 0; index < got.Length; ++index)
            Require(got[index] == wanted[index],
                $"{name}: place {index / 4}, lane {index % 4} is {got[index]:R}, not {wanted[index]:R}. Steps: {string.Join(' ', made.Steps.Select(step => step.Kind))}; before: {string.Join(' ', plain.Steps.Select(step => step.Kind))}");
    }

    private static float[] Draw(Sample sample, string name, PixelProgram program)
    {
        // A material: a texture's program is allowed in one, except for its registers and for Distance to Lines.
        var bytes = program.Encode("ProceduralMaterial", new ProceduralRecipe());
        if (program.Registers > PixelProgram.MaximumRegisters || program.Steps.Any(step => step.Kind == PixelStepKind.Lines)) bytes = program.Encode("ProceduralTexture", new ProceduralRecipe());
        BitConverter.TryWriteBytes(bytes.AsSpan(44), Math.Min(program.Registers, PixelProgram.BakeRegisters));
        var rows = Marshal.AllocHGlobal(bytes.Length);
        try
        {
            Marshal.Copy(bytes, 48, rows, bytes.Length - 48);
            var result = new float[Places.Length * 4];
            var rgba = new float[4];
            for (var place = 0; place < Places.Length; ++place)
            {
                var (u, v, time) = Places[place];
                var status = sample(bytes, rows, (uint)(bytes.Length - 48) / 16, u, v, time, Marshal.GetFunctionPointerForDelegate(Sampler), 0, Particle, rgba);
                Require(status == 0, $"{name}: Core refuses the program ({status}).");
                rgba.CopyTo(result, place * 4);
            }
            return result;
        }
        finally { Marshal.FreeHGlobal(rows); }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
