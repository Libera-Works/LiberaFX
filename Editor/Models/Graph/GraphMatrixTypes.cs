namespace LiberaFx.Models.Graph;

/// <summary>
/// #144 matrix port types. "Matrix" is the polymorphic family a matrix node operates on; the concrete types are
/// Matrix3x3 (rotation and scale), Matrix3x4 (affine, translation in column 3) and Matrix4x4 (full). The editor
/// connects a concrete type to the family and back; the compiler resolves one concrete type per matrix node
/// (<see cref="GraphTypedMatrixLowering"/>) and reports mixed types as a diagnostic that names a conversion node.
/// </summary>
public static class GraphMatrixTypes
{
    public const string Family = "Matrix";
    public const string Matrix3x3 = "Matrix3x3";
    public const string Matrix3x4 = "Matrix3x4";
    public const string Matrix4x4 = "Matrix4x4";

    /// <summary>The <c>type</c> enum of Compose Matrix and Break Matrix: 0 3x3, 1 3x4, 2 4x4.</summary>
    public const string TypeEnum = "enum:b0af61d2-29f6-4cc9-a71e-000000000204";

    public static bool IsMatrix(string? portType) =>
        portType is Family or Matrix3x3 or Matrix3x4 or Matrix4x4;

    public static bool IsConcrete(string? portType) => portType is Matrix3x3 or Matrix3x4 or Matrix4x4;

    /// <summary>
    /// Equal types, the family on one side and a matrix type on the other, or an Engine Texture on a texture pin of a Procedural Material
    /// (#647): that pin takes any picture, but a material of the engine takes no Procedural Texture.
    /// </summary>
    public static bool Compatible(string? source, string? target) =>
        source == target || source == "Texture" && target == "ProceduralTexture" || IsMatrix(source) && IsMatrix(target) && (source == Family || target == Family);

    public static int Width(string portType) => portType switch
    {
        Matrix3x3 => 9,
        Matrix3x4 or Family => 12,
        Matrix4x4 => 16,
        _ => 0
    };

    public static string FromTypeValue(int value) => value switch
    {
        0 => Matrix3x3,
        2 => Matrix4x4,
        _ => Matrix3x4
    };

    public static int TypeValue(string portType) => portType switch
    {
        Matrix3x3 => 0,
        Matrix4x4 => 2,
        _ => 1
    };
}
