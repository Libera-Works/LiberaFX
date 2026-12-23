using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// The two lit Fluid 3D samples (docs/design/fluid-3d-light.md, #349). Both play once and end by themselves: the source stops,
// the smoke thins out, and the group's Life Time ends when nothing is left to see. The box is taller than wide and the smoke is
// gone before it fills it, so the walls never show.
public static partial class ParticleSamples
{
    public const string LitSmokeName = "Fluid3DThickSmoke";
    public const string LitExplosionName = "Fluid3DExplosion";

    private static GraphSnapshot LitFluid3D(string name)
    {
        var explosion = name == LitExplosionName;
        var settings = (explosion ? LitExplosion : LitSmoke) with
        {
            Light = new Fluid3DLight { Source = Fluid3DLightSource.Scene }
        };
        var burst = new Builder();
        burst.Add("Fluid3D", explosion ? "Explosion" : "Thick smoke", (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(new GpuEditorState { Fluid3D = settings }, GpuParticleEditorService.Json)));
        burst.Add("LifeTime", "Until the smoke is gone", ("seconds", "float", explosion ? 4d : 6d));
        var root = new Builder();
        var start = root.Add("OnStart", "Play once");
        var group = root.AddChild("SpawnableGroup", explosion ? "Explosion" : "Smoke", burst.Graph);
        root.Wire(start, group, "spawn", "then");
        root.Comment(explosion
            ? "Fluid3DExplosion · fuel burns for a tenth of a second; the fire lights the smoke around it from inside.\n" +
              "Lit by the scene's main directional light, with the shadow that the smoke casts on itself. 72 × 96 × 72 cells in a 1.35 × 1.8 × 1.35 m box; ends by itself after 4 s.\n" +
              "燃料が一瞬だけ燃え、火が内側から煙を照らします。シーンのメインのライトで影が付き、4 秒で終わります。"
            : "Fluid3DThickSmoke · a dense puff of smoke with a bright side and a dark side.\n" +
              "Lit by the scene's main directional light, with the shadow that the smoke casts on itself. 80 × 104 × 80 cells in a 1.25 × 1.625 × 1.25 m box; ends by itself after 6 s.\n" +
              "明るい側と暗い側がはっきり分かれる濃い煙です。シーンのメインのライトで影が付き、6 秒で終わります。");
        return root.Graph;
    }

    // Core/tests/Gpu/Fluid3DLightPictures.cpp draws both on the CPU with the same values.
    private static Fluid3DSettings LitSmoke => Fluid3DPresets.Create(Fluid3DModel.Smoke) with
    {
        Width = 80, Height = 104, Depth = 80, DomainWidth = 1.25f, DomainHeight = 1.625f, DomainDepth = 1.25f, SourceY = .148f, SourceRadius = .13f, SourceVelocityY = 1.4f, SourceSeconds = 1, DensityDissipation = 1.2f,
        VelocityDissipation = 1.2f, Absorption = 180, Vorticity = 9, Forces = Swirl(.1f, 9)
    };

    private static Fluid3DSettings LitExplosion => Fluid3DPresets.Create(Fluid3DModel.Combustion) with
    {
        Width = 72, Height = 96, Depth = 72, DomainWidth = 1.35f, DomainHeight = 1.8f, DomainDepth = 1.35f, FuelBurnRate = 6, HeatYield = 1.2f, CoolingRate = 1.1f, SourceY = .22f, SourceRadius = .19f,
        SourceAmount = 400, SourceVelocityY = 1.4f, SourceSeconds = .1f, DensityDissipation = 2.2f, VelocityDissipation = 3,
        Buoyancy = 1.2f, Absorption = 260, Emission = 7, Vorticity = 14, Forces = Swirl(.25f, 10)
    };

    private static IReadOnlyList<Fluid3DForceNode> Swirl(float strength, float frequency) =>
    [
        new Fluid3DForceNode
        {
            Id = new Guid("34900000-0000-0000-0000-000000000001"), Kind = Fluid2DForceKind.CurlNoise, Strength = strength,
            Frequency = frequency, Seed = 7, AnimationSpeed = 1
        }
    ];
}
