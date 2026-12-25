// What an effect can do to the screen (docs/design/post-process.md, #526): one function for each module of PostProcess/Modules.json, for
// a material of the engine's own post process. uv is 0 to 1 across the view with V down the screen, in every engine; the engine's part
// (snippets) reads the picture there. `light` is what a 1 in that picture stands for in the light that the player's eye is set to: it is
// not 1 where the engine applies its exposure later, or keeps half the light in a small format.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

// offset is what the buffer Distortion holds at uv.
float4 LiberaPostDistortion(float2 uv, float2 offset)
{
    return LIBERA_SAMPLE_LEVEL(Screen, clamp(uv - offset, float2(0.0, 0.0), float2(1.0, 1.0)), 0);
}

// 12 steps from the pixel towards the centre, up to a quarter of the way at strength 1.
float4 LiberaPostRadialBlur(float2 uv, float strength, float2 centre)
{
    float4 colour = LIBERA_SAMPLE_LEVEL(Screen, uv, 0);
    float alpha = colour.a;
    LIBERA_LOOP for (int tap = 1; tap < 12; ++tap)
    {
        float2 at = lerp(uv, centre, strength * 0.25 * float(tap) / 12.0);
        colour += LIBERA_SAMPLE_LEVEL(Screen, clamp(at, float2(0.0, 0.0), float2(1.0, 1.0)), 0);
    }
    return float4(colour.rgb / 12.0, alpha);
}

// Red and blue move apart, by the strength (a part of the screen's width) in the corners.
float4 LiberaPostChromaticAberration(float2 uv, float strength)
{
    float2 apart = (uv - float2(0.5, 0.5)) * strength * 1.41421356;
    float4 colour = LIBERA_SAMPLE_LEVEL(Screen, uv, 0);
    colour.r = LIBERA_SAMPLE_LEVEL(Screen, clamp(uv + apart, float2(0.0, 0.0), float2(1.0, 1.0)), 0).r;
    colour.b = LIBERA_SAMPLE_LEVEL(Screen, clamp(uv - apart, float2(0.0, 0.0), float2(1.0, 1.0)), 0).b;
    return colour;
}

float4 LiberaPostNegative(float2 uv, float strength, float light)
{
    float4 colour = LIBERA_SAMPLE_LEVEL(Screen, uv, 0);
    float3 negative = max(float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0) - colour.rgb * light) / light;
    return float4(lerp(colour.rgb, negative, strength), colour.a);
}

// Dark from the edge inwards: nothing up to 0.35 of the way to a corner, the whole strength in the corner.
float4 LiberaPostVignette(float2 uv, float strength)
{
    float4 colour = LIBERA_SAMPLE_LEVEL(Screen, uv, 0);
    float edge = length(uv - float2(0.5, 0.5)) * 1.41421356;
    return float4(colour.rgb * (1.0 - strength * smoothstep(0.35, 1.0, edge)), colour.a);
}

float4 LiberaPostFlash(float2 uv, float3 flash, float light)
{
    float4 colour = LIBERA_SAMPLE_LEVEL(Screen, uv, 0);
    return float4(colour.rgb + flash / light, colour.a);
}
