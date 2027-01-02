using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #171 the Decal Renderer (docs/site/decal-renderer.md): a box per particle, placed by the Render Graph
/// (position, xAxis, yAxis, zAxis, size, color) and drawn by each engine's own decals. The box projects along
/// its −Y axis (Y Axis is the normal of the surface it lands on); Size is width (X), projection depth (Y) and
/// length (Z) in metres; Color tints it and its alpha fades it. The Material pin takes an Engine Material that is
/// a decal material in each engine.
/// </summary>
public static class DecalRenderer
{
    public const string TypeName = "CpuParticleDecalRenderer";
    /// <summary>Max angle (degrees): surfaces tilted further than this from the box's Y Axis get no decal; 180 = every surface.</summary>
    public const double DefaultMaxAngle = 180;

    public static bool Is(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.TypeName == TypeName;

    /// <summary>The Max angle of the card, CPU or GPU; throws when it is not allowed.</summary>
    public static double Read(GraphNodeSnapshot card)
    {
        var maximum = card.Parameters?.FirstOrDefault(item => item.Id == "maxAngle")?.Value is { ValueKind: JsonValueKind.Number } angle
            ? angle.GetDouble() : DefaultMaxAngle;
        if (!double.IsFinite(maximum) || maximum <= 0 || maximum > 180)
            throw new InvalidDataException($"Decal renderer '{card.Name}' needs a Max angle in (0, 180] degrees.");
        return maximum;
    }

    public static string ProceduralMaterialUnsupported(string name) =>
        $"Decal renderer '{name}' takes an Engine Material (a decal material in each engine), not a Procedural Material.";

    public const string MaterialLinksUnsupported =
        "Particle material links are not available on a Decal Renderer: each engine's decal takes its color and fade, not material values.";
}
