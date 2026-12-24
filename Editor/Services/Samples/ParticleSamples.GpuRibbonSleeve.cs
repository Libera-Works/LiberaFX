using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// GpuRibbonSleeve (docs/site/fields.md): the ribbons and the dust of GpuRibbonDust with another look. Thin lines wear a sleeve of glowing
// grains that they pull along. The Fields read a second Trail of the same heads, half a second long, so only the dust beside the front lights up.
public static partial class ParticleSamples
{
    public const string RibbonSleeveName = "GpuRibbonSleeve";

    private static GraphSnapshot RibbonSleeve() => RibbonDust(new(
        "GpuRibbonSleeve · thin ribbons that wear a sleeve of glowing dust (GpuRibbonDust with another look)\n" +
        "1. Attribute Graph: the Point Set Path is a closed curve.\n" +
        "2. Ribbon heads (CPU) ride it. Their Topology graph keeps two Trails of each head: ◆ Ribbons, 4.2 seconds long, is drawn. ◆ Fresh, half a second long, is only read.\n" +
        "3. World Field: Sleeve is a Derived Field, how close a point is to the fresh part of a ribbon. Ribbon speed is the velocity of that part. Carry = Ribbon speed × Sleeve.\n" +
        "4. Dust (GPU), Update: Sleeve's Influence raises Heat, and Carry takes the dust along. Each grain holds on with its own strength (grip), so the sleeve frays behind the front.\n" +
        "5. The Ribbon material is weaker close to the camera (Camera Fade), so a ribbon that passes near you does not cover the picture.\n" +
        "1. Attribute Graph：Point Set「Path」は閉じた曲線です。\n" +
        "2. Ribbon heads（CPU）がその上を進みます。Topology Graph には Trail が 2 つあります。4.2 秒ぶんの ◆ Ribbons は描くため、0.5 秒ぶんの ◆ Fresh は読むだけです。\n" +
        "3. World Field：Sleeve は Derived Field で、リボンの新しい部分までの近さです。Ribbon speed はその部分の速度で、Carry = Ribbon speed × Sleeve です。\n" +
        "4. Dust（GPU）の Update：Sleeve の Influence が Heat を上げ、Carry が粒を連れていきます。つかまる強さ（grip）は粒ごとに違うので、光のそでは後ろへほどけていきます。\n" +
        "5. Ribbon material はカメラに近いと弱くなります（Camera Fade）。目の前を通るリボンが画面をおおいません。",
        GlowingLineMaterial.Create([1, .27f, .03f], soft: GlowingLineMaterial.SoftEnds.None, other: [1, .18f, .32f], near: (0, 12, .5)),
        .3, "Sleeve", 1.5, "Fresh", "@Heat * @Heat", """
            @Heat = max(@Heat * exp(dt * -1.1), smoothstep(0, 1, worldField("Sleeve:influence", @Position)));
            let grip = 0.4 + 1.2 * random(@Seed, 30u);
            @Velocity = (@Velocity + worldField("Carry:velocity", @Position) * grip * dt) * exp(dt * -1.3);

            """));
}
