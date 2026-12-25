// Draws the points and segments GpuTopology built (#82 W6-2), like Ribbon Draw:
// the strip faces the camera (or a fixed up), u runs along it, v across (0 left,
// 1 right), and a cross ribbon adds a second plane. A point's Render Graph Normal (#128, packed in its
// third vector's .y by GpuTopologyRender) replaces the facing reference there.
// One quad per segment and plane;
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
    uint segment;
    uint plane;
    uint end;
    uint right;
    LiberaTopologyStripCorner(vertexId, max(LIBERA_CONST(Planes), 1u), segment, plane, end, right);
    if (segment >= min(LIBERA_LOAD(Counters, 1u), LIBERA_CONST(SegmentCapacity))) return o;
    uint a = LIBERA_LOAD(Segments, segment);
    if (a == 0xffffffffu) return o; // a segment the Filter dropped
    uint i = a + end; // the corner's point
    float4 strip = LIBERA_LOAD(Points, i * 3u + 2u);
    uint first = LiberaTopologyStripFirst(strip);
    uint last = asuint(strip.w);
    bool closed = LiberaTopologyStripClosed(strip);
    if (a < first || a >= last) return o;
    float3 chord = LiberaTopologyDrawPosition(a + 1u) - LiberaTopologyDrawPosition(a);
    if (LiberaTopologyStripSegmentEmpty(chord)) return o; // #301
    float4 at = LIBERA_LOAD(Points, i * 3u);
    float4 color = LIBERA_LOAD(Points, i * 3u + 1u);
    // #128: a Render Graph Normal (GpuTopologyRender) twists the strip there: side = tangent x normal.
    float3 normal = LiberaTopologyStripUnpackNormal(asuint(strip.y));
    bool twisted = length(normal) > 0.000001;
    // #494: a Width Direction is the side itself.
    float3 given = LiberaTopologyStripUnpackWidth(asuint(strip.y));
    bool slanted = length(given) > 0.000001;
    uint curvePieces = twisted || slanted ? 1u : LIBERA_CONST(CurvePieces); // GpuTopologyRender settled the side of a twisted point
    uint reach = LiberaTopologyStripReach(i, first, curvePieces);
    float3 direction = LiberaTopologyStripDirection(LiberaTopologyDrawPosition(LiberaTopologyStripBefore(i, first, last, closed, reach)),
        at.xyz, LiberaTopologyDrawPosition(LiberaTopologyStripAfter(i, first, last, closed, reach)), chord);
    float3 host = LIBERA_TRANSFORM(SimToHost, float4(at.xyz, 1.0)).xyz + LIBERA_CONST(PreViewTranslation).xyz;
    float3 tangent = LiberaTopologyStripSafeNormal(LIBERA_TRANSFORM(SimToHost, float4(direction, 0.0)).xyz, float3(1.0, 0.0, 0.0));
    // Camera.w 1: a camera position (perspective); 0: the direction toward the viewer, -Forward (orthographic, #124).
    float3 reference = LIBERA_CONST(Facing) != 0u ? LIBERA_CONST(Camera).xyz - host * LIBERA_CONST(Camera).w
        : LIBERA_TRANSFORM(SimToHost, float4(LIBERA_CONST(Up).xyz, 0.0)).xyz;
    if (twisted) reference = LIBERA_TRANSFORM(SimToHost, float4(normal, 0.0)).xyz;
    // #301: the strip runs along its reference: the point's spare direction gives the side.
    float3 spare = float3(0.0, 0.0, 0.0);
    if (LiberaTopologyStripParallel(tangent, reference))
        spare = LIBERA_TRANSFORM(SimToHost, float4(LiberaTopologyStripUnpackSpare(asuint(strip.y)), 0.0)).xyz;
    float3 side = LiberaTopologyStripSide(tangent, reference, spare, plane);
    if (curvePieces > 1u)
    {
        float t;
        uint4 link = LiberaTopologyStripLink(i, first, last, closed, curvePieces, t);
        float3 guide = LiberaTopologyStripGuide(LiberaTopologyDrawPosition(link.x), LiberaTopologyDrawPosition(link.y),
            LiberaTopologyDrawPosition(link.z), LiberaTopologyDrawPosition(link.w), t);
        side = LiberaTopologyStripHold(side, tangent, reference, LIBERA_TRANSFORM(SimToHost, float4(guide, 0.0)).xyz, plane);
    }
    if (slanted) side = LiberaTopologyStripGiven(LIBERA_TRANSFORM(SimToHost, float4(given, 0.0)).xyz, tangent, plane);
    float halfWidth = 0.5 * at.w * LIBERA_CONST(WidthToHost);
    // #412: in a tight bend the corner stops at the line across the strip at a neighbouring point.
    float3 across = right != 0u ? side : -side;
    float3 along = LiberaTopologyStripFacing(side, tangent, reference, plane);
    uint back = LiberaTopologyStripBefore(i, first, last, closed, 1u);
    uint next = LiberaTopologyStripAfter(i, first, last, closed, 1u);
    uint backReach = LiberaTopologyStripReach(back, first, curvePieces);
    uint nextReach = LiberaTopologyStripReach(next, first, curvePieces);
    float3 backAt = LiberaTopologyDrawPosition(back);
    float3 nextAt = LiberaTopologyDrawPosition(next);
    float3 backAway = LiberaTopologyStripAway(LiberaTopologyDrawPosition(LiberaTopologyStripBefore(back, first, last, closed, backReach)), backAt,
        LiberaTopologyDrawPosition(LiberaTopologyStripAfter(back, first, last, closed, backReach)), at.xyz - backAt, !closed && back == first);
    float3 nextAway = LiberaTopologyStripAway(LiberaTopologyDrawPosition(LiberaTopologyStripAfter(next, first, last, closed, nextReach)), nextAt,
        LiberaTopologyDrawPosition(LiberaTopologyStripBefore(next, first, last, closed, nextReach)), at.xyz - nextAt, !closed && next == last);
    float held = LiberaTopologyStripHeld(halfWidth, across, along, LIBERA_TRANSFORM(SimToHost, float4(at.xyz - backAt, 0.0)).xyz, LIBERA_TRANSFORM(SimToHost, float4(backAway, 0.0)).xyz);
    held = LiberaTopologyStripHeld(held, across, along, LIBERA_TRANSFORM(SimToHost, float4(at.xyz - nextAt, 0.0)).xyz, LIBERA_TRANSFORM(SimToHost, float4(nextAway, 0.0)).xyz);
    if (slanted) held = halfWidth; // the author's own edge
    float3 corner3 = host + side * (right != 0u ? held : -held);
    float4 projected = LIBERA_TRANSFORM(ViewProjection, float4(corner3, 1.0));
    if (!(isfinite(projected.x) && isfinite(projected.y) && isfinite(projected.z) && isfinite(projected.w)) ||
        !(isfinite(color.x) && isfinite(color.y) && isfinite(color.z) && isfinite(color.w))) return o;
    o.position = projected;
    o.color = float4(color.rgb * LIBERA_CONST(TargetLight), color.a);
    uint edge = LiberaTopologyStripEdge(right, plane, slanted, LIBERA_TRANSFORM(SimToHost, float4(1.0, 0.0, 0.0, 0.0)).xyz,
        LIBERA_TRANSFORM(SimToHost, float4(0.0, 1.0, 0.0, 0.0)).xyz, LIBERA_TRANSFORM(SimToHost, float4(0.0, 0.0, 1.0, 0.0)).xyz);
    o.uv = float2(strip.x, LiberaTopologyStripAcross(held, halfWidth, edge));
    o.valid = 1u;
    return o;
}

float4 TopologyPixelMain(TopologyVaryings varyings)
{
    if (varyings.valid != 1u) LIBERA_DISCARD;
    return LIBERA_SAMPLE_LEVEL(Texture, varyings.uv, 0.0) * varyings.color;
}
