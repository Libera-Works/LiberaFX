// The scene depth copied into a render target slot pass's depth buffer (RenderTargetDepth.shader.json): one triangle
// over the slot texture, each fragment writing the scene depth under it as its own depth.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

DepthVaryings DepthVertexMain(uint vertexId)
{
    DepthVaryings o;
    // (-1, -1), (3, -1), (-1, 3) in clip space cover the whole target.
    float x = vertexId == 1u ? 3.0 : -1.0;
    float y = vertexId == 2u ? 3.0 : -1.0;
    o.position = float4(x, y, 0.5, 1.0);
    o.uv = float2(x, y) * 0.5 + 0.5;
    return o;
}

float4 DepthPixelMain(DepthVaryings varyings)
{
    float4 map = LIBERA_CONST(DepthMap);
    return float4(LIBERA_SAMPLE_LEVEL(SceneDepth, varyings.position.xy * map.xy + map.zw, 0).x, 0.0, 0.0, 0.0);
}
