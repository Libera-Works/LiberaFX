// Sprites under a Render Texture target (docs/design/post-process.md §1.2–§1.4, §2.1): one quad (six vertices) per
// instance, drawn into a render target slot's per-view texture. The quad's uv has a top-left origin (u along
// Right, v against Up), as the engine sprite quads. The slot's depth test discards fragments behind the scene.
// The shade function (LiberaRenderTargetSpriteShade) comes from the backend's snippet: the engine's procedural
// material evaluator. Every such sprite has a Procedural Material; the host draws nothing until its program is there.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

SpriteVaryings SpriteVertexMain(uint vertexId)
{
    SpriteVaryings o;
    o.position = float4(0.0, 0.0, 0.0, 1.0);
    o.uv = float2(0.0, 0.0);
    o.color = float4(0.0, 0.0, 0.0, 0.0);
    o.current = float4(0.0, 0.0, 0.0, 0.0);
    o.next = float4(0.0, 0.0, 0.0, 0.0);
    o.timing = float4(0.0, 0.0, 0.0, 0.0);
    o.misc = float4(0.0, 0.0, 0.0, 0.0);
    o.index = 0u;
    o.valid = 0u;
    uint4 info = LIBERA_CONST(Info);
    uint quad = vertexId / 6u;
    uint corner = vertexId % 6u;
    if (quad >= info.x || quad * LiberaInstance_ROWS + LiberaInstance_Color >= LIBERA_COUNT(Instances)) return o;
    float4 r0 = LIBERA_LOAD(Instances, quad * LiberaInstance_ROWS + LiberaInstance_Transform0);
    float4 r1 = LIBERA_LOAD(Instances, quad * LiberaInstance_ROWS + LiberaInstance_Transform1);
    float4 r2 = LIBERA_LOAD(Instances, quad * LiberaInstance_ROWS + LiberaInstance_Transform2);
    // A dead or invalid slot is all zeros.
    if (dot(abs(r0), float4(1.0, 1.0, 1.0, 1.0)) + dot(abs(r1), float4(1.0, 1.0, 1.0, 1.0)) +
        dot(abs(r2), float4(1.0, 1.0, 1.0, 1.0)) <= 0.0) return o;
    // Two triangles: (0,0) (1,0) (0,1) (0,1) (1,0) (1,1) in quad uv.
    float u = (corner == 1u || corner == 4u || corner == 5u) ? 1.0 : 0.0;
    float v = (corner == 2u || corner == 3u || corner == 5u) ? 1.0 : 0.0;
    float4 local = float4(u - 0.5, 0.5 - v, 0.0, 1.0);
    float3 world = float3(dot(r0, local), dot(r1, local), dot(r2, local)) + LIBERA_CONST(Origin).xyz;
    float4 projected = LIBERA_TRANSFORM(ViewProjection, float4(world, 1.0));
    if (!(isfinite(projected.x) && isfinite(projected.y) && isfinite(projected.z) && isfinite(projected.w))) return o;
    o.position = projected;
    o.uv = float2(u, v);
    o.color = LIBERA_LOAD(Instances, quad * LiberaInstance_ROWS + LiberaInstance_Color);
    uint stride = max(info.y, LiberaSpriteChannels_ROWS);
    uint first = quad * stride;
    if (first + LiberaSpriteChannels_Particle < LIBERA_COUNT(Custom))
    {
        o.current = LIBERA_LOAD(Custom, first + LiberaSpriteChannels_RectCurrent);
        o.next = LIBERA_LOAD(Custom, first + LiberaSpriteChannels_RectNext);
        o.timing = LIBERA_LOAD(Custom, first + LiberaSpriteChannels_Flipbook);
        o.misc = LIBERA_LOAD(Custom, first + LiberaSpriteChannels_Particle);
    }
    o.index = info.z > 0u ? quad % info.z : quad;
    if (stride > LiberaSpriteChannels_ROWS && first + LiberaSpriteChannels_ROWS < LIBERA_COUNT(Custom)) o.index = uint(max(LIBERA_LOAD(Custom, first + LiberaSpriteChannels_ROWS).x, 0.0) + 0.5);
    o.valid = 1u;
    return o;
}

float4 SpritePixelMain(SpriteVaryings varyings)
{
    if (varyings.valid != 1u) LIBERA_DISCARD;
    if ((LIBERA_CONST(Info).w & 1u) != 0u)
    {
        // The slot sits in the world: a fragment behind the scene depth is discarded.
        float4 map = LIBERA_CONST(DepthMap);
        float sceneDepth = LIBERA_SAMPLE_LEVEL(SceneDepth, varyings.position.xy * map.xy + map.zw, 0).x;
        if ((varyings.position.z - sceneDepth) * LIBERA_CONST(Options).z < 0.0) LIBERA_DISCARD;
    }
    float4 color = LiberaRenderTargetSpriteShade(varyings);
    // #343: an opaque material, and what a masked one keeps, goes into the slot with opacity 1.
    if (LiberaSurfaceCut(color.a, LIBERA_CONST(Options).w)) LIBERA_DISCARD;
    color.a = LiberaSurfaceOpacity(color.a, LIBERA_CONST(Options).w);
    return color;
}
