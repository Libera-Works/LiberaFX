using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #348 HitShield: a dome of hexagons that stay equal up to its top. A Signal with the place of a hit starts one wave there, tile by tile; many
// waves run at once, each with its own place. No texture and no particles: one draw for the shield and one for each wave.
public static partial class ParticleSamples
{
    public const string HitShieldName = "HitShield", HitShieldSignal = "ShieldHit";
    private const int ShieldTiles = 30; // around the middle: 362 on the whole ball
    private const double ShieldWaveSeconds = .9, ShieldWaveSpeed = .75; // half turns around the ball in a second
    private const double ShieldTurn = -.085; // of the pattern, in turns

    private static GraphSnapshot HitShield()
    {
        var root = new Builder();
        var shield = Dome(root, "Shield");
        root.Wire(root.AddProcedural("ProceduralMaterial", "Shield material", ShieldMaterial), shield.Draw, shield.Material, "value");

        var hit = new Builder();
        var place = hit.Add("SpawnInputVector3", "Hit position (captured)");
        // As seen from the shield, which may be moved, turned and scaled; then as the UV of a ball: once around, and from below to above.
        var back = hit.Add("MatrixInverse", "Into the shield");
        hit.Wire(hit.Add("OwnerMatrix", "Shield's place"), back, "matrix", "value");
        var inside = hit.Add("TransformPoint", "Hit on the shield");
        hit.Wire(back, inside, "matrix", "value"); hit.Wire(place, inside, "point");
        var parts = hit.Add("BreakVector3", "X, Y, Z");
        hit.Wire(inside, parts, "a", "value");
        var around = hit.Add("ATan2", "Angle around");
        hit.Wire(parts, around, "a", "z"); hit.Wire(parts, around, "b", "x");
        var u = hit.Add("Mad", "Hit U", ("b", "float", Math.Round(.5 / Math.PI, 6)), ("c", "float", ShieldTurn));
        hit.Wire(around, u, "a", "value");
        var flat = hit.Add("ComposeVector2", "X, Z");
        hit.Wire(parts, flat, "x", "x"); hit.Wire(parts, flat, "y", "z");
        var outward = hit.Add("LengthVector2", "Away from the axis");
        hit.Wire(flat, outward, "a", "value");
        var above = hit.Add("ATan2", "Angle above the ground");
        hit.Wire(parts, above, "a", "y"); hit.Wire(outward, above, "b", "value");
        var v = hit.Add("Mad", "Hit V", ("b", "float", Math.Round(1 / Math.PI, 6)), ("c", "float", .5));
        hit.Wire(above, v, "a", "value");
        // The wave has gone this far; the pin takes it away from each tile's distance.
        var gone = hit.Add("Multiply", "How far the wave is", ("b", "float", -ShieldWaveSpeed));
        hit.Wire(hit.Add("InstanceAge", "Seconds since the hit"), gone, "a", "value");
        var wave = Dome(hit, "Wave");
        var recipe = ShieldWaveMaterial(out var center, out var front);
        var material = hit.AddProcedural("ProceduralMaterial", "Wave material", recipe);
        hit.Wire(u, material, ProceduralResourceSchema.ScalarPort(ProceduralPixelGraph.StageId(material, center), 0), "value");
        hit.Wire(v, material, ProceduralResourceSchema.ScalarPort(ProceduralPixelGraph.StageId(material, center), 1), "value");
        hit.Wire(gone, material, ProceduralResourceSchema.ScalarPort(ProceduralPixelGraph.StageId(material, front), 2));
        hit.Wire(material, wave.Draw, wave.Material, "value");
        hit.Add("LifeTime", "Wave ends", ("seconds", "float", ShieldWaveSeconds));

        var signal = root.Add("InputSignal", HitShieldSignal, ("name", "string", HitShieldSignal), ("valueType", SignalValueTypeEnum, SignalValueWorldPosition));
        var group = root.AddChild("SpawnableGroup", "Hit", hit.Graph);
        root.Wire(signal, group, "spawn", "then");
        root.Wire(signal, group, SpawnableGroupSchema.PortId(place), "value");
        root.Comment("HitShield · a dome of hexagons; a wave runs from where it is hit (#348)\n" +
            "Send the Signal ShieldHit with the hit's world position. The Hit group turns it into a place on the dome and draws one wave; each further hit has its own.\n" +
            "The Tiles node is set to \"Hexagons on a sphere\", so no tile shrinks at the top; Transform UV before it makes the dome the upper half of a ball. In the Wave material, Polar UV (Sphere) measures from the hit to the Center of each tile, not to the pixel. That is why whole tiles light up.\n" +
            "The shield itself is seen only from outside: turn on Double sided in the Shield material for a camera inside it. It is 4 m wide. Scale the owner for another size. Tiles in a row and the U offset of Transform UV must be the same in both materials; the offset is also in Hit U, and turns the tiles so that none with five sides is in front.\n" +
            "Signal の ShieldHit を、当たった位置（ワールド座標）付きで送ってください。Hit グループがドーム上の場所に直し、波を 1 つ描きます。続けて当たると、それぞれに波が出ます。\n" +
            "Tiles ノードは「球に貼る六角形」なので、てっぺんでもタイルが縮みません。前の Transform UV で、ドームを球の上半分にしています。Wave material では、極座標 UV（球）が、当たった場所からピクセルではなく各タイルの中心までを測ります。だからタイルが丸ごと光ります。\n" +
            "シールドは外側からだけ見えます。カメラが中に入るときは、Shield material の「両面」をオンにします。大きさは直径 4 m です。変えるときは、付ける相手を拡大・縮小します。「1 段のタイル数」と UV 変換の U のオフセットは、2 つのマテリアルで同じ数にしてください。このオフセットは Hit U にも入っていて、五角形のタイルが正面に来ないように回しています。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    // The upper half of a ball of 2 m, drawn once.
    private static (Guid Draw, string Material) Dome(Builder graph, string name)
    {
        var model = graph.AddProcedural("ProceduralModel", name + " dome", new ProceduralRecipe { Shape = 12, Size = [4, 2, 4], SegmentsU = 48, SegmentsV = 12, PivotMode = 3, Capped = false });
        var draw = graph.AddChild(DirectDrawSchema.KindName, name + " draw", DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
        graph.Wire(model, draw, modelPin, "value");
        return (draw, materialPin);
    }

    // The dome's V is 0 at the ground and 1 at the top; a ball has 0.5 at its middle and 1 at the top. Turned a little: a ball always has
    // twelve tiles with five sides, and so none of them looks at a camera in front.
    private static ProceduralPixelOperation UpperHalf => Called("Upper half of a ball", Pixel(3, 0, 0, [1, .5f, (float)ShieldTurn, .5f, 0, .5f, 0]));
    private static ProceduralPixelOperation ShieldHexagons(float line, float soft) => Called("Hexagons",
        Pixel(ProceduralResourceSchema.TilesKind, 1, 0, [ShieldTiles, 8, .5f, 0, line, soft])) with { Mode = TileCard.Sphere };

    // Thin lines, tiles of uneven strength, and more light near the ground. Only the side towards the camera is drawn: the far wall would lie
    // over it, and cost as much again.
    private static readonly ProceduralRecipe ShieldMaterial = HitRecipe("additive",
        UpperHalf, ShieldHexagons(.05f, .3f), Pixel(4, 0, 0, [0, 1, 0]), HitRamp("Brighter below", 3, 1, .3f, 0, .7f),
        HitRamp("Uneven tiles", PixelSource.Of(2, TileCard.CellValue), 0, .22f, .35f, 1), HitRamp("Lines", 2, 0, .75f, 0, 1),
        Pixel(17, 5, 6, []), Called("Strength", Pixel(18, 7, 4, [])), Called("Colour", Pixel(27, 8, 0, [0, 0, 0, 0, .12f, .55f, 1.5f, 1, 0, 1]))) with { DoubleSided = false };

    // Each tile asks how far its middle is from the hit. A short front, a longer tail behind it, and weaker with the way.
    private static ProceduralRecipe ShieldWaveMaterial(out Guid center, out Guid front)
    {
        var from = Called("Distance from the hit", Pixel(ProceduralResourceSchema.PolarUvKind, PixelSource.Of(2, TileCard.Center), 0, [.5f, .75f, 1, 0])) with { Mode = 1, Exposed = 3 };
        var behind = Called("Before or behind the wave", Pixel(4, 3, 0, [0, 1, 0])) with { Exposed = 4 };
        (center, front) = (from.Id, behind.Id);
        return HitRecipe("additive",
            UpperHalf, ShieldHexagons(.06f, .5f), from, behind,
            HitRamp("Tail", 4, 0, 1, -.2f, 0), HitRamp("Front", 4, 1, 0, 0, .05f), Pixel(18, 5, 6, []),
            HitRamp("Weaker with the way", PixelSource.Of(3, 2), 1, 0, .05f, .9f), Pixel(18, 7, 8, []),
            HitRamp("Lines brighter than tiles", 2, .3f, 1, 0, 1), Called("Strength", Pixel(18, 9, 10, [])),
            Called("Colour", Pixel(27, 11, 0, [0, 0, 0, 0, .5f, 1.6f, 3.2f, 1, 0, 1])));
    }
}
