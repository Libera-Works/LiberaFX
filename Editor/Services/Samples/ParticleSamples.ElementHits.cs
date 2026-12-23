using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #257, #368 ElementHits (docs/site/emit-without-new-effects.md): one effect that waits, with one Spawnable Group for each element. The looks
// come from the hit marks (ParticleSamples.HitMarks.cs).
public static partial class ParticleSamples
{
    private static GraphSnapshot ElementHits()
    {
        var root = new Builder();
        Element("Fire", hit =>
        {
            double[] yellow = [6, 2.6, .5, 1], red = [1.6, .1, .02, 1];
            HitGlow(hit, .26, 6, [1.2, .12, .03, 1]);
            HitTufts(hit, "Flames", 11, (18, 26), (.2, .32), FireMaterial(hit, "Flame material", HitFlameMaterial), [(0, .7), (.08, 2.3), (.3, 2.8)], drag: 9, rise: 0, [(0, 1.5), (.4, 1), (1, .6)]);
            HitCore(hit, .17, 1.8, [6, 5, 3.4, 1], yellow);
            HitSparks(hit, "Embers", 22, (6, 20), (.3, .8), .5, .03, yellow, red, FireMaterial(hit, "Spark material", StreakFireMaterial), gravity: .8, wander: true);
        });
        Element("Ice", hit =>
        {
            double[] white = [4, 5.4, 6, 1], cyan = [.55, 2.4, 4.2, 1], blue = [.05, .3, 1.3, 1];
            HitGlow(hit, .3, 5, [.03, .2, .7, 1]);
            HitSpikes(hit, 7, .32, 7, cyan, blue);
            HitFigure(hit, "Frost ring", .42, [(0, .8), (.06, 3), (.42, 3.7)], turn: .3, [(0, 1.3), (.3, 1), (1, .7)], cyan, blue, FireMaterial(hit, "Ring material", HitRingMaterial));
            HitSparks(hit, "Shards", 24, (7, 18), (.4, .85), .7, .05, white, blue, FireMaterial(hit, "Shard material", StreakFireMaterial), gravity: -14);
        });
        Element("Thunder", hit =>
        {
            double[] white = [6, 5.6, 4, 1], yellow = [4, 3.2, .5, 1], violet = [1.1, .3, 2.4, 1];
            HitGlow(hit, .16, 6, [.35, .12, .9, 1]);
            HitSpikes(hit, 16, .13, 8, white, yellow);
            HitFigure(hit, "Cross", .24, [(0, 1.2), (.04, 6.4), (.16, 5.2), (.24, 0)], turn: -.5, [(0, 1), (.6, 1), (1, .8)], white, violet, FireMaterial(hit, "Cross material", HitCrossMaterial));
            HitSparks(hit, "Fast streaks", 20, (22, 42), (.08, .22), .6, .22, yellow, violet, FireMaterial(hit, "Streak material", StreakFireMaterial), gravity: 0, wander: true);
        });
        root.Comment("ElementHits · one effect for every hit of every element\n" +
            "Place this effect once (with the level or the character). Send HitFire, HitIce or HitThunder with the hit's world position: the group of that element starts one more instance there, and the instance ends after 0.9 s. Many hits can play at once. " +
            "Creating an effect for each hit costs more: see Emit without new effects in the guide.\n" +
            "In each group, Instance Matrix is the place of the hit, and every particle system emits from it. The looks are those of the HitMark samples. End automatically when idle is off, because the effect waits.\n" +
            "このエフェクトは一度だけ置きます（レベルやキャラクターと一緒に）。HitFire・HitIce・HitThunder を、当たった位置（ワールド座標）付きで送ります。その属性のグループがその場所で 1 つ始まり、0.9 秒後に終わります。たくさんのヒットを同時に出せます。" +
            "ヒットごとにエフェクトを作るより軽くなります（ガイドの「新しいエフェクトを作らずに出す」）。\n" +
            "グループの中の Instance Matrix がヒットの場所で、どのパーティクルもそこから出ます。見た目は HitMark のサンプルと同じ作りです。エフェクトは待ち続けるので、「何もなければ自動で終了」はオフです。");
        return root.Graph with { AutoDestroyWhenIdle = false };

        void Element(string element, Action<Builder> look)
        {
            var hit = new Builder();
            look(hit);
            hit.Add("LifeTime", "End of the hit", ("seconds", "float", .9));
            var place = hit.Add(InstanceMatrixLowering.KindName, "Where it hit");
            foreach (var system in hit.Graph.Nodes.Where(node => CpuParticleSchema.IsContainer(node.Kind)).ToArray()) hit.Wire(place, system.Id, "emitterMatrix", "value");
            var signal = root.Add("InputSignal", "Hit" + element, ("name", "string", "Hit" + element), ("valueType", SignalValueTypeEnum, SignalValueWorldPosition));
            var group = root.AddChild("SpawnableGroup", element + " hit", hit.Graph);
            root.Wire(signal, group, "spawn", "then");
            // #262: each hit is anchored (LOD, sort, bounds) at its own position.
            var anchor = root.Add("Transform", element + " hit place");
            root.Wire(signal, anchor, "position", "value");
            root.Wire(anchor, group, InstanceMatrixLowering.PortId, "value");
        }
    }
}
