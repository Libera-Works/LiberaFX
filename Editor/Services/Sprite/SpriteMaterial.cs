namespace LiberaFx.Services.Sprite;

/// <summary>
/// The material a sprite quad is drawn with (docs/design/sprite-materials.md). A renderer never takes a
/// texture: its look is a Procedural Material, an Engine Material (with its slots, textures and inputs),
/// or a built-in Libera material. The engines ship the built-in materials and read the flipbook and
/// colour from the system custom-data channels.
/// </summary>
public static class SpriteMaterial
{
    public const string DefaultAlpha = "builtin:default-sprite-alpha";
    /// <summary>The built-in sprite material, adding. Only an Engine Material names it: a card without a material draws as alpha (#342).</summary>
    public const string DefaultAdditive = "builtin:default-sprite-additive";
    public const string Procedural = "builtin:procedural-material";
    public const string Engine = "builtin:engine-material";

    public static string Resolve(bool procedural, bool engine) => procedural ? Procedural : engine ? Engine : DefaultAlpha;

    public static bool IsValid(string? material) => material is DefaultAlpha or Procedural or Engine;
}
