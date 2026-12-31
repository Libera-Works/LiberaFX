using System.Diagnostics;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Tests;

/// <summary>#542: a snow crystal by the rule of docs/design/snow-crystals.md, made only of image nodes. It is the heavy case: thousands of steps.</summary>
internal static partial class PictureRepeatTests
{
    private sealed record Spell(float Until, float Vapour, float Beta, float Alpha, float Kappa, float Mu);
    private static readonly Spell[] Weather = [new(.1f, .44f, 1.75f, .2f, .004f, .05f), new(.35f, .6f, 1.15f, .1f, .0005f, .015f), new(.6f, .48f, 1.4f, .1f, .001f, .05f), new(2, .38f, 1.4f, .2f, .003f, .06f)];

    /// <summary>
    /// Channels: x the vapour of an open cell, or for ice -1 less the part of the radius where it froze; y water at the rim; z ice; w how far the ice
    /// reaches, handed from cell to cell. Each picture has a little other weather, by its number.
    /// </summary>
    private static (Steps Steps, ProceduralRepeat Repeat) Snow(int cells, float radius, int pictures, Spell[] weather, float other = 0)
    {
        var steps = new Steps();
        uint Four(float x, float y, float z, float w) => steps.Add(Op(Constant, 0, 0, x, y, z, w));
        uint All(float value) => Four(value, value, value, value);
        uint Two(uint kind, uint a, uint b) => steps.Add(Op(kind, a, b));
        uint Sum(uint a, uint b) => Two(Add, a, b);
        uint Minus(uint a, uint b) => Two(Subtract, a, b);
        uint Times(uint a, uint b) => Two(Multiply, a, b);
        uint Most(uint a, uint b) => Two(Max, a, b);
        uint AtLeast(uint a, uint b) => Two(StepKind, a, b);
        uint Less(uint a, uint b) => Minus(All(1), AtLeast(a, b));
        uint Lane(uint of, int lane) => steps.Add(Op(28, of, 0, lane));
        uint Pick(uint a, uint b, uint t) => Sum(Times(a, Minus(All(1), t)), Times(b, t));
        uint Compose(uint x, uint y, uint z, uint w) => steps.Add(Op(42, x, y, z, w));

        var number = PixelSource.Of(steps.Add(Beside(0, 0)), NumberOutput);
        var apart = Times(Sum(number, All(other)), Four(.006f, .02f, .01f, 0));
        var away = steps.Add(Op(Radial, 0, 0, .5f, .5f, 1));
        var start = Pick(Sum(Four(weather[0].Vapour, 0, 0, 0), Times(Lane(apart, 0), Four(1, 0, 0, 0))), Four(-1, 0, 1, 0), Less(away, All(1e-4f)));

        var (one, zero) = (All(1), All(0));
        var from = Times(Minus(steps.Add(Op(Uv)), All(.5f)), Four(cells * 2, -cells * 2 / .866025404f, 0, 0));
        var place = Sum(Sum(Lane(from, 0), Times(Lane(from, 1), All(.5f))), All(.5f));
        var ring = Times(Minus(place, steps.Add(Op(ProceduralResourceSchema.StepKind + 1, place))), All(1 / radius));
        var last = steps.Add(Beside(0, 0));
        uint vapour = 0, ice = 0, reach = PixelSource.Of(last, 4);
        foreach (var (x, y) in new[] { (1, 0), (0, 1), (-1, 1), (-1, 0), (0, -1), (1, -1) })
        {
            var cell = steps.Add(Beside(x, y));
            var what = PixelSource.Of(cell, 1);
            var (open, frozen) = (Most(what, zero), Less(what, zero));
            vapour = vapour == 0 ? open : Sum(vapour, open);
            ice = ice == 0 ? frozen : Sum(ice, frozen);
            reach = Most(reach, PixelSource.Of(cell, 4));
        }
        var air = Sum(All(weather[0].Vapour), Lane(apart, 0));
        var rule = Sum(Four(weather[0].Beta, weather[0].Alpha, weather[0].Kappa, weather[0].Mu), Times(Lane(apart, 1), Four(1, 0, 0, 0)));
        for (var n = 1; n < weather.Length; ++n)
        {
            var (a, b) = (weather[n - 1], weather[n]);
            var on = Less(All(a.Until), reach);
            air = Sum(air, Times(on, All(b.Vapour - a.Vapour)));
            rule = Sum(rule, Times(on, Four(b.Beta - a.Beta, b.Alpha - a.Alpha, b.Kappa - a.Kappa, b.Mu - a.Mu)));
        }
        var (beta, alpha, kappa, mu) = (Lane(rule, 0), Lane(rule, 1), Lane(rule, 2), Lane(rule, 3));
        uint mine = PixelSource.Of(last, 1), wasWater = PixelSource.Of(last, 2), wasIce = PixelSource.Of(last, 3);
        var isIce = Less(mine, zero);
        // Vapour spreads; ice gives back what the cell has itself. Some of what comes to the rim freezes, some stays water.
        var comes = Times(Sum(Times(mine, Sum(ice, one)), vapour), All(1f / 7));
        var water = Sum(wasWater, Times(Minus(one, kappa), comes));
        var solid = Sum(wasIce, Times(kappa, comes));
        var three = Pick(one, alpha, Less(comes, All(.02f / 7)));
        var needs = Times(Pick(three, beta, Less(ice, All(2.5f))), Less(ice, All(3.5f)));
        var rim = Less(zero, ice);
        var freezes = Times(rim, AtLeast(water, needs));
        var (melts, thaws) = (Times(water, mu), Times(solid, All(1e-5f)));
        var wet = Compose(Sum(melts, thaws), Minus(water, melts), Minus(solid, thaws), reach);
        var cold = Compose(Minus(All(-1), ring), zero, Sum(water, solid), Most(reach, ring));
        var now = Pick(Pick(Compose(comes, wasWater, wasIce, reach), wet, rim), cold, freezes);
        // The air around it.
        now = Pick(now, Compose(air, zero, zero, reach), Less(All((cells - .5f) / radius), ring));
        now = Pick(now, Compose(mine, wasWater, wasIce, reach), isIce);
        // Where one hears that the ice is as large as wanted, all stays as it is, and so the steps end.
        var next = Pick(now, last, Less(All(1 - .25f / radius), PixelSource.Of(last, 4)));
        return (steps, new() { Start = start, Next = next, Steps = 100000, Cells = cells, SixFold = true, Pictures = pictures });
    }

    // How thick the ice is, and 0 outside: two channels are read.
    private static ProceduralRecipe SnowTexture((Steps Steps, ProceduralRepeat Repeat) snow, int picture)
    {
        var steps = snow.Steps;
        var read = steps.Add(Beside(0, 0, 0) with { InputB = steps.Add(Op(Constant, 0, 0, picture)) });
        var shape = steps.Add(Op(Subtract, steps.Add(Op(Constant)), steps.Add(Op(StepKind, PixelSource.Of(read, 1), 0, -.5f))));
        return steps.Recipe(steps.Add(Op(Multiply, shape, steps.Add(Op(Add, PixelSource.Of(read, 3), steps.Add(Op(Constant, 0, 0, .2f, .2f, .2f, .2f)))))), snow.Repeat);
    }

    // It grows to its size, has six arms and leaves air between them.
    private static void SnowCrystal()
    {
        const int cells = 26;
        const float radius = 20;
        var made = Picture(SnowTexture(Snow(cells, radius, 1, [Weather[0] with { Until = .15f }, Weather[1] with { Until = 2 }]), 0));
        bool Ice(float x, float y) => Place(cells, x, y) is var (u, v) && made(u, v)[0] > .1f;
        Require(Ice(0, 0) && Ice(radius - 1, 0) && Ice(0, radius - 1) && Ice(-radius + 1, radius - 1) && !Ice(cells - 1, 0), "six tips reach as far as wanted.");
        Require(!Ice(radius * .5f, radius * .5f), "and there is air between them.");
    }

    /// <summary>--picture-repeats folder: how long crystals of the real size take, the first time and later, and what they look like.</summary>
    public static void Measure(string folder)
    {
        Directory.CreateDirectory(folder);
        double Milliseconds(Action what) { var watch = Stopwatch.StartNew(); what(); return watch.Elapsed.TotalMilliseconds; }
        // Weather that no run before had, so that nothing is known.
        var other = Random.Shared.NextSingle() * .01f;
        foreach (var pictures in new[] { 1, 4, 12 })
        {
            var recipe = SnowTexture(Snow(162, 120, pictures, Weather, other + pictures * .0001f), 0);
            var texture = Texture(recipe);
            var compiled = ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(texture));
            byte[] bytes = [];
            void Export() => bytes = PixelProgramCompiler.Compile("ProceduralTexture", compiled, texture, NoWires).Encode("ProceduralTexture", compiled);
            var first = Milliseconds(Export);
            var again = Milliseconds(Export);
            PictureRepeats.Forget();
            var file = Milliseconds(Export);
            Console.WriteLine($"{pictures} crystals: {first:0} ms the first time, {again:0} ms from memory, {file:0} ms from the files; {bytes.Length / 1024} KB, {Program(recipe).Steps.Length} steps a pixel.");
        }
        // Once before, so that the windows are not opened for the first time.
        InEditor(() => Blinks(3, 16), (_, _, _) => { });
        InEditor(() => SnowTexture(Snow(162, 120, 12, Weather, Random.Shared.NextSingle() * .01f), 0), (what, longest, blocked) =>
            Console.WriteLine($"{what}, 12 crystals that nobody has calculated: the window stands still for at most {longest:0} ms{(blocked ? ", and it is the window's thread that waits for the steps" : "")}."));
        Console.WriteLine($"A newer edit ends the older steps after {Stops():0} ms.");
        for (var picture = 0; picture < 4; ++picture)
        {
            var recipe = SnowTexture(Snow(162, 120, 4, Weather, other + .0004f), picture);
            var frame = ProceduralTexturePreview.Render(Texture(recipe), 0, default, 256);
            using var stream = File.Create(Path.Combine(folder, $"crystal-{picture}.pgm"));
            stream.Write(System.Text.Encoding.ASCII.GetBytes("P5 256 256 255\n"));
            stream.Write([.. Enumerable.Range(0, 256 * 256).Select(pixel => frame.Pixels[pixel * 4])]);
        }
    }
}
