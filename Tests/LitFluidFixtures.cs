using System.Globalization;
using System.IO;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

/// <summary>
/// #349: the lines of place.txt (Fluid2DPlaceFixtures says what they mean) for the two lit Fluid 3D samples: the same light of the
/// scene, the same light from all around and the same camera in every engine. The numbers behind "shows" are what the engines
/// showed when this was written, alike within a hundredth: an engine that takes the light in another unit or from another side fails.
/// </summary>
internal static class LitFluidFixtures
{
    public static void Write(string directory, StringBuilder lines)
    {
        string Text(double value) => value.ToString("0.#####", CultureInfo.InvariantCulture);
        foreach (var sample in new[] { ParticleSamples.LitSmokeName, ParticleSamples.LitExplosionName })
            File.WriteAllBytes(Path.Combine(directory, sample + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(ParticleSamples.Create(sample))));
        // Unreal cannot read the light from all around and takes the fluid's own; the others get that one from the scene.
        var own = new Fluid3DLight();
        lines.Append($"ambient {Text(own.AmbientR)} {Text(own.AmbientG)} {Text(own.AmbientB)}\n");

        // The boxes start at the origin. The camera looks along +Z, so +X is on the right of the picture.
        lines.Append("camera 0.625 0.9 -2.2 0.625 0.7 0.625 40\n");
        void Smoke(string name, string sun, double low, double high)
        {
            lines.Append($"sun {sun}\nplay {ParticleSamples.LitSmokeName}.lfxp 50\npicture lit-smoke-{name}\nshows 0.625 0.35 0.625 {Text(low)}\nshows 0.625 0.6 0.625 {Text(high)}\n");
        }
        Smoke("right", "1 0.45 0 1", .971, 1.042);
        lines.Append("brighter 0.72 0.35 0.625 0.5 0.35 0.625\n");
        Smoke("left", "-1 0.45 0 1", 1.182, .694);
        lines.Append("brighter 0.5 0.35 0.625 0.72 0.35 0.625\n");
        Smoke("front", "0.3 0.6 -1 1", 1.149, 1.079);
        Smoke("behind", "0.3 0.4 1 1", .463, .482);
        Smoke("no-sun", "0 1 0 0", .444, .444);
        lines.Append("camera 0.675 0.9 -2.2 0.675 0.7 0.675 40\n");
        foreach (var (frames, up, light) in new[] { (15, .35, .504), (30, .4, .297), (60, .7, .351) })
            lines.Append($"sun 1 0.6 -0.4 0.8\nplay {ParticleSamples.LitExplosionName}.lfxp {frames}\npicture lit-explosion-{frames}\nshows 0.675 {Text(up)} 0.675 {Text(light)}\n");
        lines.Append("sun 0 1 0 0\n");
    }
}
