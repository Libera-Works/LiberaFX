namespace LiberaFx.Models.Graph;

/// <summary>
/// Stable identities of the image nodes: the nodes of a Procedural Texture's or Material's graph (#114,
/// docs/design/procedural-nodes.md). Their definitions, with the operator each one runs, are Editor/Assets/Nodes/Image*.json.
/// </summary>
public static class ImageNodeCatalog
{
    private const string IdPrefix = "89e9b18d-9ea2-48c0-bb26-a891";

    public static Dictionary<Guid, string> WithBuiltInIds(Dictionary<Guid, string> ids)
    {
        foreach (var (suffix, name) in Names) ids.Add(Guid.Parse(IdPrefix + suffix), name);
        return ids;
    }

    /// <summary>Whether this is a node of the graph of a picture, and of nothing else.</summary>
    public static bool Has(GraphNodeKind kind) => Known.Contains(kind.Value);
    private static readonly Lazy<HashSet<string>> KnownNames = new(() => [.. Names.Select(item => item.Name)]);
    private static HashSet<string> Known => KnownNames.Value;

    private static readonly (string Suffix, string Name)[] Names =
    [
        ("00000000", "ImageUV"),
        ("00000001", "ImageConstant"),
        ("00000002", "ImageTime"),
        ("00000003", "ImageTransformUV"),
        ("00000004", "ImageLinear"),
        ("00000005", "ImageRadial"),
        ("00000006", "ImageRing"),
        ("00000007", "ImageStripes"),
        ("00000008", "ImageChecker"),
        ("00000010", "ImageWarpUV"),
        ("00000011", "ImageAdd"),
        ("00000012", "ImageMultiply"),
        ("00000013", "ImageSubtract"),
        ("00000014", "ImageMin"),
        ("00000015", "ImageMax"),
        ("00000016", "ImageLerp"),
        ("00000017", "ImagePower"),
        ("00000018", "ImageSaturate"),
        ("00000019", "ImageInvert"),
        ("0000001a", "ImageSmoothstep"),
        ("0000001b", "ImageColorRamp"),
        ("0000001c", "ImageChannel"),
        ("0000001d", "ImageAlphaMask"),
        ("0000001e", "ImageTextureSample"),
        ("0000001f", "ImageOutput"),
        ("00000020", "ImageNormalMap"),
        ("00000021", "ImageParticleNormalizedAge"),
        ("00000022", "ImageParticleAge"),
        ("00000023", "ImageParticleLife"),
        ("00000024", "ImageParticleSeed"),
        ("00000025", "ImageParticleColor"),
        ("00000026", "ImageParticleParam"),
        ("00000027", "ImageFlipbookUV"),
        ("00000028", "ImageComposeVector2"),
        ("00000029", "ImageComposeVector3"),
        ("0000002a", "ImageComposeVector4"),
        ("0000002b", "ImageSpriteFlipbook"),
        ("0000002c", "ImageSpriteFlipbookUV"),
        ("0000002d", "ImageSpriteTime"),
        ("0000002f", "ImageDistortionRing"),
        ("00000030", "ImageDepthFade"),
        ("00000031", "ImageCameraFade"),
        ("00000032", "ImageLodFade"),
        ("00000033", "ImageDisplace"),
        ("00000034", "ImageNoise"),
        ("00000035", "ImageCurlNoise"),
        ("00000036", "ImageCurve"),
        ("00000037", "ImageScrollUV"),
        ("00000038", "ImageTiles"),
        ("00000039", "ImageShape"),
        ("0000003a", "ImagePolarUV"),
        ("0000003b", "ImageExposureCompensation"),
        ("0000003c", "ImageDivide"),
        ("0000003d", "ImageClamp"),
        ("0000003e", "ImageRemap"),
        ("0000003f", "ImageAbs"),
        ("00000040", "ImageStep"),
        ("00000041", "ImageFraction"),
        ("00000042", "ImageSin"),
        ("00000043", "ImageCos"),
        ("00000044", "ImageDot"),
        ("00000045", "ImageCross"),
        ("00000046", "ImageLength"),
        ("00000047", "ImageNormalize"),
        ("00000048", "ImageMask"),
        ("00000049", "ImageBreak"),
        ("0000004a", "ImageDistanceToLines"),
        ("0000004b", "ImageFresnel"),
        ("0000004c", "ImageSurfaceNormal"),
        ("0000004d", "ImageLastPicture"),
        ("0000004e", "ImagePixelSize"),
        ("000000ff", "ImageResult"),
    ];
}
