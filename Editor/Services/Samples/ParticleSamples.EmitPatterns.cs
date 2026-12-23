using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Samples;

// #257 (docs/site/emit-without-new-effects.md): effects the game places once (when the level or the actor is made)
// and then only signals or feeds points to, instead of creating an effect for every shot.
// - ElementHits: one effect for every element's hit. The game fires HitFire / HitIce / HitThunder with the hit's world
//   position; each firing spawns a short-lived instance of that element's group at its own position. The root has
//   End automatically when idle off, so it waits for the next hit with nothing alive.
// - BulletHell: the game owns the bullets (it moves them and tests collisions) and sends their positions every frame
//   to the External Points slot Bullets; one CPU system draws a glow at each point (particle n follows bullet n).
public static partial class ParticleSamples
{
    public const string ElementHitsName = "ElementHits";
    public const string BulletHellName = "BulletHell";
    public const string BulletHellSlot = "Bullets";
    public const int BulletHellCapacity = 2048;
    public static readonly string[] ElementHitSignals = ["HitFire", "HitIce", "HitThunder"];
    private const string SignalValueTypeEnum = "enum:1e309707-1fa0-4d38-aed9-42d000000002";
    private const int SignalValueWorldPosition = 7;

    private static GraphSnapshot BulletHell()
    {
        var root = new Builder();
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        spawn.Wire(spawn.Add("Float", "Life (until stopped)", ("value", "float", 1e6)), output, "life");
        spawn.Wire(spawn.Add("Color", "Bullet glow", ("value", "color", new[] { 2.4, .35, 1.6, 1 })), output, "color");

        // Update: particle n (IDs start at 1) sits on bullet n − 1; a particle past the bullet count shrinks to nothing.
        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updated, "signal", "then");
        var id = update.Add("CpuParticleId", "Particle ID");
        var bullet = update.Add("Subtract", "Bullet index (ID − 1)", ("b", "float", 1d));
        update.Wire(id, bullet, "a", "value");
        var sample = update.Add("PointSetSample", "Its bullet", ("pointSet", "string", BulletHellSlot), ("domain", "string", "vertex"),
            ("indexMode", "string", "clamp"));
        update.Wire(bullet, sample, "index");
        var read = update.Add("PointSetRead", "Bullet position");
        update.Wire(sample, read, "location", "location");
        update.Wire(read, updated, "position", "Position");
        var count = update.Add("PointSetCount", "Bullets this frame", ("pointSet", "string", BulletHellSlot));
        // Bullets − index is 1 or more for a particle with a bullet and 0 or less past the count: Step at .5 gives 1 or 0.
        var left = update.Add("Subtract", "Bullets − index");
        update.Wire(count, left, "a", "value");
        update.Wire(bullet, left, "b");
        var live = update.Add("Step", "Has a bullet", ("b", "float", .5));
        update.Wire(left, live, "a");
        var scaled = update.Add("Multiply", "× bullet size", ("b", "float", .18));
        update.Wire(live, scaled, "a", "value");
        var size = update.Add("ScalarToVector2", "Size");
        update.Wire(scaled, size, "a");
        update.Wire(size, updated, "size");
        AddSystem(root, "Bullets", spawn, update, ParticleEmission.Create(Guid.NewGuid(), 0, BulletHellCapacity).ChildGraph!);
        var system = root.Graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id;
        root.SetParameter(system, "capacity", "int", BulletHellCapacity);

        var attributes = new Builder();
        var points = attributes.Add(PointSetTable.ExternalPointsKind, "Bullets from the game", ("source", "string", "slot"),
            ("slot", "string", BulletHellSlot));
        var set = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", BulletHellSlot));
        attributes.Wire(points, set, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        root.Comment("BulletHell · the game owns the bullets, the effect only draws them\n" +
            "Place this effect once. Every frame the game sends the positions of all its bullets to the External Points slot Bullets (the point-set update API); particle n follows bullet n and a particle past the bullet count shrinks to nothing, so up to 2048 bullets cost one effect and one draw. The game keeps moving the bullets and testing collisions itself. For effect-owned shots (no game logic per bullet), fire a valued signal per volley instead; see Emit without new effects.\n" +
            "このエフェクトは一度だけ置きます。ゲームは毎フレーム、全部の弾の位置を External Points のスロット Bullets に送ります（点の更新 API）。粒 n は弾 n に付いて動き、弾の数より後ろの粒は小さくなって消えるので、2048 発まで 1 エフェクト・1 描画です。弾を動かすのと当たり判定はゲームが行います。弾ごとのゲームの処理がない演出用の弾は、一斉射撃ごとに値付きの Signal を送ります（「発射のたびにエフェクトを作らない」を参照）。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }
}
