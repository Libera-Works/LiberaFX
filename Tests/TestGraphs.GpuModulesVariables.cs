using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;


internal static partial class TestGraphs
{
    // #359 in the engine tests' effect: a variable starts at Before and is set to After when the particle, or the effect, is
    // half a second old. The three graphs that can have variables each have one: the blue of a CPU and of a GPU particle is what
    // their Update reads, and the red of the particle below is what the Effect Graph reads.
    public const string VariableEffectName = "Variable of the effect";
    public const double VariableBefore = .75, VariableAfter = .25, VariableSetAt = .5;

    /// <summary>The three cards and what fires the Set. Returns the Read; its output is "value".</summary>
    private static Guid VariableSetOnce(GraphBuilder graph, string clock)
    {
        graph.Add("Variable", "Variable", ("name", "string", "kept"), ("initial", "float", VariableBefore));
        var late = graph.Add("Compare", "Half a second old?", ("operation", "enum:" + GraphLogicalSchema.CompareOperatorTypeId.ToString("D"), 4));
        graph.Wire(graph.Add(clock, "Age"), late, "a", "value");
        graph.Wire(graph.Add("Float", "Set at", ("value", "float", VariableSetAt)), late, "b");
        var set = graph.Add("SetVariable", "Set Variable", ("name", "string", "kept"), ("value", "float", VariableAfter));
        graph.Wire(late, set, "signal", "event");
        return graph.Add("ReadVariable", "Read Variable", ("name", "string", "kept"));
    }

    /// <summary>The colour with the variable of the CPU particle's Update as its blue.</summary>
    private static Guid WithVariableBlue(GraphBuilder update, Guid colour, string output)
    {
        var (rgba, lanes) = (update.Add("ColorToVector4", "Colour as numbers"), update.Add("BreakVector4", "Colour lanes"));
        update.Wire(colour, rgba, "a", output);
        update.Wire(rgba, lanes, "a");
        var (vector, result) = (update.Add("ComposeVector4", "With the variable"), update.Add("Vector4ToColor", "Colour"));
        update.Wire(lanes, vector, "r", "x");
        update.Wire(lanes, vector, "g", "y");
        update.Wire(VariableSetOnce(update, "CpuParticleAge"), vector, "b", "value");
        update.Wire(lanes, vector, "a", "w");
        update.Wire(vector, result, "a", "value");
        return result;
    }

    /// <summary>The same in the GPU particle's Update kernel, where the Set has a condition.</summary>
    private static string WithVariableBlue(KernelCards update, string colour)
    {
        string Card(GpuOp op, GpuType type, string id, string? name = null, List<double>? value = null, params string[] inputs) =>
            update.Node(new() { Id = id, Op = op, Type = type, Attribute = name, Value = value ?? [], Inputs = [.. inputs] });
        Card(GpuOp.Variable, GpuType.Float, "kept", "kept", [VariableBefore]);
        var late = Card(GpuOp.LessThan, GpuType.Bool, "late", null, null, Card(GpuOp.Constant, GpuType.Float, "setAt", null, [VariableSetAt]), update.Attribute("Age", GpuType.Float));
        Card(GpuOp.SetVariable, GpuType.Float, "setKept", "kept", null, late, Card(GpuOp.Constant, GpuType.Float, "after", null, [VariableAfter]));
        var zero = Card(GpuOp.Constant, GpuType.Float, "none", null, [0]);
        var blue = Card(GpuOp.Compose, GpuType.Float4, "blue", null, null, zero, zero, Card(GpuOp.ReadVariable, GpuType.Float, "readKept", "kept"), zero);
        var rest = Card(GpuOp.Mul, GpuType.Float4, "withoutBlue", null, null, colour, Card(GpuOp.Constant, GpuType.Float4, "mask", null, [1, 1, 0, 1]));
        return Card(GpuOp.Add, GpuType.Float4, "withBlue", null, null, rest, blue);
    }

    /// <summary>One resting particle; its red is a Float input that the Effect Graph's variable is wired to.</summary>
    private static void AddVariableOfEffect(GraphBuilder root)
    {
        var spawn = new GraphBuilder();
        var output = spawn.Add("CpuParticleAttributesOutput", "Spawn output");
        spawn.Wire(spawn.Add("CpuParticleStageEvent", "Spawn"), output, "signal", "then");
        spawn.Wire(spawn.Add("Float", "Life", ("value", "float", 10d)), output, "life");

        var update = new GraphBuilder();
        var updated = update.Add("CpuParticleAttributesOutput", "Update output");
        update.Wire(update.Add("CpuParticleStageEvent", "Update"), updated, "signal", "then");
        var given = update.Add("CpuParticleInputFloat", "Variable");
        var (vector, colour) = (update.Add("ComposeVector4", "Red", ("a", "float", 1d)), update.Add("Vector4ToColor", "Colour"));
        update.Wire(given, vector, "r");
        update.Wire(vector, colour, "a", "value");
        update.Wire(colour, updated, "color");

        var particle = new GraphBuilder();
        particle.AddChild("ParticleEmission", "Emission", ParticleEmission.Create(Guid.NewGuid(), 0, 1).ChildGraph!);
        particle.AddChild("CpuParticleSpawn", "Spawn", spawn.Graph);
        particle.AddChild("CpuParticleUpdate", "Update", update.Graph);
        var material = particle.Add("CpuParticleInputMaterial", "Material");
        var draw = particle.AddChild("CpuParticleSpriteDraw", "CPU Sprite Renderer",
            RenderGraphSchema.CreateDefault(GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleSpriteDraw").Kind));
        particle.Wire(material, draw, "material", "value");
        var node = root.AddChild("CpuParticle", VariableEffectName, particle.Graph, ("capacity", "int", 1));
        var (texture, procedural) = (root.Add("ProceduralTexture", "Variable texture"), root.Add("ProceduralMaterial", "Variable material"));
        root.Wire(texture, procedural, "texture0", "value");
        root.Wire(procedural, node, CpuParticleSchema.PortId(material), "value");
        root.Wire(VariableSetOnce(root, "EffectAge"), node, CpuParticleSchema.PortId(given), "value");
    }
}
