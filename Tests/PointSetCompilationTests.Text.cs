using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Samples;

// #116 The text sample in the native runtime: a particle for each point, which stands on it while the word stands and has left it after the burst.
internal static partial class PointSetCompilationTests
{
    private static void TextSample(nint library)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var graph = ParticleSamples.Create(ParticleSamples.TextBurstName);
        var set = PointSetTable.Extract(graph).Sets.Single();
        var file = BakeFile.Read(set.Baked!.Bytes);
        var count = file.Values.Length / BakeFile.PointChannels;
        var system = graph.Nodes.Single(node => node.Kind.Value == "CpuParticle");
        Require(count is > 1000 and <= 4096 && CpuParticleCompilation.Parameter(system, "capacity").GetInt32() >= count, $"The word of the sample fits its system ({count} points).");
        var package = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        // Only the two attributes that the sample reads travel: 4 numbers a point; the other four stay at home.
        Require(package.Length < count * (BakeFile.PointChannels + 4) * sizeof(float) * 1.6, $"Attributes that nothing reads stay out of the package ({package.Length} bytes).");
        Check(Export<Create>("libera_spawnable_host_create")(package, (ulong)package.Length, 32, 256 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            var advance = Export<Advance>("libera_spawnable_host_advance");
            Point3[] After(int from, int to)
            {
                for (var step = from; step < to; step++) Check(advance(host, step / 60d, step == 0 ? 0 : 1 / 60d));
                return Positions(host, system.Id, Export<Count>("libera_spawnable_host_cpu_particle_count"), Export<Particle>("libera_spawnable_host_cpu_particle_at"), memory);
            }
            var stands = After(0, 199); // 3.3 s: all letters are there, none has burst
            Require(stands.Length == count, $"One particle for each point ({stands.Length} of {count}).");
            var places = Enumerable.Range(0, count).Select(i => (X: file.Values[i * BakeFile.PointChannels], Y: file.Values[i * BakeFile.PointChannels + 1])).ToHashSet();
            var near = stands.Count(p => places.Any(place => Math.Abs(place.X - p.X) < 2e-4 && Math.Abs(place.Y - p.Y) < 2e-4) && Math.Abs(p.Z) < 2e-4);
            Require(near == count, $"While the word stands, each particle is on a point of it ({near} of {count}).");
            var flies = After(199, 241); // 4 s: L, I and B have burst, A not yet
            var letter = file.Columns.Single(column => column.Name == "Letter").Values;
            var right = Enumerable.Range(0, count).Where(i => letter[i] == 5).Min(i => file.Values[i * BakeFile.PointChannels]);
            Require(flies.Count(p => Math.Abs(p.Z) > .05) > count / 5 && flies.Count(p => p.X >= right - 1e-3 && Math.Abs(p.Z) < 2e-4) >= letter.Count(value => value == 5),
                "The letters burst one after the other: the first has gone, the last still stands.");
        }
        finally { Marshal.FreeHGlobal(memory); Check(Export<Release>("libera_spawnable_host_release")(host)); }
        ManyPoints();
        Console.WriteLine($"Text sample: {count} particles stand on the points of the word and burst letter by letter; {package.Length} package bytes.");

        // #458: a Text with as many points as it may have is loaded. The table of Point Sets had a limit of 300 KiB in Core,
        // about 4,400 points of this effect, and the export said only that the package is not valid.
        void ManyPoints()
        {
            foreach (var (spacing, low, high) in new[] { (.03, 4000, 4300), (.028, 4500, 5000), (.0078, 50000, TextPointSource.MaximumPoints) })
            {
                var dense = graph with { Nodes = [.. graph.Nodes.Select(With)] };
                var points = BakeFile.Read(PointSetTable.Extract(dense).Sets.Single().Baked!.Bytes).Values.Length / BakeFile.PointChannels;
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(dense));
                Require(points >= low && points <= high && LiberaFx.Services.Native.PackageLoadCheck.Refusal(bytes) is null,
                    $"A Text of {points} points ({low} to {high} at a Spacing of {spacing}) is loaded ({bytes.Length} bytes).");

                GraphNodeSnapshot With(GraphNodeSnapshot node) => node with
                {
                    Parameters = node.Kind.Value != TextPointSource.TextKind ? node.Parameters
                        : [.. node.Parameters!.Select(p => p.Id == "spacing" ? p with { Value = System.Text.Json.JsonSerializer.SerializeToElement(spacing) } : p)],
                    ChildGraph = node.ChildGraph is { } child ? child with { Nodes = [.. child.Nodes.Select(With)] } : null
                };
            }
            CpuParticleCompilation.RequirePointSetSize(CpuParticleCompilation.MaximumPointSetBytes);
            try { CpuParticleCompilation.RequirePointSetSize(CpuParticleCompilation.MaximumPointSetBytes + 1L); }
            catch (InvalidDataException exception) when (exception.Message.Contains("65 MiB") && exception.Message.Contains("fewer points")) { return; }
            throw new InvalidOperationException("Point Sets that are too large for a package are refused with what to change.");
        }
    }
}
