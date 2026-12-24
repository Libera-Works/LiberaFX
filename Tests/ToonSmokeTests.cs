using System.Runtime.InteropServices;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

/// <summary>#468 CpuToonSmoke: the smoke is one body, nothing draws in to the middle when it goes, and Burning makes it heavy.</summary>
internal static class ToonSmokeTests
{
    // Snapshot: the id takes numbers 0 and 1, then position 2-4, colour 5-8, size 9-10.
    private const int X = 2, Y = 3, Z = 4, Width = 9;
    // How far a lump of size 1 reaches on average (SmokeLumpModel): balls of 0.34 to 0.62 sit 0.58 from its middle.
    private const double Reach = .85;

    public static void Run()
    {
        var graph = ParticleSamples.Create(ParticleSamples.ToonSmokeName);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        float[][] At(double time, double burning = .7, uint seed = 7) => WaterMagicTests.Play(library, graph, "Smoke", time, seed, null, (ParticleSamples.ToonSmokeBurning, burning)).Balls;
        static double Out(float[] lump) => Math.Sqrt(lump[X] * lump[X] + lump[Z] * lump[Z]);
        try
        {
            foreach (var burning in new[] { 0, .7, 1 })
            {
                foreach (var time in new[] { .5, 1, 1.75, 2.45 })
                {
                    var lumps = At(time, burning).Where(lump => lump[Width] > .02).ToArray();
                    Require(lumps.Length > 20 && Bodies(lumps) == 1, $"Burning {burning}, {time} s: {lumps.Length} lumps are one body, not {Bodies(lumps)}.");
                }
                // From the first hole on, no lump comes nearer to the middle.
                var before = At(2.6, burning).ToDictionary(Id);
                for (var time = 2.75; time < 4; time += .15)
                {
                    var now = At(time, burning).ToDictionary(Id);
                    Require(now.Keys.All(before.ContainsKey), $"Burning {burning}, {time} s: no lump is new.");
                    var worst = now.Select(pair => Out(before[pair.Key]) - Out(pair.Value)).DefaultIfEmpty(0).Max();
                    Require(worst < .005, $"Burning {burning}, {time} s: a lump went {worst:0.000} m towards the middle.");
                    before = now;
                }
                Require(At(4.3, burning).Length == 0, $"Burning {burning}: nothing is left after 4.3 seconds.");
            }
            double Top(double burning) => At(.6, burning).Max(lump => lump[Y]);
            Require(Top(0) > Top(1) + .1, $"Heavy smoke rises slower: dust is at {Top(0):0.00} m after 0.6 s, heavy smoke at {Top(1):0.00} m.");
            Require(At(1, seed: 7).Zip(At(1, seed: 7)).All(pair => pair.First.SequenceEqual(pair.Second)), "The same seed gives the same smoke.");
            Require(Enumerable.Range(20, 6).Max(seed => At(1).Zip(At(1, seed: (uint)seed)).Max(pair => Math.Abs(pair.First[X] - pair.Second[X]))) > .2, "Another seed turns the smoke.");
        }
        finally { NativeLibrary.Free(library); }
        Console.WriteLine("Toon smoke: one body, nothing draws in, Burning makes it heavy, the seed turns it.");
    }

    private static (float, float) Id(float[] lump) => (lump[0], lump[1]);

    // How many groups there are of lumps that touch each other.
    private static int Bodies(float[][] lumps)
    {
        var left = lumps.ToList();
        var bodies = 0;
        for (; left.Count > 0; bodies++)
        {
            var open = new Queue<float[]>([left[0]]);
            left.RemoveAt(0);
            while (open.TryDequeue(out var lump))
                foreach (var near in left.Where(other => Math.Sqrt(Math.Pow(lump[X] - other[X], 2) + Math.Pow(lump[Y] - other[Y], 2) + Math.Pow(lump[Z] - other[Z], 2)) < (lump[Width] + other[Width]) * Reach).ToArray())
                {
                    left.Remove(near);
                    open.Enqueue(near);
                }
        }
        return bodies;
    }

    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException("Toon smoke: " + message); }
}
