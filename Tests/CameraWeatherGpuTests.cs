using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

// #128 Owner Discontinuity on GPU particles: the GPU weather samples deliver Happened, Kind, Distance, Offset and the
// Delta Matrix as six Float4 rows (render_config gpuDiscontinuity) computed by the effect VM each frame; the engines
// upload them to the GPU Update program. The rows are read back from the native host on the jump frame and the GPU
// Update's reaction is applied to them here the way the program does (kill / move particles older than this step),
// then compared with what the CPU twins do.
internal static partial class CameraWeatherTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int RootValue(ulong host, byte[] id, out Value value);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ChildValue(ulong host, byte[] container, ulong instance, byte[] id, out Value value);
    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct Value { public double X, Y, Z, W; public uint ComponentCount, Reserved; }

    private static void VerifyGpuJumps(Host native, RootValue rootValue, ChildValue childValue)
    {
        // Snow: a 3 m jump leaves the far-jump gate at 0; a 100 m jump sets it, so Update kills. The gate is an input of the Update, and
        // the inputs of a Particle card on the GPU travel in the rows of the discontinuity: one number is the first of the row Offset.
        var snow = ParticleSamples.Create(ParticleSamples.GpuCameraSnowFollow);
        RequireReads(snow, "discontinuityOffset");
        var (nearRows, nearAfter) = PlayGpu(native, rootValue, snow, Moved(3));
        Require(nearRows[1][0] == 0, "A near jump: the far-jump gate stays 0 (the flakes are kept).");
        var (farRows, farAfter) = PlayGpu(native, rootValue, snow, Moved(100));
        Require(farRows[1][0] == 1, "A far jump sets the GPU snow's far-jump gate.");
        Require(nearAfter[1][0] == 0 && farAfter[1][0] == 0, "The gate is 0 again on the frame after the jump.");
        const double dt = 1 / 60.0;
        // Update: @Lifetime = lerp(@Lifetime, 0, discontinuity * (Age > dt)): an older flake dies, a newborn one lives.
        double Life(double life, double age, double[][] rows) => life + (0 - life) * rows[1][0] * (age > dt ? 1 : 0);
        Require(Life(8, 0.5, farRows) == 0 && Life(8, dt, farRows) == 8 && Life(8, 0.5, nearRows) == 8,
            "GPU snow Update: a far jump kills the flakes born before it, keeps this step's (the burst) and a near jump keeps all.");

        // Dust: the camera turns 90 degrees about Y; the Delta Matrix rows move a mote ahead of the old anchor to the
        // same place ahead of the new one (the CPU twin's Emitter Delta Matrix: ahead along +X after the turn).
        var dust = LiberaFx.Tests.TwinFixtures.GpuCameraDustAhead();
        RequireReads(dust, "discontinuityDeltaMatrix");
        double[] turned = [0, 0, 1, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 0, 1];
        var (rows, after) = PlayGpu(native, rootValue, dust, turned);
        Require(rows[0][0] == 1 && after[0][0] == 0, "The dust's Happened (wired automatically) is 1 on the jump frame only.");
        double[] Move(double[] p, double[][] r) => [.. Enumerable.Range(0, 3).Select(i =>
            r[2 + i][0] * p[0] + r[2 + i][1] * p[1] + r[2 + i][2] * p[2] + r[2 + i][3])];
        var moved = Move([1, 0.5, 6], rows);
        Require(Math.Abs(moved[0] - 6) < 1e-6 && Math.Abs(moved[1] - 0.5) < 1e-6 && Math.Abs(moved[2] + 1) < 1e-6,
            $"GPU dust Update: a mote 6 m ahead moves to 6 m ahead along +X (got {string.Join(", ", moved)}).");
        // The same dust without a wire to its Delta Matrix input: that input is wired to Owner Discontinuity's own Delta Matrix.
        var bare = dust with { Connections = [.. dust.Connections.Where(edge => edge.TargetPortId != "discontinuityDelta")] };
        Require(bare.Connections.Count == dust.Connections.Count - 1, "The dust has one wire to its Delta Matrix input.");
        var (bareNear, _) = PlayGpu(native, rootValue, bare, Moved(3));
        Require(bareNear[0][2] > 2.9 && bareNear[0][2] < 3.1, "Distance is reported.");
        var (bareFar, bareAfter) = PlayGpu(native, rootValue, bare, Moved(100));
        Require(bareAfter.Skip(2).Select((row, i) => row[i]).All(v => Math.Abs(v - 1) < 1e-9),
            "Without a jump the auto-wired Delta Matrix is the identity.");
        Require(Math.Abs(bareFar[3][3]) < 1e-9 && Math.Abs(bareFar[2][3] - 100) < 1e-6 && Math.Abs(bareFar[1][0] - 100) < 1e-6,
            "On the far jump the auto-wired Delta Matrix and Offset carry the 100 m move.");

        // #377: an Effect node's instance has the same rows in the same frames.
        foreach (var (name, graph, jump, alone) in new[] { ("snow", snow, Moved(100), (farRows, farAfter)), ("dust", dust, turned, (rows, after)) })
        {
            var node = EffectNodeAssets.CreateNode(new EffectNodeAssets.LoadedEffect(Path.GetFullPath(name + ".lfxproj"), graph, "1", []), null, null, 0, 0);
            var start = FinishFixtures.Node("OnStart");
            var container = node.Id.ToByteArray(bigEndian: true);
            var inside = PlayGpu(native, (ulong host, byte[] id, out Value value) => childValue(host, container, 1, id, out value),
                new GraphSnapshot([start, node], [new(start.Id, node.Id, "spawn", "then")]), jump);
            Require(alone.Item1.Concat(alone.Item2).Zip(inside.Jump.Concat(inside.After)).All(pair => pair.First.SequenceEqual(pair.Second)),
                $"The GPU {name} in an Effect node gets the rows it gets alone.");
        }
    }

    private static void RequireReads(GraphSnapshot sample, string uniform)
    {
        var gpu = Flatten(LiberaFx.Converter.Cpu.RunsOnLowering.Lower(sample)).Single(node => node.Kind.Value == "GpuParticle");
        var update = GpuParticleEditorService.ReadState(gpu).Program.Kernels.Single(kernel => kernel.Stage == LiberaFx.Converter.Gpu.KernelStage.Update);
        Require(update.Nodes.Any(node => node.Uniform == uniform), $"The GPU Update reads '{uniform}'.");
    }

    // Plays a GPU sample's effect graph as Play does and returns the six gpuDiscontinuity rows (row 0 = Happened, Kind,
    // Distance; row 1 = Offset; rows 2-5 = Delta Matrix) on the jump frame and on the frame after it.
    private static (double[][] Jump, double[][] After) PlayGpu(Host native, RootValue rootValue, GraphSnapshot graph, double[] jumpMatrix)
    {
        var package = SpawnableGroupPackage.Compile(graph);
        using var render = JsonDocument.Parse(package.Templates.Count == 0 ? package.RootRenderConfiguration : package.Templates[0].RenderConfiguration);
        var binding = render.RootElement.GetProperty("gpuDiscontinuity").EnumerateArray().Single();
        var ids = binding.GetProperty("rowNodeIds").EnumerateArray().Select(id => id.GetGuid().ToByteArray(bigEndian: true)).ToArray();
        Require(ids.Length == 6, "gpuDiscontinuity carries six rows.");
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        Require(native.Create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host) == 0, "host create");
        try
        {
            double[][] Rows() => [.. ids.Select(id =>
            {
                Require(rootValue(host, id, out var value) == 0 && value.ComponentCount == 4, "A discontinuity row is a FloatX4.");
                return new[] { value.X, value.Y, value.Z, value.W };
            })];
            void Set(string name, double[] values) => Require(native.Property(host, Name(name), values, (uint)values.Length) == 0, "set " + name);
            Set(GameIoSchema.CurrentCameraProperty, Identity);
            Set(GameIoSchema.DiscontinuityProperty, [0]);
            Require(native.Advance(host, 0, 0) == 0, "advance");
            for (var frame = 1; frame <= 30; frame++) Require(native.Advance(host, frame / 60.0, 1 / 60.0) == 0, "advance");
            Require(Rows()[0][0] == 0, "Happened is 0 before the jump.");
            Set(GameIoSchema.CurrentCameraProperty, jumpMatrix);
            Set(GameIoSchema.DiscontinuityPreviousProperty, Identity);
            Set(GameIoSchema.DiscontinuityNextProperty, jumpMatrix);
            Set(GameIoSchema.DiscontinuityKindProperty, [OwnerDiscontinuityLowering.KindCameraCut]);
            Set(GameIoSchema.DiscontinuityProperty, [1]);
            Require(native.Advance(host, 31 / 60.0, 1 / 60.0) == 0, "advance");
            var jump = Rows();
            Set(GameIoSchema.DiscontinuityProperty, [0]);
            Require(native.Advance(host, 32 / 60.0, 1 / 60.0) == 0, "advance");
            return (jump, Rows());
        }
        finally { native.Release(host); }
    }
}
