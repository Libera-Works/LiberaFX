using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// The Distortion Renderer (docs/design/post-process.md §1.2, #112): camera-facing quads placed by the sprite
/// Render Graph contract that draw UV offsets into the view's RG16F distortion buffer instead of colour. Each
/// placement (CPU particle, GPU particle, Direct Draw) carries the same <see cref="DistortionPayload"/>:
/// the built-in shock-wave ring, or the tangent-space normal map of the Engine Material on its Material pin.
/// </summary>
public static class DistortionRendererCompilation
{
    /// <summary>The GPU renderer id and the CPU descriptor kind / target of every Distortion Renderer draw.</summary>
    public const string GpuRendererId = "builtin:distortion";
    public const string Kind = "distortion";
    public const string Target = "distortion";
    /// <summary>The texture parameter of the Engine Material that holds the tangent-space normal map.</summary>
    public const string NormalTextureName = "Normal";
    public const double DefaultStrength = 0.03, DefaultRingRadius = 0.65, DefaultRingWidth = 0.25;
    public const double MaxStrength = 1;

    internal const string MaterialLinksUnsupported =
        "Particle material links are not available on a Distortion Renderer: it draws screen offsets, not a material. " +
        "Clear the links and drive the distortion through the Render Graph's Color alpha.";

    internal const string ProceduralMaterialUnsupported =
        "A Distortion Renderer takes an Engine Material with a 'Normal' texture parameter on its Material pin, " +
        "or nothing (the built-in shock-wave ring). A Procedural Material is not supported.";

    public static bool IsCpuRenderer(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.TypeName == "CpuParticleDistortionRenderer";

    /// <summary>Reads and checks the card's parameters; <paramref name="label"/> names it in diagnostics.</summary>
    public static DistortionPayload Read(GraphNodeSnapshot renderer, string label, bool hasEngineMaterial,
        bool hasProceduralMaterial, IReadOnlyList<object>? textures)
    {
        double Number(string id, double fallback) =>
            renderer.Parameters?.FirstOrDefault(p => p.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value
                ? value.GetDouble() : fallback;
        var strength = Number("strength", DefaultStrength);
        var ringRadius = Number("ringRadius", DefaultRingRadius);
        var ringWidth = Number("ringWidth", DefaultRingWidth);
        if (!double.IsFinite(strength) || strength < 0 || strength > MaxStrength)
            throw new InvalidDataException($"{label}: Strength must be between 0 and {MaxStrength} (UV units).");
        if (!double.IsFinite(ringRadius) || ringRadius < 0 || ringRadius > 1)
            throw new InvalidDataException($"{label}: Ring Radius must be between 0 and 1 (of the quad's half size).");
        if (!double.IsFinite(ringWidth) || ringWidth <= 0 || ringWidth > 1)
            throw new InvalidDataException($"{label}: Ring Width must be greater than 0 and at most 1.");
        if (hasProceduralMaterial) throw new InvalidDataException($"{label}: {ProceduralMaterialUnsupported}");
        JsonNode? normal = null;
        if (hasEngineMaterial)
        {
            normal = (textures ?? []).Select(texture => JsonSerializer.SerializeToNode(texture))
                .FirstOrDefault(texture => texture?["name"]?.GetValue<string>() == NormalTextureName);
            if (normal is null)
                throw new InvalidDataException(
                    $"{label}: the Engine Material on its Material pin needs a texture parameter named '{NormalTextureName}' " +
                    "(a tangent-space normal map; flat = no offset).");
        }
        return new DistortionPayload(strength, ringRadius, ringWidth, normal);
    }
}

/// <summary>
/// The distortion settings every placement writes (CPU descriptor field and GPU binding field "distortion").
/// NormalTexture is the Engine Material's "Normal" texture entry (name, slot, path, association, index), or
/// absent for the built-in shock-wave ring.
/// </summary>
public sealed record DistortionPayload(
    [property: JsonPropertyName("strength")] double Strength,
    [property: JsonPropertyName("ringRadius")] double RingRadius,
    [property: JsonPropertyName("ringWidth")] double RingWidth,
    [property: JsonPropertyName("normalTexture"), JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] JsonNode? NormalTexture);
