// #181: the strips GpuTopology built (#82 W6-2), expanded once per frame into triangles for a GPU Ribbon Renderer that
// has a material: one thread per quad (segment, plane), six vertices in the GPU metaball surface's layout,
// so the engines draw them with that material like a metaball surface. The geometry matches GpuTopologyDraw's: the strip
// faces the camera (or a fixed up), u runs along it, v across (0 left, 1 right), a cross ribbon adds a second plane,
// and a point's Render Graph Normal (#128) replaces the facing reference. A quad that is
// not drawn (past the built segments, dropped by the Filter, not finite) collapses to one point.
// Portable Libera shader source: see docs/design/shader-sdk.md. The strip math is GpuTopologyStrip's.
struct LiberaTopologySurfaceVertex
{
    float4 position;
    float4 normal;
    float4 color;
    float4 uv0;
};

LIBERA_DECLARATIONS

float3 LiberaTopologySurfacePosition(uint pointIndex)
{
    return LIBERA_LOAD(Points, pointIndex * 3u).xyz;
}

bool LiberaTopologySurfaceFinite(float4 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z) && isfinite(v.w);
}

// One corner of the quad; valid is cleared when the quad is not drawn.
LiberaTopologySurfaceVertex LiberaTopologySurfaceCorner(uint quad, uint corner, inout bool valid)
{
    LiberaTopologySurfaceVertex v;
    v.position = float4(0.0, 0.0, 0.0, 1.0);
    v.normal = float4(0.0, 0.0, 1.0, 0.0);
    v.color = float4(0.0, 0.0, 0.0, 0.0);
    v.uv0 = float4(0.0, 0.0, 0.0, 0.0);
    uint segment;
    uint plane;
    uint end;
    uint right;
    LiberaTopologyStripCorner(quad * 6u + corner, max(LIBERA_CONST(Planes), 1u), segment, plane, end, right);
    if (segment >= min(LIBERA_LOAD(Counters, 1u), LIBERA_CONST(SegmentCapacity)))
    {
        valid = false;
        return v;
    }
    uint a = LIBERA_LOAD(Segments, segment);
    if (a == 0xffffffffu)
    {
        valid = false; // a segment the Filter dropped
        return v;
    }
    uint i = a + end; // the corner's point
    float4 strip = LIBERA_LOAD(Points, i * 3u + 2u);
    uint first = LiberaTopologyStripFirst(strip);
    uint last = asuint(strip.w);
    bool closed = LiberaTopologyStripClosed(strip);
    if (a < first || a >= last)
    {
        valid = false;
        return v;
    }
    float3 chord = LiberaTopologySurfacePosition(a + 1u) - LiberaTopologySurfacePosition(a);
    if (LiberaTopologyStripSegmentEmpty(chord))
    {
        valid = false; // #301: two points at the same place
        return v;
    }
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
    float3 direction = LiberaTopologyStripDirection(LiberaTopologySurfacePosition(LiberaTopologyStripBefore(i, first, last, closed, reach)),
        at.xyz, LiberaTopologySurfacePosition(LiberaTopologyStripAfter(i, first, last, closed, reach)), chord);
    float3 host = LIBERA_TRANSFORM(SimToHost, float4(at.xyz, 1.0)).xyz;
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
        float3 guide = LiberaTopologyStripGuide(LiberaTopologySurfacePosition(link.x), LiberaTopologySurfacePosition(link.y),
            LiberaTopologySurfacePosition(link.z), LiberaTopologySurfacePosition(link.w), t);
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
    float3 backAt = LiberaTopologySurfacePosition(back);
    float3 nextAt = LiberaTopologySurfacePosition(next);
    float3 backAway = LiberaTopologyStripAway(LiberaTopologySurfacePosition(LiberaTopologyStripBefore(back, first, last, closed, backReach)), backAt,
        LiberaTopologySurfacePosition(LiberaTopologyStripAfter(back, first, last, closed, backReach)), at.xyz - backAt, !closed && back == first);
    float3 nextAway = LiberaTopologyStripAway(LiberaTopologySurfacePosition(LiberaTopologyStripAfter(next, first, last, closed, nextReach)), nextAt,
        LiberaTopologySurfacePosition(LiberaTopologyStripBefore(next, first, last, closed, nextReach)), at.xyz - nextAt, !closed && next == last);
    float held = LiberaTopologyStripHeld(halfWidth, across, along, LIBERA_TRANSFORM(SimToHost, float4(at.xyz - backAt, 0.0)).xyz, LIBERA_TRANSFORM(SimToHost, float4(backAway, 0.0)).xyz);
    held = LiberaTopologyStripHeld(held, across, along, LIBERA_TRANSFORM(SimToHost, float4(at.xyz - nextAt, 0.0)).xyz, LIBERA_TRANSFORM(SimToHost, float4(nextAway, 0.0)).xyz);
    if (slanted) held = halfWidth; // the author's own edge
    float4 corner3 = float4(host + side * (right != 0u ? held : -held), 1.0);
    // The surface normal: across the side and along the tangent, toward the reference side.
    float3 facing = LiberaTopologyStripSafeNormal(cross(side, tangent), float3(0.0, 0.0, 1.0));
    if (dot(facing, reference) < 0.0) facing = -facing;
    if (!LiberaTopologySurfaceFinite(corner3) || !LiberaTopologySurfaceFinite(color))
    {
        valid = false;
        return v;
    }
    v.position = corner3;
    v.normal = float4(facing, 0.0);
    v.color = color;
    uint edge = LiberaTopologyStripEdge(right, plane, slanted, LIBERA_TRANSFORM(SimToHost, float4(1.0, 0.0, 0.0, 0.0)).xyz,
        LIBERA_TRANSFORM(SimToHost, float4(0.0, 1.0, 0.0, 0.0)).xyz, LIBERA_TRANSFORM(SimToHost, float4(0.0, 0.0, 1.0, 0.0)).xyz);
    // #341: z, w the segment's first point and the place along it, for the particle values of a Procedural Material.
    v.uv0 = float4(strip.x, LiberaTopologyStripAcross(held, halfWidth, edge), float(a), float(end));
    return v;
}

LIBERA_KERNELS

void ExpandMain(uint3 id)
{
    uint maxVertices = LIBERA_CONST(MaxVertices) - LIBERA_CONST(MaxVertices) % 6u;
    uint quads = min(LIBERA_LOAD(Counters, 1u), LIBERA_CONST(SegmentCapacity)) * max(LIBERA_CONST(Planes), 1u);
    if (id.x == 0u)
    {
        LIBERA_STORE(DrawArgs, 0u, min(quads * 6u, maxVertices));
        LIBERA_STORE(DrawArgs, 1u, 1u);
        LIBERA_STORE(DrawArgs, 2u, 0u);
        LIBERA_STORE(DrawArgs, 3u, 0u);
    }
    uint quad = id.x;
    if (quad >= quads || quad * 6u + 6u > maxVertices) return;
    bool valid = true;
    LiberaTopologySurfaceVertex c0 = LiberaTopologySurfaceCorner(quad, 0u, valid);
    LiberaTopologySurfaceVertex c1 = LiberaTopologySurfaceCorner(quad, 1u, valid);
    LiberaTopologySurfaceVertex c2 = LiberaTopologySurfaceCorner(quad, 2u, valid);
    LiberaTopologySurfaceVertex c5 = LiberaTopologySurfaceCorner(quad, 5u, valid);
    if (!valid)
    {
        // Not drawn: six coincident vertices (zero-area triangles).
        c0.position = float4(0.0, 0.0, 0.0, 1.0);
        c0.color = float4(0.0, 0.0, 0.0, 0.0);
        c1 = c0;
        c2 = c0;
        c5 = c0;
    }
    // Corners as LiberaTopologyStripCorner orders them: A-left, A-right, B-left, B-left, A-right, B-right.
    uint base = quad * 6u;
    LIBERA_STORE(Vertices, base, c0);
    LIBERA_STORE(Vertices, base + 1u, c1);
    LIBERA_STORE(Vertices, base + 2u, c2);
    LIBERA_STORE(Vertices, base + 3u, c2);
    LIBERA_STORE(Vertices, base + 4u, c1);
    LIBERA_STORE(Vertices, base + 5u, c5);
}
