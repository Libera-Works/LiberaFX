// The arithmetic of the Post Process composite (docs/design/post-process.md #112): distortion, radial blur, chromatic
// aberration, then the colour part, on linear HDR scene colour. PostProcess computes it, PostProcessDraw draws it (#387).
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

float2 LiberaPostProcessSceneUv(float2 viewUv)
{
    uint4 size = LIBERA_CONST(Size);
    float2 texel = saturate(viewUv) * float2(float(size.x), float(size.y)) + float2(float(size.z), float(size.w));
    return texel * LIBERA_CONST(InverseSize).xy;
}

float3 LiberaPostProcessFetch(float2 viewUv, float2 fromCentre, float aberration)
{
    float3 colour;
    colour.r = LIBERA_SAMPLE_LEVEL(SceneColor, LiberaPostProcessSceneUv(viewUv + fromCentre * aberration), 0).r;
    colour.g = LIBERA_SAMPLE_LEVEL(SceneColor, LiberaPostProcessSceneUv(viewUv), 0).g;
    colour.b = LIBERA_SAMPLE_LEVEL(SceneColor, LiberaPostProcessSceneUv(viewUv - fromCentre * aberration), 0).b;
    return colour;
}

// The composite at an output texel. `light` is what a 1 in the scene colour stands for: Godot's Mobile renderer keeps half the
// light in its 10 bit colour. The result is light too.
float4 LiberaPostProcessColour(uint2 pixel, float light)
{
    uint4 size = LIBERA_CONST(Size);
    float4 block0 = LIBERA_CONST(Block0);
    float4 block1 = LIBERA_CONST(Block1);
    float4 block2 = LIBERA_CONST(Block2);
    float4 block3 = LIBERA_CONST(Block3);
    float4 options = LIBERA_CONST(Options);
    float2 viewSize = float2(float(size.x), float(size.y));
    float2 uv = (float2(pixel) + float2(0.5, 0.5)) / viewSize;

    // Distortion: the buffer holds the UV offset to sample from (additive draws), scaled by parameter 15. Its V grows
    // down the screen in every engine; where the texels run from the bottom row up, V is turned here.
    if (options.y != 0.0)
    {
        float2 distortionTexel = (float2(pixel) + float2(0.5, 0.5) + float2(float(size.z), float(size.w))) * LIBERA_CONST(InverseSize).zw;
        float2 offset = LIBERA_SAMPLE_LEVEL(Distortion, distortionTexel, 0).rg;
        offset.y *= 1.0 - 2.0 * options.z;
        uv = saturate(uv - offset * (1.0 + block3.w));
    }

    // Chromatic aberration only when this pass owns the colour part; the offset reaches the
    // block's fraction of the screen width at the corners.
    float aberration = options.x != 0.0 ? block1.w * 1.41421356 : 0.0;
    float2 fromCentre = uv - float2(0.5, 0.5);

    // Radial blur: 12 taps from the pixel towards the centre, up to a quarter of the way at strength 1.
    float blur = saturate(block2.w);
    float2 centre = block3.xy;
    float3 colour = float3(0.0, 0.0, 0.0);
    LIBERA_LOOP for (int tap = 0; tap < 12; ++tap)
    {
        float along = blur * 0.25 * float(tap) / 12.0;
        colour += LiberaPostProcessFetch(lerp(uv, centre, along), fromCentre, aberration);
    }
    colour = colour / 12.0 * light;
    float alpha = LIBERA_SAMPLE_LEVEL(SceneColor, LiberaPostProcessSceneUv(uv), 0).a;

    if (options.x != 0.0)
    {
        colour *= LiberaMathExp2(block0.x);
        colour *= max(float3(0.0, 0.0, 0.0), float3(1.0 + block0.w, 1.0 + block1.x, 1.0 + block1.y));
        float luminance = dot(colour, float3(0.2126, 0.7152, 0.0722));
        colour = max(float3(0.0, 0.0, 0.0), lerp(float3(luminance, luminance, luminance), colour, 1.0 + block0.y));
        // Contrast around 18% grey, as a power on the ratio (1 + x = 1 leaves the image unchanged).
        float3 grey = float3(0.18, 0.18, 0.18);
        colour = grey * LiberaMathPow3(max(colour / grey, float3(1.0e-6, 1.0e-6, 1.0e-6)), float3(1.0 + block0.z, 1.0 + block0.z, 1.0 + block0.z));
        float edge = length(fromCentre) * 1.41421356;
        colour *= 1.0 - saturate(block1.z) * smoothstep(0.35, 1.0, edge);
        colour += max(float3(0.0, 0.0, 0.0), block2.xyz);
    }
    return float4(colour, alpha);
}
