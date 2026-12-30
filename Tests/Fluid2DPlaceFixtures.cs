using System.Globalization;
using System.IO;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;

namespace LiberaFx.Tests;

/// <summary>
/// place-*.lfxp and place.txt: where the plane of a Fluid 2D stands, and which way round. Water at rest under a Transform that
/// moves, turns and scales it, so that every point of the plane is known to be water or not. The three engines play the same list
/// and look at the same points: Unreal Libera.Runtime.Spawnable.Fluid2DPlace, Unity LiberaFluid2DPlaceVerification, Godot
/// fluid_2d_place_smoke and the three smokes that extend it. Lines of place.txt, all in effect space (X right, Y up, Z forward, metres):
/// camera (eye, look, vertical field of view in degrees), orthographic (eye, look, height of the view in metres), play (file, frames of 1/60 s; the camera has nothing else to see),
/// picture (its name), wet and dry (a point that shows water or the black background), moved (a point, then three others: the
/// picture has changed since the one before it, and nearest to the first), brighter (a point whose red and green light, linear, is
/// at least 1.2 times that of each of the others), even (a point whose light is within a tenth of that of each of the others),
/// dim (a point, then a limit: its light is less), tier (a quality tier, then frames that go on playing with it),
/// ambient (red, green, blue: the light of the scene from all around) and sun (where its directional light stands, then its brightness:
/// what a white matte surface shows; 0 = none), both for what is played after them, shows (a point, its red and green light, linear: within a tenth).
/// </summary>
internal static class Fluid2DPlaceFixtures
{
    private const double Width = 2, Height = 1, Pool = .35, Depth = .25;
    private static readonly double[] Position = [.5, .4, .3], Rotation = [20, 25, 15], Scale = [1.3, .8, 1.1];

    public static void Write(string directory)
    {
        var lines = new StringBuilder("camera -1.5 2.6 -4 0.5 0.4 0.3 40\n");
        var parts = new List<int>();
        void Point(string kind, bool flat, params (double U, double V)[] places)
        {
            lines.Append(kind);
            foreach (var (u, v) in places)
                foreach (var value in Place(flat, u, v)) lines.Append(' ').Append(value.ToString("0.#####", CultureInfo.InvariantCulture));
            lines.Append('\n');
        }

        // Side-view water fills the lower third: this shows the place, the size and which way is up.
        Save("place-water", new() { Model = Fluid2DModel.FreeSurface, SourceEnabled = false, InitialWaterDepth = (float)Pool });
        lines.Append("play place-water.lfxp 10\npicture place-water\n");
        foreach (var u in new[] { .05, .5, .95 })
        {
            Point("wet", false, (u, .1));
            Point("dry", false, (u, .6));
            Point("dry", false, (u, .95));
            Point("dry", false, (u, -.12));
        }
        Point("dry", false, (-.08, .1));
        Point("dry", false, (1.08, .1));

        // Top-down water lies in the x-z plane and covers all of it; a source near one corner shows which corner.
        Save("place-flat", new() { Model = Fluid2DModel.ShallowWater, SourceEnabled = false, InitialWaterDepth = (float)Depth });
        lines.Append("play place-flat.lfxp 6\npicture place-flat\n");
        foreach (var u in new[] { .05, .5, .95 })
        {
            Point("wet", true, (u, .06));
            Point("wet", true, (u, .94));
            Point("dry", true, (u, -.12));
            Point("dry", true, (u, 1.12));
        }
        Point("dry", true, (-.08, .5));
        Point("dry", true, (1.08, .5));
        Save("place-flat-source", new()
        {
            Model = Fluid2DModel.ShallowWater, InitialWaterDepth = (float)Depth,
            SourceEnabled = true, SourceX = .25f, SourceY = .25f, SourceRadius = .12f, SourceDensity = 1
        });
        lines.Append("play place-flat-source.lfxp 6\npicture place-flat-source\n");
        Point("moved", true, (.25, .25), (.75, .25), (.25, .75), (.75, .75));
        // The highlight: seen from where the still water sends the light to, it lies in the middle and fades to all four edges.
        // The light of LiberaFluid2DLight (Core/Shared/Shaders/Fluid2DShading), by hand and not through the code under test.
        var light = new[] { .3, .8, .5 }.Select(value => value / Math.Sqrt(.98)).ToArray();
        var middle = Place(true, .5, .5);
        var normal = Rotated([0, 1, 0]);
        var along = light.Zip(normal, (a, b) => a * b).Sum();
        var eye = middle.Select((value, axis) => value + 2.4 * (2 * along * normal[axis] - light[axis]));
        lines.Append("camera ").AppendJoin(' ', eye.Concat(middle).Append(50).Select(value => value.ToString("0.#####", CultureInfo.InvariantCulture)))
            .Append("\nplay place-flat.lfxp 6\npicture place-flat-light\n");
        Point("brighter", true, (.5, .5), (.5, .06), (.5, .94), (.05, .5), (.95, .5));
        // The rays of an orthographic camera are parallel: from the same side, the whole still water sends the light to it.
        lines.Append("orthographic ").AppendJoin(' ', eye.Concat(middle).Append(3).Select(value => value.ToString("0.#####", CultureInfo.InvariantCulture)))
            .Append("\nplay place-flat.lfxp 6\npicture place-flat-orthographic\n");
        Point("even", true, (.5, .5), (.5, .06), (.5, .94), (.05, .5), (.95, .5));
        // Turned over, its upper side is away from the light: no highlight, also where an engine turns the normal of a back face.
        Save("place-flat-over", new() { Model = Fluid2DModel.ShallowWater, SourceEnabled = false, InitialWaterDepth = (float)Depth }, [Rotation[0] + 180, .. Rotation[1..]]);
        lines.Append("play place-flat-over.lfxp 6\npicture place-flat-over\n");
        Point("wet", true, (.5, .5));
        lines.Append("dim ").AppendJoin(' ', middle.Append(.5).Select(value => value.ToString("0.#####", CultureInfo.InvariantCulture))).Append('\n');
        parts.Add(lines.Length);
        FluidMaterialFixtures.Write(directory, lines);
        parts.Add(lines.Length);
        // Two samples for the comparison of the engines' pictures: a plane that stands and one that lies.
        foreach (var (sample, frames, camera) in new[] { ("FluidSmoke", 150, "-1.8 1.2 -3.2 0 0 0 45"), ("FluidShallowWater", 60, "-7 6 -11 0 0 0 50") })
        {
            File.WriteAllBytes(Path.Combine(directory, sample + ".lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(ParticleSamples.Create(sample))));
            lines.Append($"camera {camera}\nplay {sample}.lfxp {frames}\npicture {sample}\n");
        }
        // #399: where a jet hits a pool, with the drops that the water throws.
        File.WriteAllBytes(Path.Combine(directory, "FluidSprayLook.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(ParticleSamples.FluidSprayLook())));
        // Frame 36, just after the first impact: the same drops in every engine. Later the rounding of the water has grown.
        lines.Append("camera 1 1.3 -3 1 0.8 1 22\nplay FluidSprayLook.lfxp 36\npicture FluidSprayFirst\nplay FluidSprayLook.lfxp 150\npicture FluidSprayLook\n");
        parts.Add(lines.Length);
        LitFluidFixtures.Write(directory, lines);
        var all = lines.ToString();
        File.WriteAllText(Path.Combine(directory, "place.txt"), all);
        // The same list in four parts, for Godot, which plays each in a process of its own. Tier 2 is what the materials leave behind.
        File.WriteAllText(Path.Combine(directory, "place-planes.txt"), all[..parts[0]]);
        File.WriteAllText(Path.Combine(directory, "place-materials.txt"), all[parts[0]..parts[1]]);
        File.WriteAllText(Path.Combine(directory, "place-samples.txt"), "tier 2 0\n" + all[parts[1]..parts[2]]);
        File.WriteAllText(Path.Combine(directory, "place-lit.txt"), "tier 2 0\n" + all[parts[2]..]);

        void Save(string name, Fluid2DSettings water, double[]? rotation = null)
        {
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            var (fluidGraph, fluid) = LocalFieldTestGraphs.AddFluid(graph);
            GpuParticleEditorService.Apply(fluidGraph, fluid.Id, [new() { Action = "fluid-renderer", SizeScale = 1 }], requireValid: true);
            GpuParticleEditorService.Apply(fluidGraph, fluid.Id, [new()
            {
                Action = "fluid-settings",
                Fluid2D = water with
                {
                    Width = 64, Height = 32, DomainWidth = (float)Width, DomainHeight = (float)Height, PressureIterations = 64,
                    MaximumSubsteps = 32, SourceVelocityX = 0, SourceVelocityY = 0, Buoyancy = 0, Gravity = 9.81f, MaximumWaterSpeed = 4,
                    VelocityDissipation = 0, DensityDissipation = 0, ColorR = .1f, ColorG = .4f, ColorB = 1, ExposureCompensation = 1
                }
            }], requireValid: true);
            var matrix = fluidGraph.CreateNode(new("Transform"));
            foreach (var (id, value) in new[] { ("position", Position), ("rotation", rotation ?? Rotation), ("scale", Scale) })
                fluidGraph.SetParameter(matrix, id, JsonSerializer.SerializeToElement(value));
            if (!fluidGraph.TryConnectNodes(matrix, fluidGraph.GetNode(fluid.Id), out var error, targetPortId: "drawMatrix", sourcePortId: "value"))
                throw new InvalidOperationException(error);
            var snapshot = graph.CreateSnapshot() with { AutoDestroyWhenIdle = false };
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(snapshot))));
        }
    }

    /// <summary>A place of the plane (0 to 1 both ways) in effect space: the matrix of the node Transform (makeTransform in Core).</summary>
    private static double[] Place(bool flat, double u, double v)
    {
        var x = (u - .5) * Width;
        var second = (v - .5) * Height;
        double[] point = flat ? [x, 0, second] : [x, second, 0];
        return Rotated(point.Zip(Scale, (value, scale) => value * scale).ToArray()).Zip(Position, (value, origin) => value + origin).ToArray();
    }

    private static double[] Rotated(double[] point)
    {
        var (sr, cr) = Math.SinCos(Rotation[0] * Math.PI / 180);
        var (sp, cp) = Math.SinCos(Rotation[1] * Math.PI / 180);
        var (sy, cy) = Math.SinCos(Rotation[2] * Math.PI / 180);
        double[][] rows =
        [
            [cy * cp, cy * sp * sr - sy * cr, -cy * sp * cr - sy * sr],
            [sy * cp, sy * sp * sr + cy * cr, -sy * sp * cr + cy * sr],
            [sp, -cp * sr, cp * cr]
        ];
        return rows.Select(row => row.Zip(point, (value, other) => value * other).Sum()).ToArray();
    }
}
