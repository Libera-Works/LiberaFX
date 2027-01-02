// What an effect can do to the screen (docs/design/post-process.md, #526): one function for each module of PostProcess/Modules.json, for
// a material of the engine's own post process. uv is 0 to 1 across the view with V down the screen, in every engine; the engine's part
// (snippets) reads the picture there. `light` is what a 1 in that picture stands for in the light that the player's eye is set to: it is
// not 1 where the engine applies its exposure later, or keeps half the light in a small format.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

// Where the picture at uv comes from. offset: R and G of the buffer Distortion at uv, times the strength.
float2 LiberaPostDistortionFrom(float2 uv, float2 offset)
{
    return clamp(uv - offset, float2(0.0, 0.0), float2(1.0, 1.0));
}

// #525: front is how much stands in front of the distortion, B of the buffer Distortion: here at uv, there at the place `from`. What is in
// front stays where it is, and none of it gets into the bent picture beside it. A buffer without B gives 0.
float4 LiberaPostDistortion(float2 uv, float2 from, float here, float there)
{
    float4 bent = LIBERA_SAMPLE_LEVEL(Screen, from, 0);
    float front = clamp(max(here, there), 0.0, 1.0);
    if (front <= 0.0) return bent;
    return lerp(bent, LIBERA_SAMPLE_LEVEL(Screen, uv, 0), front);
}

// #556: along the vector that the places of the blur left in the buffer Radial Blur (sum, read at uv). pixel: where on the screen, in pixels.
// taps: 8 to 48, moved by a grain that stands still. They count less and less along the way, so a thing stays where it is and trails off:
// with equal taps the picture moved by half the length, and straight lines bent where the length changes. read: LiberaRadialBlurDistance.
// What stands in front of the blast stays sharp, and none of its light gets into the blur of what is behind it.
float4 LiberaPostRadialBlurAlong(float2 uv, float2 pixel, float4 sum, float opacity, float taps, float3 read)
{
    float4 sharp = LIBERA_SAMPLE_LEVEL(Screen, uv, 0);
    float3 found = LiberaRadialBlurRead(sum);
    float2 way = found.xy;
    float blast = found.z;
    bool tested = blast > 0.01;
    if (tested) way = way * LiberaRadialBlurSeen(LiberaRadialBlurDistance(LIBERA_SAMPLE_LEVEL(SceneDepth, uv, 0).x, read), blast);
    if (dot(way, way) <= 0.0000000001) return sharp;
    int count = int(clamp(taps, 8.0, 48.0));
    float grain = LiberaRadialBlurGrain(floor(pixel));
    float3 total = sharp.rgb * 0.01;
    float weight = 0.01;
    LIBERA_LOOP for (int tap = 0; tap < count; ++tap)
    {
        float part = (float(tap) + grain) / float(count);
        float2 at = clamp(uv + way * part, float2(0.0, 0.0), float2(1.0, 1.0));
        float seen = 1.0 - part;
        if (tested) seen = seen * LiberaRadialBlurSeen(LiberaRadialBlurDistance(LIBERA_SAMPLE_LEVEL(SceneDepth, at, 0).x, read), blast);
        total += LIBERA_SAMPLE_LEVEL(Screen, at, 0).rgb * seen;
        weight += seen;
    }
    return float4(lerp(sharp.rgb, total / weight, opacity), sharp.a);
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
