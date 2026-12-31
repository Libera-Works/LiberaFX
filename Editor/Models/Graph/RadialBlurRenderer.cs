using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #556 the Radial Blur Renderer (docs/site/draw.md): every particle is a place that the radial blur of the post process goes out from. Its Render
/// Graph gives each place the same values as the Output Properties PostProcess.RadialBlur, and there is no limit to the number of places.
/// It takes no material.
/// </summary>
public static class RadialBlurRenderer
{
    public const string TypeName = "CpuParticleRadialBlurRenderer";
    public const string DepthTestParameter = "depthTest";
    /// <summary>The reach of a new card in metres: a blast blurs its surroundings, not the whole picture.</summary>
    public const double DefaultReach = 5;

    public static bool Is(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.TypeName == TypeName;

    /// <summary>Whether what stands in front of a place stays sharp (the default).</summary>
    public static bool DepthTest(GraphNodeSnapshot card) =>
        card.Parameters?.FirstOrDefault(item => item.Id == DepthTestParameter)?.Value is not { ValueKind: JsonValueKind.False };
}
