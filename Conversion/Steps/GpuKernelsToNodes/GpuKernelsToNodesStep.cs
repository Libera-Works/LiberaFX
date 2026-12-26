using System.Text.Json.Nodes;

namespace LiberaFx.Conversion;

/// <summary>#562: the Spawn and Update kernels of a GPU particle become its Spawn and Update graphs, as a CPU particle has them.</summary>
public sealed class GpuKernelsToNodesStep : IConversionStep
{
    internal const string StepId = "gpu-kernels-to-nodes";

    public string Id => StepId;

    public string Title => "The kernels of a GPU particle are now a Spawn and an Update graph.";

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
        foreach (var (id, kind, name, y) in new[] { ("spawn", "CpuParticleSpawn", "Spawn", 276), ("update", "CpuParticleUpdate", "Update", 414) })
        {
            var stage = new StageGraph(owner, id, kernels[id], program, Group);
            stages.Add(new JsonObject
            {
                ["Id"] = level.NewId(owner, id).ToString("D"), ["Kind"] = kind, ["Name"] = name, ["X"] = 0, ["Y"] = y, ["PortType"] = "Signal", ["PortCategory"] = "Signal", ["Curve"] = null,
                ["ChildGraph"] = stage.Build(), ["Parameters"] = new JsonArray(), ["GroupAsset"] = null, ["IsPolymorphic"] = false, ["GroupOverrides"] = null, ["SignalKeys"] = null, ["KindDomain"] = "Cpu"
            });
            moved.UnionWith(stage.MovedGroups);
        }
        foreach (var gone in nodes.Where(item => moved.Contains((string)item!["Id"]!)).ToArray()) nodes.Remove(gone);
        foreach (var stage in stages) nodes.Add(stage);
        program["kernels"] = new JsonArray();
        program.Remove("transformEmitterShape");
        foreach (var step in program["flow"]!.AsArray()) step!.AsObject().Remove("spawnShape");
        // The default went from 1 to 2 seconds while every file said version 1, and no file says which build saved it last.
        if (noLifetime) level.Report(node, ConversionNoteKind.PleaseCheck, "Its Spawn gives no Lifetime, so its particles live 2 seconds. In older builds it was 1 second: write 1 as the Life in Spawn if they live too long now.");
        level.Report(node, ConversionNoteKind.Changed, "Its Spawn and Update kernels are graphs now.");
    }

    private static JsonObject? Program(JsonObject node) =>
        node["Parameters"] is JsonArray parameters ? parameters.FirstOrDefault(item => (string?)item!["Id"] == "gpuState")?["Value"]?["program"] as JsonObject : null;
}
