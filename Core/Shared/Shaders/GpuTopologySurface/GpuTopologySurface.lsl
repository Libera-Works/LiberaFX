// #181: the strips GpuTopology built (#82 W6-2), expanded once per frame into triangles for a GPU Ribbon Renderer that
// has a material: one thread per quad (segment, plane, smoothing step), six vertices in the GPU metaball surface's layout,
// so the engines draw them with that material like a metaball surface. The geometry matches GpuTopologyDraw's: the strip
// faces the camera (or a fixed up), u runs along it, v across (0 left, 1 right), a cross ribbon adds a second plane,
// smoothing evaluates Catmull-Rom and a point's Render Graph Normal (#128) replaces the facing reference. A quad that is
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
    uint steps = max(LIBERA_CONST(Subdivisions), 1u);
    uint segment;
    uint plane;
    uint smoothing;
    uint end;
    uint right;
    LiberaTopologyStripCorner(quad * 6u + corner, max(LIBERA_CONST(Planes), 1u), steps, segment, plane, smoothing, end, right);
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
    float4 strip = LIBERA_LOAD(Points, a * 3u + 2u);
    uint first = LiberaTopologyStripFirst(strip);
    uint last = asuint(strip.w);
    bool closed = LiberaTopologyStripClosed(strip);
    if (a < first || a >= last)
    {
        valid = false;
        return v;
    }
    uint b = a + 1u;
    if (LiberaTopologyStripSegmentEmpty(LiberaTopologySurfacePosition(a), LiberaTopologySurfacePosition(b)))
    {
        valid = false; // #301: two points at the same place
        return v;
    }
    float t = LiberaTopologyStripPlace(smoothing, end, steps);
    float3 derivative;
    float3 p0 = LiberaTopologySurfacePosition(LiberaTopologyStripBefore(a, first, last, closed));
    float3 p1 = LiberaTopologySurfacePosition(a);
    float3 p2 = LiberaTopologySurfacePosition(b);
    float3 p3 = LiberaTopologySurfacePosition(LiberaTopologyStripAfter(b, first, last, closed));
    float3 position = LiberaTopologyStripCurve(p0, p1, p2, p3, t, derivative);
    float4 pointA = LIBERA_LOAD(Points, a * 3u);
    float4 pointB = LIBERA_LOAD(Points, b * 3u);
    float width = LiberaTopologyStripBetween(pointA.w, pointB.w, t);
    float4 color = lerp(LIBERA_LOAD(Points, a * 3u + 1u), LIBERA_LOAD(Points, b * 3u + 1u), t);
    float u = lerp(strip.x, LIBERA_LOAD(Points, b * 3u + 2u).x, t);
    float3 host = LIBERA_TRANSFORM(SimToHost, float4(position, 1.0)).xyz;
    float3 tangent = LiberaTopologyStripSafeNormal(LIBERA_TRANSFORM(SimToHost, float4(derivative, 0.0)).xyz, float3(1.0, 0.0, 0.0));
    // Camera.w 1: a camera position (perspective); 0: the direction toward the viewer (orthographic, #124).
    float3 reference = LIBERA_CONST(Facing) != 0u ? LIBERA_CONST(Camera).xyz - host * LIBERA_CONST(Camera).w
        : LIBERA_TRANSFORM(SimToHost, float4(LIBERA_CONST(Up).xyz, 0.0)).xyz;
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
    float4 corner3 = float4(host + side * (right != 0u ? halfWidth : -halfWidth), 1.0);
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
    // #341: z, w the segment's first point and the place along it, for the particle values of a Procedural Material.
    v.uv0 = float4(u, float(right), float(a), t);
    return v;
}

LIBERA_KERNELS

void ExpandMain(uint3 id)
{
    uint maxVertices = LIBERA_CONST(MaxVertices) - LIBERA_CONST(MaxVertices) % 6u;
    uint quads = min(LIBERA_LOAD(Counters, 1u), LIBERA_CONST(SegmentCapacity)) * max(LIBERA_CONST(Planes), 1u) *
        max(LIBERA_CONST(Subdivisions), 1u);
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
