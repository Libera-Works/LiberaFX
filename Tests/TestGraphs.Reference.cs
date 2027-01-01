using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;

// Small parts of materials that several fixtures draw with.
internal static partial class TestGraphs
{
    // Texture 0 at the quad UV, its alpha times Depth Fade (0.6 m) times Camera Fade (from 0.3 m over 0.7 m): soft
    // particles (soft-particles.md). Where an engine cannot read the scene depth both fades are 1.
    private static readonly ProceduralRecipe SoftSmokeMaterial = ProceduralResourceSchema.Default("ProceduralMaterial") with
    {
        Operations =
        [
            Pixel(30, 0, 0, [0]), Pixel(ProceduralResourceSchema.DepthFadeKind, 0, 0, [.6f]),
            Pixel(ProceduralResourceSchema.CameraFadeKind, 0, 0, [.3f, .7f]), Pixel(18, 2, 3, []), Pixel(29, 1, 4, [])
        ],
        OutputRegister = 5
    };

    // An fBm noise that moves by whole turns in a number of seconds.
    internal static ProceduralPixelOperation Clouds(uint uv, int across, int up, int octaves, float gain, int turnsU, int turnsV, float seconds, uint seed = 1) =>
        ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.NoiseKind, uv) with
        {
            Mode = NoiseCard.Fbm, Stretch = across != up, Seed = seed, Values = [across, up, turnsU, turnsV, octaves, gain, 0, 0, 0, 2, 0, seconds]
        };

    private static ProceduralPixelOperation Pixel(uint kind, uint a, uint b, float[] values)
    {
        var packed = new float[12]; values.CopyTo(packed, 0);
        return new() { Kind = kind, InputA = a, InputB = b, Values = packed };
    }

    private static Guid ProceduralNode(GraphBuilder root, string kind, string name, ProceduralRecipe recipe) =>
        root.AddProcedural(kind, name, recipe);

    // A procedural model drawn by a Direct Draw, placed by a Transform: rotation / scale driven by Instance Age.
    private static void AddDirectModel(GraphBuilder root, string name, ProceduralRecipe model, double[] color, Guid placement,
        double fadeSeconds = 1e6, ProceduralRecipe? material = null)
    {
        var modelNode = ProceduralNode(root, "ProceduralModel", name + " model", model);
        var look = root.AddProcedural("ProceduralMaterial", name + " material",
            material ?? ProceduralResourceSchema.Default("ProceduralMaterial") with { Blend = "additive", Emission = 1.5f });
        if (material is null) root.Wire(root.Add("ProceduralTexture", name + " texture"), look, "texture0", "value");
        var child = DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin);
        var draw = root.AddChild(DirectDrawSchema.KindName, name, child);
        root.Replace(draw, DirectDrawAuthoring.WithFade(root.Node(draw), fadeSeconds, color));
        root.Wire(modelNode, draw, modelPin, "value");
        root.Wire(look, draw, materialPin, "value");
        root.Wire(placement, draw, "drawMatrix", "value");
    }
}
