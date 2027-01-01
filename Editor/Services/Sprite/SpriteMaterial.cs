namespace LiberaFx.Services.Sprite;

/// <summary>
/// The material a sprite quad is drawn with (docs/design/sprite-materials.md). A renderer never takes a
/// texture: its look is a Procedural Material or an Engine Material (with its slots, textures and inputs). A
/// card without a material gets the plain Procedural Material (docs/design/plain-material.md).
/// </summary>
public static class SpriteMaterial
{
    public const string Procedural = "builtin:procedural-material";
    public const string Engine = "builtin:engine-material";

    public static string Resolve(bool engine) => engine ? Engine : Procedural;

    public static bool IsValid(string? material) => material is Procedural or Engine;
}
