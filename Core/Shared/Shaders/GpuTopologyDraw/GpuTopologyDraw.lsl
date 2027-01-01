// Draws the points and segments GpuTopology built (#82 W6-2), like Ribbon Draw: one quad per segment and plane, whose corners
// are GpuTopologyStripCorner's. The vertex count comes from the indirect arguments. Portable Libera shader source: see
// docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

TopologyVaryings TopologyVertexMain(uint vertexId)
{
    TopologyVaryings o;
    o.position = float4(0.0, 0.0, 0.0, 1.0);
    o.color = float4(0.0, 0.0, 0.0, 0.0);
    o.uv = float2(0.0, 0.0);
    o.valid = 0u;
    LiberaTopologyCorner corner = LiberaTopologyCornerAt(vertexId, LIBERA_CONST(PreViewTranslation).xyz);
    float4 projected = LIBERA_TRANSFORM(ViewProjection, float4(corner.position, 1.0));
    if (corner.valid == 0u || !LiberaTopologyCornerFinite(projected)) return o;
    o.position = projected;
    o.color = float4(corner.color.rgb * LIBERA_CONST(TargetLight), corner.color.a);
    o.uv = corner.uv;
    o.valid = 1u;
    return o;
}

float4 TopologyPixelMain(TopologyVaryings varyings)
{
    if (varyings.valid != 1u) LIBERA_DISCARD;
    return LIBERA_SAMPLE_LEVEL(Texture, varyings.uv, 0.0) * varyings.color;
}
