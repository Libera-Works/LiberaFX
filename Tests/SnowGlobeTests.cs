using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// The bundled sample CpuSnowGlobe, run in the native library as it lies in its file: nothing leaves the glass or sinks into the ground, a shake (its own every 14 seconds, or the
// Signal of the game) throws the snow up, the snow comes to rest, and the shards keep the whole glass full.
internal static class SnowGlobeTests
{
    private const string Library = "liberafx_native";
    private const int Steps = 60, Looks = 10; // steps of a second, and how many of them are looked at
    // The glass, and the ball whose top is the snow on the ground.
    private const double Radius = 1, Middle = 1.15, HillRadius = 2.1, HillMiddle = -1.62, Every = 14;
    private static readonly (string Name, int Count)[] Systems = [("Snow", 1600), ("Shards", 6500), ("Glitter", 1200), ("Near the glass", 90), ("Crystals", 80)];

    private sealed class Film
    {
        public required Dictionary<string, (double X, double Y, double Z)[][]> Places { get; init; }
        public (double X, double Y, double Z)[] At(string system, double second) => Places[system][(int)Math.Round(second * Looks)];
        public double Height(double second) => At("Snow", second).Average(one => one.Y);
        public double Speed(double second) => At("Snow", second).Zip(At("Snow", second + 1.0 / Looks), (a, b) => Math.Sqrt((b.X - a.X) * (b.X - a.X) + (b.Y - a.Y) * (b.Y - a.Y) + (b.Z - a.Z) * (b.Z - a.Z))).Average() * Looks;
    }

    public static void Run()
    {
        var graph = LiberaFx.Services.Assets.BundledSamples.Open("CpuSnowGlobe");
        Require(Systems.Select(system => system.Name).Order().SequenceEqual(graph.Nodes.Where(node => node.Kind.Value == "CpuParticle").Select(node => node.Name).Order()), "the particle systems of the globe");
        ByItself(Play(graph, 30, null));
        // The effect begins with a shake. Without its own shakes the snow then lies still until the game sends the Signal.
        var game = Play(graph, 22, 18);
        Console.WriteLine($"Snow globe, shaken by the game at 18 s: mean height of the snow {string.Join(" ", new[] { 2, 13, 17, 20 }.Select(at => $"{at}s {game.Height(at):0.00}"))}");
        Require(game.Height(17) < .75 && game.Speed(17) < .08, $"With \"Shakes by itself\" off, the snow lies still after 14 seconds too: {game.Height(17):0.00} m, {game.Speed(17):0.00} m/s.");
        Require(game.Height(20) > game.Height(17) + .25, $"The Signal Shake throws the snow up: {game.Height(17):0.00} m before, {game.Height(20):0.00} m after.");
        Console.WriteLine("Snow globe PASS: everything stays in the glass, the snow flies up with each shake and comes to rest, and the glass stays full.");
    }

    private static void ByItself(Film film)
    {
        static double Far((double X, double Y, double Z) place, double middle) => Math.Sqrt(place.X * place.X + (place.Y - middle) * (place.Y - middle) + place.Z * place.Z);
        foreach (var (name, looks) in film.Places)
        {
            var (outside, under) = (looks.Max(all => all.Max(one => Far(one, Middle))), looks.Min(all => all.Min(one => Far(one, HillMiddle))));
            Console.WriteLine($"{name}: at most {outside:0.000} m from the middle of the glass, at least {under:0.000} m from that of the hill");
            // A flake is pushed into one ball after the other, so where the two meet it may stand a little in the first one.
            Require(outside <= Radius + .001, $"{name}: a particle is {outside:0.000} m from the middle of the glass.");
            Require(under >= HillRadius - .05, $"{name}: a particle is {HillRadius - under:0.000} m under the snow on the ground.");
        }
        Console.WriteLine($"Snow: mean height {string.Join(" ", Enumerable.Range(0, 15).Select(at => $"{at * 2}s {film.Height(at * 2):0.00}"))}; mean speed {string.Join(" ", Enumerable.Range(0, 15).Select(at => $"{at * 2}s {film.Speed(at * 2):0.00}"))}");
        Require(film.Height(13.8) < .75 && film.Speed(13.8) < .08, $"Before the next shake nearly all of the snow lies still: {film.Height(13.8):0.00} m, {film.Speed(13.8):0.00} m/s.");
        Require(film.Height(Every + 2) > film.Height(13.8) + .25, $"The shake throws the snow up: {film.Height(13.8):0.00} m before, {film.Height(Every + 2):0.00} m after.");
        // The glass above the ground in eight parts: left and right, front and back, above and below the middle of the shards. No lump, and no empty part.
        var parts = Enumerable.Range(0, 30).Select(second =>
        {
            var all = film.At("Shards", second);
            return all.GroupBy(one => (one.X > 0, one.Z > 0, one.Y > 1.2)).Select(part => part.Count() / (double)all.Length).ToArray();
        }).ToArray();
        var (least, most) = (parts.Min(all => all.Length == 8 ? all.Min() : 0), parts.Max(all => all.Max()));
        Console.WriteLine($"Shards: between {least:0.000} and {most:0.000} of them in each eighth of the glass");
        Require(least > .06 && most < .2, $"The shards fill the glass evenly: between {least:0.000} and {most:0.000} in an eighth.");
    }

    /// <summary>Plays the effect; with <paramref name="signalAt"/> it does not shake by itself and gets the Signal at that second.</summary>
    private static Film Play(GraphSnapshot graph, int seconds, double? signalAt)
    {
        var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(libera_spawnable_host_create(package, (ulong)package.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            var nodes = Systems.Select(system => graph.Nodes.Single(node => node.Kind.Value == "CpuParticle" && node.Name == system.Name).Id.ToByteArray(true)).ToArray();
            var places = Systems.Select(_ => new List<(double X, double Y, double Z)[]>()).ToArray();
            if (signalAt is not null) Check(libera_spawnable_host_set_game_property(host, "Shakes by itself", [0], 1));
            for (var step = 0; step < seconds * Steps; step++)
            {
                if (step == signalAt * Steps) Check(libera_spawnable_host_fire_game_signal(host, "Shake"));
                Check(libera_spawnable_host_advance(host, step / (double)Steps, step == 0 ? 0 : 1.0 / Steps));
                if (step % (Steps / Looks) != 0) continue;
                for (var system = 0; system < Systems.Length; system++)
                {
                    Check(libera_spawnable_host_cpu_particle_count(host, nodes[system], out var count));
                    Require(count == Systems[system].Count, $"{Systems[system].Name}: {count} particles in step {step}, not {Systems[system].Count}");
                    var all = new (long Id, (double X, double Y, double Z) Place)[count];
                    for (uint index = 0; index < count; index++)
                    {
                        Check(libera_spawnable_host_cpu_particle_at(host, nodes[system], index, memory));
                        all[index] = (Marshal.ReadInt64(memory), (CpuParticleSnapshotLayout.Lane(memory, 0), CpuParticleSnapshotLayout.Lane(memory, 1), CpuParticleSnapshotLayout.Lane(memory, 2)));
                    }
                    places[system].Add([.. all.OrderBy(one => one.Id).Select(one => one.Place)]);
                }
            }
            return new Film { Places = Systems.Select((system, at) => (system.Name, Looks: places[at].ToArray())).ToDictionary(one => one.Name, one => one.Looks) };
        }
        finally { Marshal.FreeHGlobal(memory); Check(libera_spawnable_host_release(host)); }
    }

    private static void Check(int result) { if (result != 0) throw new InvalidOperationException("Native operation failed: " + result); }
    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

    [DllImport(Library)] private static extern int libera_spawnable_host_create(byte[] package, ulong size, uint instances, ulong bytes, uint commands, uint instructions, out ulong host);
    [DllImport(Library)] private static extern int libera_spawnable_host_advance(ulong host, double time, double delta);
    [DllImport(Library)] private static extern int libera_spawnable_host_release(ulong host);
    [DllImport(Library)] private static extern int libera_spawnable_host_cpu_particle_count(ulong host, byte[] particle, out uint count);
    [DllImport(Library)] private static extern int libera_spawnable_host_cpu_particle_at(ulong host, byte[] particle, uint index, nint snapshot);
    [DllImport(Library)] private static extern int libera_spawnable_host_set_game_property(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[] values, uint width);
    [DllImport(Library)] private static extern int libera_spawnable_host_fire_game_signal(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name);
}
