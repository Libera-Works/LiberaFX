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
            Capacity = 1, Burst = 1, ShapeCenter = Heart, Life = (1e6, 1e6), Size = [2.7, 2.7], ColorStart = [.36, .05, .85, 1], ColorEnd = [.36, .05, .85, 1], Alpha = [(0, .3), (1, .3)]
        });
        // Soft particles: the flame has no hard line where it meets the ground. The toon one keeps its flat colours to the edge. Its foot fills
        // the last row of the picture, and a picture repeats: read to its very edge, dashes of the foot stand above the flame.
        Guid Shown(string name, Guid picture, ProceduralRecipe? own = null)
        {
            var material = root.AddProcedural("ProceduralMaterial", name + " material", own ?? (toon
                ? ProceduralResourceSchema.Default("ProceduralMaterial") with { Operations = [Called("Not to the very edge", Pixel(3, 0, 0, [.99f, .99f, 0, 0, 0, .5f, .5f])), Pixel(30, 1, 0, [0])], OutputRegister = 2 }
                : SoftSmokeMaterial with { Blend = "alpha" }));
            root.Wire(picture, material, "texture0", "value");
            return material;
        }
        // On a ring around the foot: from every side most of them stand beside the large flame. Two layers with the same particles: one is drawn
        // before the large flame and shows the small flames behind it, the other is drawn after it and shows the nearer ones.
        var small = Shown("Small flame", root.AddProcedural("ProceduralTexture", "Small flame picture", toon ? FlamePicture.SmallToon() : FlamePicture.SmallSoft()), FlamePicture.SmallMaterial(!toon));
        Layer Small(string name, bool nearer) => new(name)
        {
            Side = (Heart, nearer),
            Capacity = 32, Rate = toon ? 9 : 6, Shape = EmitShape.GroundCircle, ShapeSize = [toon ? .85 : .62], ShapeCenter = [0, .32, 0], Velocity = [0, toon ? .3 : .16, 0], VelocitySpread = [.08, .03, 0],
            Life = (.8, 1.3), Size = [.9, .9], SizeRandom = .15, SizeOverLife = toon ? (.9, 0) : (.7, 1.1),
            Alpha = toon ? [(0, 1), (1, 1)] : [(0, 0), (.2, 1), (.6, .9), (1, 0)], SharedMaterial = small
        };
        AddLayer(root, Small("Small flames", nearer: false));
        AddLayer(root, new Layer("Flame")
        {
            Capacity = 1, Burst = 1, ShapeCenter = Heart, Life = (1e6, 1e6), Size = [2.4, 2.4], Alpha = [(0, 1), (1, 1)], SharedMaterial = Shown("Flame", root.AddProcedural("ProceduralTexture", "Flame picture", FlamePicture.InBlocks(toon)))
        });
        // On the dark body of the toon flame a small dark flame is only a thin line, so the toon one has none in front.
        if (!toon) AddLayer(root, Small("Small flames in front", nearer: true));
        AddLayer(root, new Layer("Embers")
        {
            Capacity = 128, Rate = toon ? 10 : 20, Shape = EmitShape.Box, ShapeSize = [.85, .3, .2], ShapeCenter = [0, .5, 0], Velocity = [0, 1.3, 0], VelocitySpread = [.25, .5, .15],
            Life = (.8, 1.8), Size = toon ? [.07, .07] : [.045, .045], SizeRandom = .5, SizeOverLife = (1, toon ? 0 : .4), Drag = .4, NoiseStrength = 2.5, NoiseFrequency = 1.1,
            ColorStart = toon ? [1.3, .85, 1.25, 1] : [2.6, 1.1, 3, 1], ColorEnd = toon ? [.42, .08, .75, 1] : [.7, .08, 1.6, 1],
            Alpha = toon ? [(0, 1), (1, 1)] : [(0, 0), (.1, 1), (.7, .8), (1, 0)], Material = toon ? ToonEmberMaterial : null
        });
        root.Comment((toon ? "ToonFlame" : "DarkFlame") + " · a flame of darkness, drawn by nodes, on sprites (#357)\n" +
            "A flame of darkness, not a natural fire: its body is dark, and its torn violet edge gives the light.\n" +
            "Open the Procedural Texture \"Flame picture\": Noise, Curve and Displace make the flame and a Color Ramp gives it its colours. Change the ramp first; the shape stays. The picture repeats every 3 seconds. The layer Flame shows it on one large sprite. Small flames show a simpler picture, \"Small flame picture\", because fine detail turns into specks on a small sprite. It holds four flames, and each particle shows one of them. DarkFlame and ToonFlame are built the same way and differ mostly in the ramp: soft in one, flat colours with hard borders in the other.\n" +
            "闇の炎で、自然の火ではありません。体は暗く、ちぎれた紫の縁が光ります。\n" +
            "Procedural Texture「Flame picture」を開いてください。ノイズ・カーブ・ディスプレイスで炎の形を作り、色のグラデーションで色を付けています。まずグラデーションを変えてみてください。形はそのまま残ります。絵は 3 秒でくり返します。「Flame」はこの絵を大きなスプライト 1 枚に出します。「Small flames」には、もっと簡単な絵「Small flame picture」を使います。細かい模様は、小さなスプライトでは点々に見えるからです。DarkFlame と ToonFlame は作り方が同じで、おもな違いはグラデーションです。片方はなめらかな色、もう片方は境目のはっきりした平らな色です。小さな絵には炎が 4 つあり、パーティクルごとに 1 つを出します。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // The middle of the large flame.
    private static readonly double[] Heart = [0, 1.2, 0];

    // A sprite's render graph that gives size 0 to the particles on the other side of a place, seen along the camera's view direction.
    private static GraphSnapshot OnOneSide(GraphSnapshot render, double[] than, bool nearer)
    {
        var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind).Id;
        var particle = render.Nodes.First(node => node.Kind.Value == RenderGraphSchema.ParticleKind).Id;
        var size = render.Connections.Single(edge => edge.TargetNodeId == output && edge.TargetPortId == "size");
        var graph = new Builder();
        var camera = graph.Add("RenderView", "Camera");
        var axes = graph.Add("MatrixAxes", "Its directions");
        var from = graph.Add("SubtractVector3", "From the large flame", ("b", "vector3", than));
        var depth = graph.Add("DotVector3", "How far behind it");
        var side = graph.Add("Step", nearer ? "1 in front, 0 behind" : "1 behind, 0 in front", (nearer ? "a" : "b", "float", 0d));
        var both = graph.Add("ComposeVector2", "Width and height");
        var shown = graph.Add("MultiplyVector2", "Size, or 0");
        graph.Wire(camera, axes, "matrix", "matrix"); graph.Wire(from, depth, "a"); graph.Wire(axes, depth, "b", "zAxis");
        graph.Wire(depth, side, nearer ? "b" : "a", "value"); graph.Wire(side, both, "x", "value"); graph.Wire(side, both, "y", "value"); graph.Wire(both, shown, "b", "value");
        var added = graph.Graph;
        return render with
        {
            Nodes = [.. render.Nodes, .. added.Nodes],
            Connections = [.. render.Connections.Where(edge => edge != size), .. added.Connections, new(particle, from, "a", "position"), size with { TargetNodeId = shown, TargetPortId = "a" }, new(shown, output, "size")]
        };
    }

    // A disk with a hard edge, times the particle's colour.
    internal static readonly ProceduralRecipe ToonEmberMaterial = ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations = [Pixel(1, 0, 0, [1, 1, 1, 1]), Pixel(5, 0, 0, [.5f, .5f, 2]), Pixel(25, 2, 0, []), Pixel(26, 3, 0, [.1f, .2f]), Pixel(29, 1, 4, [])], OutputRegister = 5
    };
}
