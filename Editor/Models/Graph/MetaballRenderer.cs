using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>The settings of the Metaball Renderer, on the CPU and on the GPU: the surface that fuses the particles.</summary>
public static class MetaballRenderer
{
    /// <summary>The card's settings; throws when a value is not allowed. The message begins with <paramref name="title"/>.</summary>
    public static (double IsoLevel, double VoxelSize, int MaxGridResolution) Read(GraphNodeSnapshot card, string title)
    {
        JsonElement? Number(string id) => card.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value ? value : null;
        var isoLevel = Number("isoLevel")?.GetDouble() ?? 0.5;
        var voxelSize = Number("voxelSize")?.GetDouble() ?? 0.1;
        var maxGridResolution = Number("maxGridResolution")?.GetInt32() ?? 48;
        if (!double.IsFinite(isoLevel) || isoLevel <= 0 || isoLevel > 100 ||
            !double.IsFinite(voxelSize) || voxelSize <= 0 || voxelSize > 100 ||
            maxGridResolution < 8 || maxGridResolution > 96)
            throw new InvalidDataException($"{title} requires positive isoLevel/voxelSize and maxGridResolution in 8..96.");
        return (isoLevel, voxelSize, maxGridResolution);
    }
}
