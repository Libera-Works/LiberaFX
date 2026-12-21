using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Samples;

// #201 Shared Point Sets (docs/design/shared-point-sets.md): ONE effect lights the candles of every chandelier in the
// world. Each chandelier actor carries a Libera Point Source that publishes its candle positions under the shared name
// SM_Chandelier/Candles; the effect's Attribute Graph reads that name with External Points (From = Shared name) and the
// Flames system spawns at every published candle (Particle ID → vertex, Wrap: each new flame takes the next candle). A candle that goes away reads Alive 0,
// so its flame shrinks to nothing while its slot waits.
public static partial class ParticleSamples
{
    public const string SharedChandelierName = "CpuSharedChandelier";
    public const string SharedChandelierSet = "Candles";
    public const string SharedChandelierPoints = "SM_Chandelier/Candles";
    public const string SharedChandelierSystem = "Flames";
    public static readonly Guid SharedChandelierId = new("20100000-0000-0000-0000-0000000c0001");
    public const double SharedChandelierRise = .4;  // m/s straight up
    public const double SharedChandelierLife = .5;  // s
    public const double SharedChandelierSize = .06; // m while the candle is published

    /// <summary>The shared names a sample reads (#201): the editor registers them in the active project when it adds the
    /// sample, so the sample compiles at once.</summary>
    public static IReadOnlyList<SharedPointName> SharedNames(string name) =>
        name == SharedChandelierName ? [new SharedPointName(SharedChandelierId, SharedChandelierPoints, [])]
        : name == SharedChainsName ? [new SharedPointName(SharedChainsId, SharedChainsPoints, [new SharedPointAttribute(PointSetConstraintCompilation.InvMassColumn)])] // #193
        : [];

    /// <summary>Every shared name the samples read, for tools and tests that compile all samples.</summary>
    public static IReadOnlyList<SharedPointName> AllSharedNames => Names.SelectMany(SharedNames).ToArray();

    private static GraphSnapshot SharedChandelier()
    {
        var root = new Builder();
        root.Comment("CpuSharedChandelier · Shared Point Set → External Points (From = Shared name) → Flames\n" +
            "Every chandelier in the level carries a Libera Point Source that publishes its candle positions under the shared name SM_Chandelier/Candles. The Attribute Graph reads that name with External Points set to From = Shared name, so the Point Set Candles holds the candles of every chandelier, relative to this effect. Flames spawns at candle Particle ID (Wrap: each new flame takes the next candle), rises and fades; Read Point Attribute Alive scales its size, so a removed candle's flame shrinks to nothing. One effect lights them all; add or remove chandeliers while it plays. The project registers SM_Chandelier/Candles (libera_shared_point_names; adding the sample through MCP registers it).\n" +
            "レベルの各シャンデリアには Libera Point Source が付いていて、ロウソクの位置を共有の名前 SM_Chandelier/Candles で公開します。Attribute Graph は External Points（From = Shared name）でその名前を読むので、Point Set「Candles」にはすべてのシャンデリアのロウソクが、このエフェクトからの位置で入ります。Flames はロウソク Particle ID（Wrap：新しい炎ごとに次のロウソク）の位置に生まれて上り、消えていきます。Read Point Attribute の Alive がサイズに掛かるので、外されたロウソクの炎は小さくなって消えます。1 つのエフェクトで全部を灯し、再生中にシャンデリアを足したり消したりできます。プロジェクトに SM_Chandelier/Candles を登録してください（libera_shared_point_names。MCP でサンプルを追加すると登録されます）。");
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, output, "signal", "then");
        var index = spawn.Add("CpuParticleId", "Particle ID");
        var sample = spawn.Add("PointSetSample", "Its candle", ("pointSet", "string", SharedChandelierSet), ("domain", "string", "vertex"),
            ("indexMode", "string", "wrap"));
        spawn.Wire(index, sample, "index", "value");
        var read = spawn.Add("PointSetRead", "Candle position");
        spawn.Wire(sample, read, "location", "location");
        spawn.Wire(read, output, "position", "Position");
        var alive = spawn.Add("PointSetReadAttribute", "Alive", ("attribute", "string", "Alive"), ("type", "string", "Float"));
        spawn.Wire(sample, alive, "location", "location");
        var scaled = spawn.Add("Multiply", "× flame size", ("b", "float", SharedChandelierSize));
        spawn.Wire(alive, scaled, "a", "value");
        var size = spawn.Add("ScalarToVector2", "Size");
        spawn.Wire(scaled, size, "a");
        spawn.Wire(size, output, "size");
        spawn.Wire(spawn.Add("FloatX3", "Rise", ("value", "vector3", new[] { 0, SharedChandelierRise, 0 })), output, "velocity");
        spawn.Wire(spawn.Add("Float", "Life", ("value", "float", SharedChandelierLife)), output, "life");
        spawn.Wire(spawn.Add("Color", "Flame", ("value", "color", new[] { 1.6, .75, .25, 1 })), output, "color");

        var update = new Builder();
        var tick = update.Add("CpuParticleStageEvent", "Update");
        var input = update.Add("CpuParticleAttributesInput", "Particle attributes");
        var motion = update.Add("CpuParticleIntegrateMotion", "Velocity", ("acceleration", "vector3", new double[] { 0, 0, 0 }));
        update.Wire(input, motion, "position", "position");
        update.Wire(input, motion, "velocity", "velocity");
        update.Wire(input, motion, "delta", "stepDelta");
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(tick, updated, "signal", "then");
        update.Wire(motion, updated, "position", "position");
        update.Wire(motion, updated, "velocity", "velocity");
        AddSystem(root, SharedChandelierSystem, spawn, update, Emission(240, null, 0));

        var attributes = new Builder();
        var points = attributes.Add(PointSetTable.ExternalPointsKind, "Every chandelier's candles", ("source", "string", "shared"),
            ("shared", "string", SharedChandelierId.ToString("D")), ("sharedName", "string", SharedChandelierPoints));
        var set = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", SharedChandelierSet));
        attributes.Wire(points, set, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        return root.Graph;
    }
}
