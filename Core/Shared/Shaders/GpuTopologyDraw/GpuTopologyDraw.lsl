// Draws the points and segments GpuTopology built (#82 W6-2), like Ribbon Draw:
// the strip faces the camera (or a fixed up), u runs along it, v across (0 left,
// 1 right), a cross ribbon adds a second plane, and smoothing evaluates
// Catmull-Rom between the points. A point's Render Graph Normal (#128, packed in its
// third vector's .y by GpuTopologyRender) replaces the facing reference there.
// One quad per segment, plane and smoothing step;
// the vertex count comes from the indirect arguments. Portable Libera shader
// source: see docs/design/shader-sdk.md. The strip math is GpuTopologyStrip's.
LIBERA_DECLARATIONS

float3 LiberaTopologyDrawPosition(uint pointIndex)
{
    return LIBERA_LOAD(Points, pointIndex * 3u).xyz;
}

TopologyVaryings TopologyVertexMain(uint vertexId)
{
    TopologyVaryings o;
    o.position = float4(0.0, 0.0, 0.0, 1.0);
    o.color = float4(0.0, 0.0, 0.0, 0.0);
    o.uv = float2(0.0, 0.0);
    o.valid = 0u;
    uint steps = max(LIBERA_CONST(Subdivisions), 1u);
    uint segment;
    uint plane;
    uint smoothing;
    uint end;
    uint right;
    LiberaTopologyStripCorner(vertexId, max(LIBERA_CONST(Planes), 1u), steps, segment, plane, smoothing, end, right);
    if (segment >= min(LIBERA_LOAD(Counters, 1u), LIBERA_CONST(SegmentCapacity))) return o;
    uint a = LIBERA_LOAD(Segments, segment);
    if (a == 0xffffffffu) return o; // a segment the Filter dropped
    float4 strip = LIBERA_LOAD(Points, a * 3u + 2u);
    uint first = LiberaTopologyStripFirst(strip);
    uint last = asuint(strip.w);
    bool closed = LiberaTopologyStripClosed(strip);
    if (a < first || a >= last) return o;
    uint b = a + 1u;
    if (LiberaTopologyStripSegmentEmpty(LiberaTopologyDrawPosition(a), LiberaTopologyDrawPosition(b))) return o; // #301
    float t = LiberaTopologyStripPlace(smoothing, end, steps);
    float3 derivative;
    float3 p0 = LiberaTopologyDrawPosition(LiberaTopologyStripBefore(a, first, last, closed));
    float3 p1 = LiberaTopologyDrawPosition(a);
    float3 p2 = LiberaTopologyDrawPosition(b);
    float3 p3 = LiberaTopologyDrawPosition(LiberaTopologyStripAfter(b, first, last, closed));
    float3 position = LiberaTopologyStripCurve(p0, p1, p2, p3, t, derivative);
    float4 pointA = LIBERA_LOAD(Points, a * 3u);
    float4 pointB = LIBERA_LOAD(Points, b * 3u);
    float width = LiberaTopologyStripBetween(pointA.w, pointB.w, t);
    float4 color = lerp(LIBERA_LOAD(Points, a * 3u + 1u), LIBERA_LOAD(Points, b * 3u + 1u), t);
    float u = lerp(strip.x, LIBERA_LOAD(Points, b * 3u + 2u).x, t);
    float3 host = LIBERA_TRANSFORM(SimToHost, float4(position, 1.0)).xyz + LIBERA_CONST(PreViewTranslation).xyz;
    float3 tangent = LiberaTopologyStripSafeNormal(LIBERA_TRANSFORM(SimToHost, float4(derivative, 0.0)).xyz, float3(1.0, 0.0, 0.0));
    // Camera.w 1: a camera position (perspective); 0: the direction toward the viewer, -Forward (orthographic, #124).
    float3 reference = LIBERA_CONST(Facing) != 0u ? LIBERA_CONST(Camera).xyz - host * LIBERA_CONST(Camera).w
        : LIBERA_TRANSFORM(SimToHost, float4(LIBERA_CONST(Up).xyz, 0.0)).xyz;
    // #128: a Render Graph Normal (GpuTopologyRender) twists the strip there: side = tangent x normal.
    float3 normal = LiberaTopologyStripReference(LiberaTopologyStripUnpackNormal(asuint(strip.y)),
        LiberaTopologyStripUnpackNormal(asuint(LIBERA_LOAD(Points, b * 3u + 2u).y)), t, float3(0.0, 0.0, 0.0));
    if (length(normal) > 0.000001) reference = LIBERA_TRANSFORM(SimToHost, float4(normal, 0.0)).xyz;
    // #301: the strip runs along its reference: the points' spare direction gives the side.
    float3 spare = float3(0.0, 0.0, 0.0);
    if (LiberaTopologyStripParallel(tangent, reference))
        spare = LIBERA_TRANSFORM(SimToHost, float4(LiberaTopologyStripSpare(asuint(strip.y), asuint(LIBERA_LOAD(Points, b * 3u + 2u).y), t), 0.0)).xyz;
    float3 side = LiberaTopologyStripSide(tangent, reference, spare, plane);
    if (t > 0.0 && t < 1.0)
        side = LiberaTopologyStripHold(side, tangent, reference,
            LIBERA_TRANSFORM(SimToHost, float4(LiberaTopologyStripGuide(p0, p1, p2, p3, t), 0.0)).xyz, plane);
    float halfWidth = 0.5 * width * LIBERA_CONST(WidthToHost);
    float3 corner3 = host + side * (right != 0u ? halfWidth : -halfWidth);
    float4 projected = LIBERA_TRANSFORM(ViewProjection, float4(corner3, 1.0));
    if (!(isfinite(projected.x) && isfinite(projected.y) && isfinite(projected.z) && isfinite(projected.w)) ||
        !(isfinite(color.x) && isfinite(color.y) && isfinite(color.z) && isfinite(color.w))) return o;
    o.position = projected;
    o.color = float4(color.rgb * LIBERA_CONST(TargetLight), color.a);
    o.uv = float2(u, float(right));
    o.valid = 1u;
    return o;
}

float4 TopologyPixelMain(TopologyVaryings varyings)
{
    if (varyings.valid != 1u) LIBERA_DISCARD;
    return LIBERA_SAMPLE_LEVEL(Texture, varyings.uv, 0.0) * varyings.color;
}
