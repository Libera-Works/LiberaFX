using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// #406: lingering wind of one tag far apart. Every reader gets the wind around itself, as if the other were not there: two
// effects that a game plays in one level, and two copies in one parent.
internal static partial class WorldFieldTests
{
    // Two copies of FieldExplosion at x1 (17.5 m apart) feel each other's wind by 13 mm; one copy alone passes at every distance, so its pairs start at Nearest = x4.
    private static readonly (string Folder, string Name, int Nearest)[] WindSamples =
        [(Path.Combine("PastAssets", "FieldImplodeExplode"), "FieldImplodeExplode", 1), (Path.Combine("Assets", "Samples"), "FieldExplosion", 4)];

    private static void VerifyWindFarApart(string library)
    {
        var wrong = new List<string>();
        foreach (var (folder, name, nearest) in WindSamples)
        {
            var effect = EffectNodeAssets.Load(Path.Combine(AppContext.BaseDirectory, folder, name + ".lfxproj"));
            effect = effect with { Root = (effect.Root with { WarmupTime = 0 }).Alike() };
            var package = SpawnableGroupPackage.Compile(effect.Root);
            foreach (var place in new double[][] { [120, 0, 0], [0, 0, 120], [-300, 5, 200], [1800, 0, 0] })
            {
                double[][] both = [[0, 0, 0], place];
                var together = Level(package, both, library);
                for (var which = 0; which < both.Length; which++)
                {
                    var alone = Level(package, [both[which]], library)[0];
                    Require(alone.All(step => step.Count > 0), $"{name} has particles");
                    for (var step = 0; step < alone.Length; step++)
                        if (Apart(alone[step], together[which][step]) is > 0.01 and var apart)
                            wrong.Add($"{name} at ({string.Join(", ", both[which])}) beside one at ({string.Join(", ", both[1 - which])}), step {WindSteps[step]}: a particle is {apart:0.###} m away from where it is alone");
                }
            }
            var atOrigin = EffectNodePlayTests.Points(effect.Root, EffectNodePlayTests.Translation([0, 0, 0]), library);
            foreach (var factor in new[] { 1, 4, 10, 100 })
            {
                double[][] places = [.. EffectNodePlayTests.Places.Select(place => place.Select(value => value * factor).ToArray())];
                // One copy without a neighbour plays at every place as at the origin.
                foreach (var place in places)
                {
                    var one = EffectNodePlayTests.Points(EffectNodePlayTests.Parent(effect, [place]), EffectNodePlayTests.Translation([0, 0, 0]), library);
                    for (var step = 0; step < one.Length; step++)
                        if (Farthest([.. atOrigin[step].Select(point => point.Zip(place, (at, moved) => at + moved).ToArray())], [.. one[step]]) is > 0.01 and var away)
                            wrong.Add($"{name}: one copy at ({string.Join(", ", place)}), step {WindSteps[step]}: no particle within {away:0.###} m of where one at the origin is");
                }
                if (factor < nearest) continue;
                var two = EffectNodePlayTests.Points(EffectNodePlayTests.Parent(effect, places), EffectNodePlayTests.Translation([0, 0, 0]), library);
                var alone = places.Select(place => EffectNodePlayTests.Points(effect.Root, EffectNodePlayTests.Translation(place), library)).ToArray();
                for (var step = 0; step < two.Length; step++)
                {
                    double[][] expected = [.. alone.SelectMany(run => run[step])];
                    Require(expected.Length > 0, $"{name} has particles");
                    if (Farthest(expected, [.. two[step]]) is > 0.01 and var apart)
                        wrong.Add($"{name}: two copies in one parent, places x{factor}, step {WindSteps[step]}: no particle within {apart:0.###} m of where one is alone");
                }
            }
        }
        Require(wrong.Count == 0, "wind far apart (#406):\n" + string.Join("\n", wrong));
    }

    // The copies come in no order, so every particle looks for its own place: the largest distance to the nearest one.
    private static double Farthest(double[][] expected, double[][] found) => expected.Length != found.Length ? double.PositiveInfinity
        : Math.Sqrt(expected.Max(point => found.Min(other => point.Zip(other).Sum(axis => (axis.First - axis.Second) * (axis.First - axis.Second)))));

    private static readonly int[] WindSteps = [30, 60, 90, 120];

    // Effects in one level, each a host of its own at its place: the particles of each, counted from it.
    private static List<float[]>[][] Level(SpawnableGroupPackage package, double[][] places, string library)
    {
        var module = NativeLibrary.Load(library);
        var sessions = new List<EditorNativeHostSession>();
        var world = 0ul;
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(module, name));
            void Check(int result, string what) => Require(result == 0, $"{what} failed ({result})");
            Check(Export<LevelCreate>("libera_effect_world_create")(4, 0, out world), "create the level");
            foreach (var place in places)
            {
                sessions.Add(new EditorNativeHostSession(package, library));
                sessions[^1].StartAt(EffectNodePlayTests.Translation(place), atOwner: true);
            }
            var advance = Export<LevelAdvance>("libera_effect_world_advance");
            var result = places.Select(_ => new List<float[]>[WindSteps.Length]).ToArray();
            for (var step = 0; step <= WindSteps[^1]; step++)
            {
                var delta = step == 0 ? 0 : 1 / 60.0;
                var frames = sessions.Select(session => new LevelFrame { Host = session.Host, Time = step / 60.0, Delta = delta }).ToArray();
                Check(advance(world, frames, (uint)frames.Length, delta), "advance the level");
                foreach (var frame in frames) Check(frame.Result, "advance an effect");
                if (Array.IndexOf(WindSteps, step) is >= 0 and var at)
                    for (var which = 0; which < sessions.Count; which++)
                        result[which][at] = [.. sessions[which].ReadStatistics().SystemList.SelectMany(system => sessions[which].CpuParticlePositions(system.SystemId))];
            }
            return result;
        }
        finally
        {
            foreach (var session in sessions) session.Dispose();
            if (world != 0) Marshal.GetDelegateForFunctionPointer<LevelRelease>(NativeLibrary.GetExport(module, "libera_effect_world_release"))(world);
            NativeLibrary.Free(module);
        }
    }

    // The largest distance between the same particles; infinite when there are not as many.
    private static double Apart(List<float[]> a, List<float[]> b) => a.Count != b.Count ? double.PositiveInfinity
        : a.Zip(b).Select(pair => Math.Sqrt(pair.First.Zip(pair.Second).Sum(axis => Math.Pow((double)axis.First - axis.Second, 2)))).DefaultIfEmpty(0).Max();

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct LevelFrame
    {
        public ulong Host;
        public double Time, Delta;
        public int Result;
        public uint Reserved;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int LevelCreate(uint effects, ulong workers, out ulong world);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int LevelAdvance(ulong world, [In, Out] LevelFrame[] frames, uint count, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int LevelRelease(ulong world);
}
