// The places of the radial blur, each as one rectangle over what its reach covers, added up in the buffer Radial Blur. See RadialBlur.shader.json.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

PlaceVaryings PlaceVertexMain(uint vertexId)
{
    PlaceVaryings result;
    result.which = vertexId / 6u;
    uint corner = vertexId % 6u;
    float2 side = float2(corner == 1u || corner == 2u || corner == 4u ? 1.0 : 0.0, corner == 2u || corner == 4u || corner == 5u ? 1.0 : 0.0);
    float4 place = LIBERA_LOAD(Points, result.which * 3u);
    float2 low = float2(0.0, 0.0);
    float2 high = float2(1.0, 1.0);
    if (place.z > 0.0)
    {
        // Half a pixel of the buffer more on each side, for the filter that reads it.
        float2 reach = float2(place.z / LIBERA_CONST(View).z, place.z) + LIBERA_CONST(View).xy;
        low = clamp(place.xy - reach, low, high);
        high = clamp(place.xy + reach, float2(0.0, 0.0), high);
    }
    float2 clip = lerp(low, high, side) * 2.0 - float2(1.0, 1.0);
    result.position = float4(clip.x, clip.y * LIBERA_CONST(View).w, 0.5, 1.0);
    return result;
}

float4 PlacePixelMain(PlaceVaryings varyings)
{
    float2 uv = varyings.position.xy * LIBERA_CONST(View).xy;
    float4 more = LIBERA_LOAD(Points, varyings.which * 3u + 2u);
    float seen = 1.0;
    if (more.x > 0.0) seen = LiberaRadialBlurSeen(LiberaRadialBlurDistance(LIBERA_SAMPLE_LEVEL(SceneDepth, uv * LIBERA_CONST(DepthMap).xy + LIBERA_CONST(DepthMap).zw, 0).x, LIBERA_CONST(DepthRead).xyz), more.x);
    return LiberaRadialBlurPlace(uv, LIBERA_LOAD(Points, varyings.which * 3u), LIBERA_LOAD(Points, varyings.which * 3u + 1u), more.xyz, LIBERA_CONST(View).z, seen);
}
