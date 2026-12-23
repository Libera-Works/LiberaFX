using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Services.Preview;

/// <summary>#395: the instructions that the GPU runs for each particle of one GPU Particle system, or for each particle or point that a
/// CPU or Direct Draw renderer draws (then Spawn and Update are null). RenderGraphs has one number per renderer.</summary>
public sealed record GpuInstructionRow(Guid NodeId, string Name, int? Spawn, int? Update, IReadOnlyList<int> RenderGraphs)
{
    public string Text() => $"GPU {Name}: " + string.Join(", ", new[]
    {
        Spawn is { } spawn ? $"Spawn {spawn}" : null, Update is { } update ? $"Update {update}" : null,
        RenderGraphs.Count > 0 ? $"Render Graph {string.Join(" + ", RenderGraphs)}" : null
    }.OfType<string>()) + " instructions per particle";
}

/// <summary>#395: counts the instructions in the GPU packets of a compiled package.</summary>
public static class GpuInstructionReport
{
    public static IReadOnlyList<GpuInstructionRow> Read(SpawnableGroupPackage package, IReadOnlyDictionary<Guid, string> names)
    {
        var rows = new List<GpuInstructionRow>();
        string Name(Guid id) => names.GetValueOrDefault(id) ?? id.ToString("D");
        foreach (var (programs, configuration) in package.Templates.Select(template => (template.GpuPrograms, template.RenderConfiguration))
            .Prepend((package.RootGpuPrograms, package.RootRenderConfiguration)))
        {
            if (programs.Length > 0)
            {
                using var json = JsonDocument.Parse(programs);
                foreach (var program in json.RootElement.GetProperty("programs").EnumerateArray())
                {
                    var delivery = program.GetProperty("delivery");
                    var kernels = Items(delivery, "registerKernels").Select(Packet).ToArray();
                    int? Kernel(KernelStage stage) => kernels.Where(kernel => kernel.Stage == stage).Select(kernel => (int?)kernel.Count).FirstOrDefault();
                    var id = program.GetProperty("nodeId").GetGuid();
                    rows.Add(new(id, Name(id), Kernel(KernelStage.Spawn), Kernel(KernelStage.Update),
                        [.. Items(delivery, "rendererBindings").Concat(Items(delivery, "topologyDraws")).SelectMany(draw => RenderGraph(draw, "renderGraph"))]));
                }
            }
            if (configuration.Length == 0) continue;
            using var draws = JsonDocument.Parse(configuration);
            foreach (var draw in Items(draws.RootElement, "cpuParticles"))
                if (RenderGraph(draw, "gpuRenderGraph") is { Count: > 0 } counts)
                {
                    var id = draw.GetProperty("nodeId").GetGuid();
                    rows.Add(new(id, Name(id), null, null, counts));
                }
        }
        return rows;
    }

    private static IEnumerable<JsonElement> Items(JsonElement owner, string name) =>
        owner.TryGetProperty(name, out var list) && list.ValueKind == JsonValueKind.Array ? list.EnumerateArray() : [];

    private static IReadOnlyList<int> RenderGraph(JsonElement draw, string name) =>
        draw.TryGetProperty(name, out var graph) && graph.ValueKind == JsonValueKind.Object ? [Packet(graph).Count] : [];

    private static (KernelStage Stage, int Count) Packet(JsonElement owner)
    {
        var packet = owner.GetProperty("base64").GetBytesFromBase64();
        return ((KernelStage)BitConverter.ToUInt32(packet, 20), GpuPacketReader.Instructions(packet).Count);
    }
}
