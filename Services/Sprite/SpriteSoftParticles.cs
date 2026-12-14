using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Sprite;

/// <summary>
/// #219 soft particles and camera fade of the built-in sprite material (docs/design/soft-particles.md): the CPU,
/// Direct and GPU Sprite Renderer cards' Soft distance, Camera fade start and Camera fade length, in metres. Zero
/// distance or length turns that fade off (the default). The settings belong to the built-in material: a Procedural
/// Material does the same with its Depth Fade and Camera Fade operations, an Engine Material with its own shader.
/// </summary>
public static class SpriteSoftParticles
{
    public const string DistanceId = "softDistance", FadeStartId = "cameraFadeStart", FadeLengthId = "cameraFadeLength";
    public const double MaxDistance = 100, MaxCameraFade = 10000;

    /// <summary>The softParticles payload of a sprite renderer, or null when every fade is off.</summary>
    public static SoftParticlesPayload? Resolve(IReadOnlyList<NodeParameterSnapshot>? parameters, string material, string rendererName)
    {
        var distance = Number(parameters, DistanceId);
        var start = Number(parameters, FadeStartId);
        var length = Number(parameters, FadeLengthId);
        if (!(distance is >= 0 and <= MaxDistance) || !(start is >= 0 and <= MaxCameraFade) || !(length is >= 0 and <= MaxCameraFade))
            throw new InvalidDataException(
                $"Sprite renderer '{rendererName}' needs Soft distance 0..100 m, Camera fade start and length 0..10000 m.");
        if (distance == 0 && length == 0) return null;
        if (material is not (SpriteMaterial.DefaultAlpha or SpriteMaterial.DefaultAdditive))
            throw new InvalidDataException(
                $"Sprite renderer '{rendererName}': Soft distance and Camera fade belong to the built-in sprite material. " +
                "With a Material connected, use the material's Depth Fade and Camera Fade instead.");
        return new SoftParticlesPayload(distance, start, length);
    }

    private static double Number(IReadOnlyList<NodeParameterSnapshot>? parameters, string id) =>
        parameters?.FirstOrDefault(p => p.Id == id)?.Value is { ValueKind: JsonValueKind.Number } value ? value.GetDouble() : 0;
}

/// <summary>The render configuration's softParticles object (Core draw::SoftParticles).</summary>
public sealed record SoftParticlesPayload(
    [property: JsonPropertyName("distance")] double Distance,
    [property: JsonPropertyName("cameraFadeStart")] double CameraFadeStart,
    [property: JsonPropertyName("cameraFadeLength")] double CameraFadeLength);
