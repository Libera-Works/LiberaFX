using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #357 DarkFlame and ToonFlame (docs/site/flame-picture.md): one Procedural Texture, the flame of FlamePicture, on sprites. One
// large sprite stands still and shows the whole picture; small ones of the same picture rise behind its foot. Embers and a glow
// complete it. Both effects have the same layers; the toon one has flat colours and lets things shrink where the other fades them.
public static partial class ParticleSamples
{
    public const string DarkFlameName = "DarkFlame";
    public const string ToonFlameName = "ToonFlame";

    private static GraphSnapshot Flame(bool toon)
    {
        var root = new Builder();
        // The first layer is drawn first, so the glow is behind the flame.
        AddLayer(root, new Layer("Glow")
        {
            Capacity = 32, Rate = 6, ShapeCenter = [0, .95, 0], Life = (1, 1.4), Size = [3.4, 3.4], SizeRandom = .12, SizeOverLife = (.9, 1.1),
            ColorStart = [.42, .07, .8, 1], ColorEnd = [.3, .03, .65, 1], Alpha = [(0, 0), (.4, toon ? .1 : .16), (1, 0)]
        });
        // Soft particles: the flame has no hard line where it meets the ground. The toon one keeps its flat colours to the edge. Its foot fills
        // the last row of the picture, and a picture repeats: read to its very edge, dashes of the foot stand above the flame.
        Guid Shown(string name, ProceduralRecipe recipe)
        {
            var picture = root.AddProcedural("ProceduralTexture", name + " picture", recipe);
            var material = root.AddProcedural("ProceduralMaterial", name + " material", toon
                ? ProceduralResourceSchema.Default("ProceduralMaterial") with { Operations = [Called("Not to the very edge", Pixel(3, 0, 0, [.99f, .99f, 0, 0, 0, .5f, .5f])), Pixel(30, 1, 0, [0])], OutputRegister = 2 }
                : SoftSmokeMaterial with { Blend = "alpha" });
            root.Wire(picture, material, "texture0", "value");
            return material;
        }
        // On a ring around the foot and drawn before the large flame: from every side most of them stand beside it, and none covers its dark heart.
        AddLayer(root, new Layer("Small flames")
        {
            Capacity = 32, Rate = 6, Shape = EmitShape.GroundCircle, ShapeSize = [.85], ShapeCenter = [0, .42, 0], Velocity = [0, .4, 0], VelocitySpread = [.12, .15, 0],
            Life = (.8, 1.3), Size = [.9, .9], SizeRandom = .3, SizeOverLife = toon ? (1, 0) : (.7, 1.15),
            Alpha = toon ? [(0, 1), (1, 1)] : [(0, 0), (.25, .85), (.55, .7), (1, 0)], SharedMaterial = Shown("Small flame", toon ? FlamePicture.SmallToon() : FlamePicture.SmallSoft())
        });
        AddLayer(root, new Layer("Flame")
        {
            Capacity = 1, Burst = 1, ShapeCenter = [0, 1.2, 0], Life = (1e6, 1e6), Size = [2.4, 2.4], Alpha = [(0, 1), (1, 1)], SharedMaterial = Shown("Flame", toon ? FlamePicture.Toon() : FlamePicture.Soft())
        });
        AddLayer(root, new Layer("Embers")
        {
            Capacity = 128, Rate = toon ? 10 : 20, Shape = EmitShape.Box, ShapeSize = [.85, .3, .2], ShapeCenter = [0, .5, 0], Velocity = [0, 1.3, 0], VelocitySpread = [.25, .5, .15],
            Life = (.8, 1.8), Size = toon ? [.07, .07] : [.045, .045], SizeRandom = .5, SizeOverLife = (1, toon ? 0 : .4), Drag = .4, NoiseStrength = 2.5, NoiseFrequency = 1.1,
            ColorStart = toon ? [1.3, .85, 1.25, 1] : [2.6, 1.1, 3, 1], ColorEnd = toon ? [.42, .08, .75, 1] : [.7, .08, 1.6, 1],
            Alpha = toon ? [(0, 1), (1, 1)] : [(0, 0), (.1, 1), (.7, .8), (1, 0)], Material = toon ? ToonEmberMaterial : null
        });
        root.Comment((toon ? "ToonFlame" : "DarkFlame") + " · a flame drawn by nodes, on sprites (#357)\n" +
            "Open the Procedural Texture \"Flame picture\": Noise, Curve and Displace make the flame and a Color Ramp gives it its colours. Change the ramp first; the shape stays. The picture repeats every 3 seconds. The layer Flame shows it on one large sprite. Small flames show a simpler picture, \"Small flame picture\", because fine detail turns into specks on a small sprite. DarkFlame and ToonFlame are built the same way and differ mostly in the ramp: Smooth in one, Step in the other.\n" +
            "Procedural Texture「Flame picture」を開いてください。ノイズ・カーブ・ディスプレイスで炎の形を作り、色のグラデーションで色を付けています。まずグラデーションを変えてみてください。形はそのまま残ります。絵は 3 秒でくり返します。「Flame」はこの絵を大きなスプライト 1 枚に出します。「Small flames」には、もっと簡単な絵「Small flame picture」を使います。細かい模様は、小さなスプライトでは点々に見えるからです。DarkFlame と ToonFlame は作り方が同じで、おもな違いはグラデーションです。片方は「スムーズ」、もう片方は「ステップ」です。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // A disk with a hard edge, times the particle's colour.
    internal static readonly ProceduralRecipe ToonEmberMaterial = ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations = [Pixel(1, 0, 0, [1, 1, 1, 1]), Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(25, 2, 0, []), Pixel(26, 3, 0, [.1f, .2f]), Pixel(29, 1, 4, [])], OutputRegister = 5
    };
}
