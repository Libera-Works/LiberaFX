// One corner of a ribbon that GpuTopology built (#82 W6-2, #181, #341), for every engine's draw: the strip faces the camera
// (or a fixed up), u runs along it, v across (0 left, 1 right), a cross ribbon adds a second plane, and a point's Render Graph
// Normal (#128, packed in its third vector's .y by GpuTopologyRender) replaces the facing reference there. One quad (six
// vertices) per segment and plane. The module that imports it has Points, Segments and Counters, and the constants SimToHost,
// Camera, Up, Facing, Planes, CurvePieces, SegmentCapacity and WidthToHost (GpuTopologyStrip.shader.json says what they are).
// Portable Libera shader source: see docs/design/shader-sdk.md. The strip math is GpuTopologyStrip's.
struct LiberaTopologyCorner
{
    float3 position; // host space
    float3 normal;   // across the side and along the tangent, toward the side that the strip's reference looks at
    float4 color;
    float2 uv;
    uint segment;    // #341: the segment's first point and the place along it, for the particle values of a Procedural Material
    float along;
    uint valid;      // 0: not drawn (past the built segments, dropped by the Filter, of no length, not finite)
};

LIBERA_DECLARATIONS

float3 LiberaTopologyCornerPoint(uint pointIndex LIBERA_CONTEXT_PARAMS)
{
    return LIBERA_LOAD(Points, pointIndex * 3u).xyz;
}

bool LiberaTopologyCornerFinite(float4 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z) && isfinite(v.w);
}

// translation: from host space to the space of the constant Camera and of the corner, added to the point.
LiberaTopologyCorner LiberaTopologyCornerAt(uint vertexId, float3 translation LIBERA_CONTEXT_PARAMS)
{
    LiberaTopologyCorner v;
    v.position = float3(0.0, 0.0, 0.0);
    v.normal = float3(0.0, 0.0, 1.0);
    v.color = float4(0.0, 0.0, 0.0, 0.0);
    v.uv = float2(0.0, 0.0);
    v.segment = 0u;
    v.along = 0.0;
    v.valid = 0u;
    uint segment;
    uint plane;
    uint end;
    uint right;
    LiberaTopologyStripCorner(vertexId, max(LIBERA_CONST(Planes), 1u), segment, plane, end, right);
    if (segment >= min(LIBERA_LOAD(Counters, 1u), LIBERA_CONST(SegmentCapacity))) return v;
    uint a = LIBERA_LOAD(Segments, segment);
    if (a == 0xffffffffu) return v; // a segment the Filter dropped
    uint i = a + end; // the corner's point
    float4 strip = LIBERA_LOAD(Points, i * 3u + 2u);
    uint first = LiberaTopologyStripFirst(strip);
    uint last = asuint(strip.w);
    bool closed = LiberaTopologyStripClosed(strip);
    if (a < first || a >= last) return v;
    float3 chord = LiberaTopologyCornerPoint(a + 1u LIBERA_CONTEXT_ARGS) - LiberaTopologyCornerPoint(a LIBERA_CONTEXT_ARGS);
    if (LiberaTopologyStripSegmentEmpty(chord)) return v; // #301: two points at the same place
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
    float3 direction = LiberaTopologyStripDirection(LiberaTopologyCornerPoint(LiberaTopologyStripBefore(i, first, last, closed, reach) LIBERA_CONTEXT_ARGS),
        at.xyz, LiberaTopologyCornerPoint(LiberaTopologyStripAfter(i, first, last, closed, reach) LIBERA_CONTEXT_ARGS), chord);
    float3 host = LIBERA_TRANSFORM(SimToHost, float4(at.xyz, 1.0)).xyz + translation;
    float3 tangent = LiberaTopologyStripSafeNormal(LIBERA_TRANSFORM(SimToHost, float4(direction, 0.0)).xyz, float3(1.0, 0.0, 0.0));
    // Camera.w 1: a camera position (perspective); 0: the direction toward the viewer (orthographic, #124).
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
        float3 guide = LiberaTopologyStripGuide(LiberaTopologyCornerPoint(link.x LIBERA_CONTEXT_ARGS), LiberaTopologyCornerPoint(link.y LIBERA_CONTEXT_ARGS),
            LiberaTopologyCornerPoint(link.z LIBERA_CONTEXT_ARGS), LiberaTopologyCornerPoint(link.w LIBERA_CONTEXT_ARGS), t);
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
    float3 backAt = LiberaTopologyCornerPoint(back LIBERA_CONTEXT_ARGS);
    float3 nextAt = LiberaTopologyCornerPoint(next LIBERA_CONTEXT_ARGS);
    float3 backAway = LiberaTopologyStripAway(LiberaTopologyCornerPoint(LiberaTopologyStripBefore(back, first, last, closed, backReach) LIBERA_CONTEXT_ARGS), backAt,
        LiberaTopologyCornerPoint(LiberaTopologyStripAfter(back, first, last, closed, backReach) LIBERA_CONTEXT_ARGS), at.xyz - backAt, !closed && back == first);
    float3 nextAway = LiberaTopologyStripAway(LiberaTopologyCornerPoint(LiberaTopologyStripAfter(next, first, last, closed, nextReach) LIBERA_CONTEXT_ARGS), nextAt,
        LiberaTopologyCornerPoint(LiberaTopologyStripBefore(next, first, last, closed, nextReach) LIBERA_CONTEXT_ARGS), at.xyz - nextAt, !closed && next == last);
    float held = LiberaTopologyStripHeld(halfWidth, across, along, LIBERA_TRANSFORM(SimToHost, float4(at.xyz - backAt, 0.0)).xyz, LIBERA_TRANSFORM(SimToHost, float4(backAway, 0.0)).xyz);
    held = LiberaTopologyStripHeld(held, across, along, LIBERA_TRANSFORM(SimToHost, float4(at.xyz - nextAt, 0.0)).xyz, LIBERA_TRANSFORM(SimToHost, float4(nextAway, 0.0)).xyz);
    if (slanted) held = halfWidth; // the author's own edge
    float4 corner3 = float4(host + side * (right != 0u ? held : -held), 1.0);
    // The surface normal: across the side and along the tangent, toward the reference side.
    float3 facing = LiberaTopologyStripSafeNormal(cross(side, tangent), float3(0.0, 0.0, 1.0));
    if (dot(facing, reference) < 0.0) facing = -facing;
    if (!LiberaTopologyCornerFinite(corner3) || !LiberaTopologyCornerFinite(color)) return v;
    v.position = corner3.xyz;
    v.normal = facing;
    v.color = color;
    uint edge = LiberaTopologyStripEdge(right, plane, slanted, LIBERA_TRANSFORM(SimToHost, float4(1.0, 0.0, 0.0, 0.0)).xyz,
        LIBERA_TRANSFORM(SimToHost, float4(0.0, 1.0, 0.0, 0.0)).xyz, LIBERA_TRANSFORM(SimToHost, float4(0.0, 0.0, 1.0, 0.0)).xyz);
    v.uv = float2(strip.x, LiberaTopologyStripAcross(held, halfWidth, edge));
    v.segment = a;
    v.along = float(end);
    v.valid = 1u;
    return v;
}
