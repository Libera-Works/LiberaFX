using System.Text.Json.Nodes;

namespace LiberaFx.Conversion;

/// <summary>#562: a GPU particle becomes the Particle card that every particle has, with Runs on = GPU; its Spawn and Update kernels become graphs.</summary>
public sealed class GpuKernelsToNodesStep : IConversionStep
{
    internal const string StepId = "gpu-kernels-to-nodes";

    public string Id => StepId;

    public string Title => "A GPU particle is a Particle card with Runs on = GPU, and its kernels are its Spawn and Update graphs.";

    public bool IsOldForm(JsonObject node) => (string?)node["Kind"] == "GpuParticle" && Program(node)?["kernels"] is JsonArray { Count: > 0 };

    public void Convert(GraphLevel level, JsonObject node)
    {
        var program = Program(node)!;
        var kernels = program["kernels"]!.AsArray().ToDictionary(kernel => (string)kernel!["id"]!, kernel => kernel!.AsObject(), StringComparer.Ordinal);
        if (kernels.Count != 2 || !kernels.ContainsKey("spawn") || !kernels.ContainsKey("update")) throw new CouldNotConvertException("it has other kernels than Spawn and Update");
        if (node["ChildGraph"] is not JsonObject inside) node["ChildGraph"] = inside = new() { ["Nodes"] = new JsonArray(), ["Connections"] = new JsonArray() };
        var nodes = inside["Nodes"]!.AsArray();
        var owner = Guid.Parse((string)node["Id"]!);
        JsonObject? Group(Guid id) => nodes.FirstOrDefault(item => Guid.TryParse((string?)item!["Id"], out var one) && one == id)?.AsObject();
        var noLifetime = kernels["spawn"]["writes"]!.AsArray().All(write => (string?)write!["attribute"] != "Lifetime");
        var moved = new HashSet<string>(StringComparer.Ordinal);
        var stages = new List<JsonObject>();
        var turned = (bool?)program["transformEmitterShape"] == true || level.Connections.Any(wire =>
            Guid.TryParse((string?)wire!["TargetNodeId"], out var target) && target == owner && (string?)wire["TargetPortId"] == "emitterMatrix");
        var jumps = new Dictionary<string, HashSet<string>>(StringComparer.Ordinal);
        JsonObject[] attributes = [];
        foreach (var (id, kind, name, y) in new[] { ("spawn", "CpuParticleSpawn", "Spawn", 276), ("update", "CpuParticleUpdate", "Update", 414) })
        {
            var stage = new StageGraph(owner, id, kernels[id], program, Group, jumps[id] = new(StringComparer.Ordinal), turned);
            stages.Add(new JsonObject
            {
                ["Id"] = level.NewId(owner, id).ToString("D"), ["Kind"] = kind, ["Name"] = name, ["X"] = 0, ["Y"] = y, ["PortType"] = "Signal", ["PortCategory"] = "Signal", ["Curve"] = null,
                ["ChildGraph"] = stage.Build(), ["Parameters"] = new JsonArray(), ["GroupAsset"] = null, ["IsPolymorphic"] = false, ["GroupOverrides"] = null, ["SignalKeys"] = null, ["KindDomain"] = "Cpu"
            });
            moved.UnionWith(stage.MovedGroups);
            attributes = stage.Attributes;
        }
        foreach (var gone in nodes.Where(item => moved.Contains((string)item!["Id"]!)).ToArray()) nodes.Remove(gone);
        foreach (var stage in stages) nodes.Add(stage);
        ParticleCard.Convert(node, State(node)!, program, attributes);
        OwnerJump.Wire(level, node, jumps);
        // The default went from 1 to 2 seconds while every file said version 1, and no file says which build saved it last.
        if (noLifetime) level.Report(node, ConversionNoteKind.PleaseCheck, "Its Spawn gives no Lifetime, so its particles live 2 seconds. In older builds it was 1 second: write 1 as the Life in Spawn if they live too long now.");
        level.Report(node, ConversionNoteKind.Changed, "It is a Particle card with Runs on = GPU, and its Spawn and Update kernels are graphs.");
    }

    private static JsonObject? Program(JsonObject node) => State(node)?["program"] as JsonObject;

    private static JsonObject? State(JsonObject node) =>
        node["Parameters"] is JsonArray parameters ? parameters.FirstOrDefault(item => (string?)item!["Id"] == "gpuState")?["Value"] as JsonObject : null;
}
