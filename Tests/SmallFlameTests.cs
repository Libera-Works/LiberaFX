using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Assets;

namespace LiberaFx.Tests;

/// <summary>
/// The samples SimpleFlame, CandleFlame and FlameInWind, whose flame is only a material: its light over half a minute, by the preview's native runtime. The first
/// trial had a foot that shrank to a stem, holes and rings in its tongues, and flames cut off by the sprite's edge. A folder gets the picture of the page.
/// </summary>
internal static class SmallFlameTests
{
    private const int Size = 128;

    public static void Run(string? folder = null)
    {
        Simple();
        Candle();
        Windy();
        Effects();
        if (folder is not null) Steps(folder);
        Console.WriteLine("small flames: ok");
    }

    private static void Simple()
    {
        var frames = Light(TestGraphs.Picture("SimpleFlame", "Flame material"), 120, .27);
        var (narrow, holes, low) = (Size, 0, Size);
        foreach (var frame in frames)
        {
            Border(frame, "SimpleFlame");
            var burns = Where(frame, .25f);
            // From 23 to 36 % of the height: the widest part of the glow and what stands on it.
            narrow = Math.Min(narrow, Enumerable.Range(Size * 64 / 100, Size * 13 / 100).Min(y => Enumerable.Range(0, Size).Count(x => burns[y, x])));
            if (Enclosed(burns) > Size * Size / 400) ++holes;
            low = Math.Min(low, Height(burns));
        }
        Console.WriteLine($"SimpleFlame: its foot is at least {narrow} of {Size} wide, it is at least {low} high, {holes} of {frames.Length} pictures have a hole");
        Require(narrow > Size * .42, $"The foot of SimpleFlame stays wide ({narrow} of {Size}).");
        Require(low > Size * .45, $"SimpleFlame always has a flame ({low} of {Size} high).");
        Require(holes <= frames.Length / 10, $"The tongues of SimpleFlame make no rings ({holes} of {frames.Length} pictures).");
        Moves(frames, "SimpleFlame");
    }

    private static void Candle()
    {
        var frames = Light(TestGraphs.Picture("CandleFlame", "Flame material"), 120, .27);
        var heights = new List<int>();
        foreach (var frame in frames)
        {
            Border(frame, "CandleFlame");
            var burns = Where(frame, .25f);
            Require(Enclosed(burns) == 0, "The flame of the candle has no hole.");
            heights.Add(Height(burns));
            // The dim zone around the wick is orange, not grey, and the rim below is blue.
            var (red, green, blue) = At(frame, Size / 2, (int)(Size * .74));
            Require(red > green * 1.4 && green > blue, $"Around the wick the flame is warm ({red:0.00} {green:0.00} {blue:0.00}).");
        }
        Console.WriteLine($"CandleFlame: {heights.Min()} to {heights.Max()} of {Size} high");
        Require(heights.Min() > Size * .6 && heights.Max() - heights.Min() is > 3 and < Size / 4, "The candle is calm, and not still.");
        Moves(frames, "CandleFlame");
    }

    // #488: still air leaves the flame in the middle, wind moves its top and not its foot, and a gust does not push it out of its sprite.
    private static void Windy()
    {
        var recipe = TestGraphs.Picture("FlameInWind", "Flame material");
        var still = Light(recipe, 60, .27);
        var (top, foot) = (Middles(still, .5f, .7f), Middles(still, .86f, .94f));
        foreach (var (wind, least) in new[] { (1f, .03), (-1f, .03), (2.2f, .07) })
        {
            var frames = Light(recipe, 60, .27, wind);
            foreach (var frame in frames) Border(frame, $"FlameInWind at {wind} m/s");
            var (moved, stays) = ((Middles(frames, .5f, .7f) - top) * Math.Sign(wind), Math.Abs(Middles(frames, .86f, .94f) - foot));
            Console.WriteLine($"FlameInWind at {wind} m/s: the upper part goes {moved:0.000} of the sprite with the wind, the foot {stays:0.000}");
            Require(moved > least && stays < moved / 3, "The wind bends the flame its own way, and the foot stays.");
        }
        foreach (var frame in still) Border(frame, "FlameInWind in still air");
        Require(Math.Abs(top - .5) < .03, $"In still air the flame stands in the middle ({top:0.000}).");
        Moves(still, "FlameInWind");

        // Where the light of these lines is, from the left edge to the right.
        static double Middles(float[][] frames, float from, float to)
        {
            double sum = 0, light = 0;
            foreach (var frame in frames)
                for (var y = (int)(Size * from); y < Size * to; ++y)
                    for (var x = 0; x < Size; ++x) { sum += At(frame, x, y).Red * (x + .5) / Size; light += At(frame, x, y).Red; }
            return sum / light;
        }
    }

    private static void Effects()
    {
        foreach (var name in new[] { "SimpleFlame", "CandleFlame" })
        {
            var graph = BundledSamples.Open(name);
            Require(!graph.AutoDestroyWhenIdle && graph.Nodes.Count(node => node.Kind.Value == "CpuParticle") == 1, name + " loops and is one particle system.");
            Require(!graph.Nodes.Any(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralTexture"), name + " needs no texture.");
            Require(graph.Connections.Any(edge => edge.TargetPortId == "emitterMatrix"), name + " stands at its owner.");
            var spawn = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle").ChildGraph!.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn").ChildGraph!;
            var told = spawn.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSetMaterial");
            Require(told.Parameters!.Single(value => value.Id == "parameterName").Value.GetString() == "Own place", name + " gives each copy its own part of the noise.");
        }
        var windy = BundledSamples.Open("FlameInWind");
        var fluid = GraphLayers.LocalField(windy)!.ChildGraph!.Nodes.Single(node => node.Kind == Services.Gpu.GpuParticleEditorService.FluidKind);
        var state = JsonSerializer.Deserialize<Services.Gpu.GpuEditorState>(fluid.Parameters!.Single(value => value.Id == Services.Gpu.GpuParticleEditorService.ParameterId).Value, Services.Gpu.GpuParticleEditorService.Json)!;
        Require(!windy.AutoDestroyWhenIdle && state.GeneratedConsumers is { Count: 2 } drawn && drawn.All(item => windy.Nodes.Any(node => node.Id == item.TargetNodeId && ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial")),
            "FlameInWind loops, and its fluid is drawn by its two materials.");
    }

    // The picture of the page: the glow, pulled by the noises, cooled, coloured.
    private static void Steps(string folder)
    {
        const int size = 256, gap = 16;
        var steps = new[] { "Glow", "Torn", "Cooled", null }.Select(step => ProceduralTexturePreview.Render(Material(TestGraphs.Picture("SimpleFlame", "Flame material", step)), 5.2, default, size)).ToArray();
        var width = steps.Length * size + (steps.Length - 1) * gap;
        var pixels = new byte[width * size * 4];
        for (var index = 3; index < pixels.Length; index += 4) pixels[index] = 255;
        for (var step = 0; step < steps.Length; ++step)
            for (var y = 0; y < size; ++y)
                for (var x = 0; x < size; ++x)
                    for (var channel = 0; channel < 3; ++channel) pixels[(y * width + step * (size + gap) + x) * 4 + channel] = steps[step].Pixels[(y * size + x) * 4 + channel];
        File.WriteAllBytes(Path.Combine(folder, "simple-flame-steps.png"), ProceduralPictureFile.ToPng(new(width, size, pixels, false)));
    }

    private static unsafe float[][] Light(ProceduralRecipe recipe, int count, double step, float wind = 0)
    {
        // Every texture is the field of a fluid whose air moves to the side.
        ProceduralPixelEvaluator.SampleTexture air = (_, _, _, _, result) => { new Span<float>((void*)result, 4).Clear(); ((float*)result)[0] = wind; return 0; };
        var sampler = Marshal.GetFunctionPointerForDelegate(air);
        var bytes = Convert.FromBase64String(ProceduralTexturePreview.Key(Material(recipe)));
        var frames = new float[count][];
        Parallel.For(0, count, at =>
        {
            using var program = new ProceduralPixelEvaluator(bytes, new float[ProceduralPixelEvaluator.ParticleValues]);
            program.Draw(Size, Size, 0, Size, at * step, frames[at] = new float[Size * Size * 4], sampler);
        });
        GC.KeepAlive(air);
        return frames;
    }

    private static (float Red, float Green, float Blue) At(float[] frame, int x, int y) => (frame[(y * Size + x) * 4], frame[(y * Size + x) * 4 + 1], frame[(y * Size + x) * 4 + 2]);

    private static bool[,] Where(float[] frame, float from)
    {
        var burns = new bool[Size, Size];
        for (var y = 0; y < Size; ++y)
            for (var x = 0; x < Size; ++x) burns[y, x] = At(frame, x, y).Red > from;
        return burns;
    }

    private static int Height(bool[,] burns) => Size - Enumerable.Range(0, Size).First(y => y == Size - 1 || Enumerable.Range(0, Size).Any(x => burns[y, x]));

    // A flame that reaches the edge of its sprite is cut off there.
    private static void Border(float[] frame, string name)
    {
        for (var at = 0; at < Size; ++at)
            foreach (var (x, y) in new[] { (at, 0), (at, Size - 1), (0, at), (Size - 1, at) })
            {
                var (red, green, blue) = At(frame, x, y);
                Require(Math.Max(red, Math.Max(green, blue)) < .06f, $"{name} ends before the edge of its sprite (light {red:0.00} at {x}, {y}).");
            }
    }

    private static void Moves(float[][] frames, string name) =>
        Require(frames.Zip(frames.Skip(1)).All(pair => Enumerable.Range(0, pair.First.Length).Count(at => Math.Abs(pair.First[at] - pair.Second[at]) > .05f) > Size), name + " moves all the time.");

    // Dark pixels that no way through the dark joins to the edge.
    private static int Enclosed(bool[,] burns)
    {
        var seen = new bool[Size, Size];
        var open = new Stack<(int Y, int X)>();
        for (var at = 0; at < Size; ++at)
            foreach (var edge in new[] { (0, at), (Size - 1, at), (at, 0), (at, Size - 1) }) open.Push(edge);
        while (open.TryPop(out var place))
        {
            var (y, x) = place;
            if (y is < 0 or >= Size || x is < 0 or >= Size || seen[y, x] || burns[y, x]) continue;
            seen[y, x] = true;
            open.Push((y + 1, x)); open.Push((y - 1, x)); open.Push((y, x + 1)); open.Push((y, x - 1));
        }
        return Enumerable.Range(0, Size * Size).Count(at => !burns[at / Size, at % Size] && !seen[at / Size, at % Size]);
    }

    private static GraphNodeSnapshot Material(ProceduralRecipe recipe)
    {
        var graph = new GraphBuilder();
        return graph.Node(graph.AddProcedural("ProceduralMaterial", "Flame", recipe));
    }

    private static void Require(bool value, string message)
    {
        if (!value) throw new InvalidOperationException(message);
    }
}
