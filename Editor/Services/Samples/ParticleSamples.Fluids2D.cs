using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Samples;

// #368 The 2D fluid samples: smoke and fire in a box twice as high as wide, where they fade before its top; a wave that a force drives round a basin.
public static partial class ParticleSamples
{
    private static Fluid2DSettings SmokeColumn(Fluid2DSettings fluid) => fluid with
    {
        Height = 2 * fluid.Width, DomainHeight = 2 * fluid.DomainWidth, SourceY = .08f, SourceRadius = .13f, SourceDensity = 6,
        SourceVelocityY = .5f, Buoyancy = .3f, Vorticity = 1.5f, DensityDissipation = .8f, VelocityDissipation = .8f, Forces = Gusts(.07f, 6),
        ColorR = .75f, ColorG = .8f, ColorB = .9f
    };

    private static Fluid2DSettings FireColumn(Fluid2DSettings fluid) => fluid with
    {
        Height = 2 * fluid.Width, DomainHeight = 2 * fluid.DomainWidth, SourceY = .08f, SourceRadius = .2f,
        SourceVelocityY = .5f, Buoyancy = .42f, Vorticity = 1.5f, DensityDissipation = 1, VelocityDissipation = .9f, CoolingRate = 1.8f, Forces = Gusts(.11f, 7)
    };

    // A curl noise that changes with the time, so the column sways and breaks up.
    private static Fluid2DForceNode[] Gusts(float strength, float frequency) =>
        [new() { Id = new(9, 0x368, 0x2d, 0, 0, 0, 0, 0, 0, 0, 0), Kind = Fluid2DForceKind.CurlNoise, Strength = strength, Frequency = frequency, AnimationSpeed = .7f, Seed = 5 }];
}
