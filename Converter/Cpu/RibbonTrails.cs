using System.Text.Json;

namespace LiberaFx.Converter.Cpu;

/// <summary>#654 (docs/design/shared-trail.md): how long a scope has to be drawn after its last particle, so that its Trails shrink to nothing
/// instead of being cut.</summary>
internal static class RibbonTrails
{
    /// <summary>The longest Trail of the scope's own CPU particles in seconds; 0 without one. Not a Ribbon Point History: its point is there as long as
    /// the effect, so it would not become shorter. Not a Trail of what a Field collected: those particles belong to other effects, which go on.</summary>
    public static double Longest(byte[] renderConfiguration)
    {
        if (renderConfiguration.Length == 0) return 0;
        using var document = JsonDocument.Parse(renderConfiguration);
        if (!document.RootElement.TryGetProperty("cpuParticles", out var draws) || draws.ValueKind != JsonValueKind.Array) return 0;
        var longest = 0d;
        foreach (var draw in draws.EnumerateArray())
        {
            if (!draw.TryGetProperty("ribbon", out var ribbon) || ribbon.ValueKind != JsonValueKind.Object) continue;
            if (ribbon.GetProperty("sourceKind").GetString() == "particles" && ribbon.GetProperty("topology") is var topology && topology.GetProperty("rule").GetString() == "trail")
                longest = Math.Max(longest, topology.GetProperty("maxAge").GetDouble());
        }
        return longest;
    }
}
