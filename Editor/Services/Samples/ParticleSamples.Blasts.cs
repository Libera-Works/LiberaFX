using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// #556 (docs/design/post-process.md §10.2): the Radial Blur Renderer. Blasts of two sizes go off all over a field, and each blurs only what is around it.
public static partial class ParticleSamples
{
    public const string BlastFieldName = "BlastField";

    private static GraphSnapshot BlastField()
    {
        var root = new Builder();
        var texture = root.Add("ProceduralTexture", "Blast glow texture");
        var material = root.Add("ProceduralMaterial", "Blast glow material", ("blend", "string", "additive"));
        root.Wire(texture, material, "texture0", "value");
        Blasts(root, material, "Big blasts", rate: 1.4, life: .9, size: 3.2, color: [4, 1.7, .5, 1], reach: 7, length: .35, inner: .12);
        Blasts(root, material, "Small blasts", rate: 10, life: .45, size: .9, color: [2.6, 1.9, 1, 1], reach: 1.8, length: .25, inner: 0);
        root.System(false, 0, 90, .8, [2.5, 1.2, .4, 1], name: "Sparks", size: .05);
        root.Comment("BlastField · CPU Radial Blur Renderer\n" +
            "Big and small blasts go off all over a field of 10 × 6 m. Beside its Sprite Renderer each has a Radial Blur Renderer: every particle is a place " +
            "that the blur goes out from, so a small blast beside a big one keeps its own reach, length and strength. The Render Graph makes the strength fall with " +
            "the square of the time that is left. What stands in front of a blast stays sharp. The level needs a LIBERA Post Process Controller.\n" +
            "10 × 6 m の広さのあちこちで、大小の爆発が起こります。どちらにも Sprite Renderer と並べて Radial Blur Renderer を置いてあります。粒の 1 つ 1 つがぼかしの中心になるので、" +
            "大きい爆発のとなりの小さい爆発も、自分の届く距離、長さ、強さを保ちます。強さは、Render Graph で残り時間の 2 乗に合わせて弱めています。爆発より手前にある物はぼけません。" +
            "レベルには LIBERA の Post Process Controller が必要です。");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }

    private static void Blasts(Builder root, Guid glow, string name, double rate, double life, double size, double[] color, double reach, double length, double inner)
    {
        var spawn = new Builder();
        var entry = spawn.Add("CpuParticleStageEvent", "Spawn");
        var born = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(entry, born, "signal", "then");
        spawn.Wire(spawn.Emit("Anywhere in the field", name + " field", "Box", [5, .5, 3], [0, 1, 0], follow: true), born, "position", "position");
        spawn.Wire(spawn.Add("Float", "Life", ("value", "float", life)), born, "life");
        spawn.Wire(spawn.Add("FloatX2", "Size", ("value", "vector2", new[] { size, size })), born, "size");
        spawn.Wire(spawn.Add("Color", "Colour", ("value", "color", color)), born, "color");
        var update = new Builder();
        update.Wire(update.Add("CpuParticleStageEvent", "Update"), update.Add("CpuParticleAttributesOutput", "Update output"), "signal", "then");

        var particle = new Builder();
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var sprite = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw");
        var pin = particle.Add("CpuParticleInputMaterial", "Material");
        particle.Wire(pin, particle.AddChild("CpuParticleSpriteDraw", "Flash", TaperAlongRibbon(RenderGraphSchema.CreateDefault(sprite.Kind))), "material", "value");
        var blur = GraphNodeDefinition.All.Single(item => item.TypeName == RadialBlurRenderer.TypeName);
        particle.AddChild(RadialBlurRenderer.TypeName, "Radial blur", BlastBlur(RenderGraphSchema.CreateDefault(blur.Kind), reach, length, inner));
        var system = root.AddChild("CpuParticle", name, particle.Graph, ("capacity", "int", 16), ("burst", "int", 0), ("rate", "float", rate));
        root.Wire(glow, system, CpuParticleSchema.PortId(pin), "value");
    }

    // Strength (1 − Normalized Age)², and the size of this kind of blast.
    private static GraphSnapshot BlastBlur(GraphSnapshot render, double reach, double length, double inner)
    {
        var particle = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
        var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var nodes = new Builder();
        var left = nodes.Add("Lerp", "1 − Normalized Age", ("a", "float", 1d), ("b", "float", 0d));
        var strength = nodes.Add("Multiply", "Squared");
        nodes.Wire(left, strength, "a", "value");
        nodes.Wire(left, strength, "b", "value");
        var values = new[] { ("reach", "Reach (m)", reach), ("length", "Length", length), ("innerRadius", "Sharp middle", inner) }
            .Select(item => (Port: item.Item1, Node: nodes.Add("Float", item.Item2, ("value", "float", item.Item3)))).ToArray();
        return render with
        {
            Nodes = [.. render.Nodes, .. nodes.Graph.Nodes.Select((node, index) => node with { X = 420 + index % 2 * 200, Y = 340 + index / 2 * 160 })],
            Connections = [.. render.Connections, .. nodes.Graph.Connections, new(particle.Id, left, "c", "normalizedAge"), new(strength, output.Id, "strength"),
                .. values.Select(item => new GraphConnectionSnapshot(item.Node, output.Id, item.Port))]
        };
    }
}
