using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Assets;

/// <summary>#347 Even Directions: the same directions on the CPU and with the GPU's operations, of length 1 and evenly spread, for any Number and Count.</summary>
internal static partial class PointSetCompilationTests
{
    // --even-directions
    public static void RunEvenDirections()
    {
        var library = NativeLibrary.Load(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            foreach (var shape in new[] { "sphere", "half", "circle" })
            {
                // The smallest angle between two neighbours, as a part of the best possible one: for n caps on an area, about Square Root(8 Pi / (Square Root(3) n)) on a sphere.
                foreach (var count in new[] { 12, 140, 1000 })
                {
                    var made = Directions(library, shape, count, count, wired: count == 140);
                    var nearest = Enumerable.Range(0, count).Min(a => Enumerable.Range(0, count).Where(b => b != a).Min(b => Angle(made[a], made[b])));
                    var best = shape == "circle" ? Math.Tau / count : Math.Sqrt(8 * Math.PI / (Math.Sqrt(3) * count) / (shape == "half" ? 2 : 1));
                    Console.WriteLine($"{shape} {count}: smallest angle {nearest * 180 / Math.PI:F2} degrees, {nearest / best:P0} of the best");
                    Require(nearest > best * (shape == "circle" ? .999 : .8), $"{shape}, {count} directions: two are only {nearest * 180 / Math.PI} degrees apart.");
                    var middle = (made.Average(item => item.X), made.Average(item => item.Y), made.Average(item => item.Z));
                    Require(Math.Abs(middle.Item1) < .07 && Math.Abs(middle.Item3) < .07 && Math.Abs(middle.Item2 - (shape == "half" ? .5 : 0)) < .01, $"{shape}, {count} directions: their middle is {middle}.");
                    Require(shape != "half" || made.All(item => item.Y > 0), "The half sphere is the upper one.");
                    Require(shape != "circle" || made.All(item => item.Y == 0), "The circle is level.");
                }
                // A Count without sense and Numbers above it: still directions.
                foreach (var count in new[] { 0, 1, 2, -3 })
                    foreach (var wired in new[] { false, true }) _ = Directions(library, shape, count, 5, wired);
            }
        }
        finally { NativeLibrary.Free(library); }
        Console.WriteLine("PASS Even Directions: sphere, half sphere and circle, on the CPU and the GPU");
    }

    private static double Angle((float X, float Y, float Z) a, (float X, float Y, float Z) b)
    {
        double x = (double)a.X - b.X, y = (double)a.Y - b.Y, z = (double)a.Z - b.Z;
        return 2 * Math.Asin(Math.Min(1, Math.Sqrt(x * x + y * y + z * z) / 2));
    }

    /// <summary>The first <paramref name="numbers"/> directions of the CPU, each compared with the formula and with the GPU.</summary>
    private static (float X, float Y, float Z)[] Directions(nint library, string shape, int count, int numbers, bool wired)
    {
        var graph = Stage(Numbered(Cards(Rockets(TestGraphs.Open("CpuEventRockets"), 1), numbers)), "Sparks", "CpuParticleSpawn", spawn =>
        {
            var own = spawn.Nodes.Single(node => node.Kind.Value == "EventOfParticle");
            var output = spawn.Nodes.Single(node => node.Kind.Value == "CpuParticleAttributesOutput");
            var even = Card("EvenDirections", "Even", ("shape", shape), ("count", wired ? 77.0 : (double)count));
            var number = Card("Float", "Count", ("value", (double)count));
            GraphConnectionSnapshot[] wire = wired ? [new(number.Id, even.Id, "count")] : [];
            return new([.. spawn.Nodes, even, number], [.. spawn.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != "position"), .. wire,
                new(own.Id, even.Id, "number", "place"), new(even.Id, output.Id, "position", "value")]);
        });
        graph = Map(graph, node => node.Name == "Sparks" ? With(node, "capacity", numbers) : node);
        var born = Play(library, graph, 8)[^1];
        Require(born.Length == numbers, $"{numbers} births: {born.Length}.");
        var stages = GpuKernelGroups.PrepareStages(EventBurstLowering.Lower(Map(graph, node => node.Name == "Sparks" ? With(node, RunsOnSetting.ParameterId, 1) : node)));
        var kernel = GpuKernelGroups.LowerStages(stages.Nodes.Single(node => node.Name == "Sparks"), 1, 1000).Kernels.Single(item => item.Id == "spawn");
        var n = Math.Max(count, 1);
        return [.. Enumerable.Range(0, numbers).Select(index =>
        {
            var place = (index + .5) / n % 1;
            var y = shape == "circle" ? 0 : shape == "half" ? 1 - place : 1 - 2 * place;
            var angle = (shape == "circle" ? (double)index / n : index * (3 - Math.Sqrt(5)) / 2) % 1 * Math.Tau;
            var radius = Math.Sqrt(1 - y * y);
            double[] wanted = [Math.Cos(angle) * radius, y, Math.Sin(angle) * radius];
            bool Near((float X, float Y, float Z) got) => Math.Abs(got.X - wanted[0]) < 2e-4 && Math.Abs(got.Y - wanted[1]) < 1e-6 && Math.Abs(got.Z - wanted[2]) < 2e-4 &&
                Math.Abs(Math.Sqrt((double)got.X * got.X + (double)got.Y * got.Y + (double)got.Z * got.Z) - 1) < 2e-6;
            var label = $"{shape}, {index} of {count}{(wired ? " by a wire" : "")}: not ({string.Join(", ", wanted)})";
            var cpu = born.OrderBy(item => Math.Abs(item.X - wanted[0]) + Math.Abs(item.Y - wanted[1]) + Math.Abs(item.Z - wanted[2])).First();
            Require(Near(cpu), $"CPU {label}: {cpu}.");
            var made = GpuKernelGroupTests.Written(kernel, "Position", [], new() { ["spawnIndex"] = [index] });
            Require(Near((made[0], made[1], made[2])), $"GPU {label}: ({made[0]}, {made[1]}, {made[2]}).");
            return cpu;
        })];
    }
}
