using System.Text.Json;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.Preview;

/// <summary>#225: a GPU Particle system with named attributes that nothing writes. Every reader of them gets 0.</summary>
public sealed record GpuUnwrittenRow(Guid SystemId, string Name, IReadOnlyList<string> Attributes);

/// <summary>#225 (docs/design/particle-layout.md): what the compiled package left out of its GPU particles.</summary>
public static class GpuUnwrittenReport
{
    public static IReadOnlyList<GpuUnwrittenRow> Read(SpawnableGroupPackage package, IReadOnlyDictionary<Guid, string> names)
    {
        var rows = new List<GpuUnwrittenRow>();
        foreach (var bytes in package.Templates.Select(template => template.GpuPrograms).Prepend(package.RootGpuPrograms))
        {
            if (bytes.Length == 0) continue;
            using var json = JsonDocument.Parse(bytes);
            foreach (var program in json.RootElement.GetProperty("programs").EnumerateArray())
            {
                if (!program.GetProperty("delivery").GetProperty("metadata").TryGetProperty("unwrittenAttributes", out var unwritten)) continue;
                var id = program.GetProperty("nodeId").GetGuid();
                rows.Add(new(id, names.GetValueOrDefault(id) ?? id.ToString("D"), unwritten.EnumerateArray().Select(item => item.GetString()!).ToArray()));
            }
        }
        return rows;
    }
}
