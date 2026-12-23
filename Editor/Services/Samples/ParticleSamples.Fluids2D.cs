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

    // The force goes round once in 4 s, so a wave runs around the basin.
    private static Fluid2DSettings CirclingWater(Fluid2DSettings fluid) =>
        fluid with { SourceEnabled = false, SourceDensity = 0, Forces = Swing(1.57f, 1.5708f, 1.1f, 1.1f) };

    // Force = (x sin(speed t), y sin(speed t + phase)).
    private static Fluid2DForceNode[] Swing(float speed, float phase, float x, float y)
    {
        static Fluid2DForceNode Card(int number, Fluid2DForceKind kind, float x = 0, float y = 0, int a = 0, int b = 0) => new()
        {
            Id = Number(number), Kind = kind, X = x, Y = y, InputA = a == 0 ? null : Number(a), InputB = b == 0 ? null : Number(b)
        };
        static Guid Number(int number) => new(number, 0x368, 0x2d, 0, 0, 0, 0, 0, 0, 0, 0);
        return
        [
            Card(1, Fluid2DForceKind.Time), Card(2, Fluid2DForceKind.Acceleration, speed, speed), Card(3, Fluid2DForceKind.Multiply, a: 1, b: 2),
            Card(4, Fluid2DForceKind.Acceleration, 0, phase), Card(5, Fluid2DForceKind.Add, a: 3, b: 4), Card(6, Fluid2DForceKind.Sine, a: 5),
            Card(7, Fluid2DForceKind.Acceleration, x, y), Card(8, Fluid2DForceKind.Multiply, a: 6, b: 7)
        ];
    }
}
