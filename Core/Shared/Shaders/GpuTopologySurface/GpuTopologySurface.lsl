// #181: the strips GpuTopology built (#82 W6-2), expanded once per frame into triangles for a GPU Ribbon Renderer that
// has a material: one thread per quad (segment, plane), six vertices in the GPU metaball surface's layout,
// so the engines draw them with that material like a metaball surface. A corner is GpuTopologyStripCorner's; a quad that is not
// drawn collapses to one point. Portable Libera shader source: see docs/design/shader-sdk.md.
struct LiberaTopologySurfaceVertex
{
    float4 position;
    float4 normal;
    float4 color;
    float4 uv0;
};

LIBERA_DECLARATIONS

// One corner of the quad; valid is cleared when the quad is not drawn.
LiberaTopologySurfaceVertex LiberaTopologySurfaceCorner(uint quad, uint corner, inout bool valid)
{
    LiberaTopologyCorner at = LiberaTopologyCornerAt(quad * 6u + corner, float3(0.0, 0.0, 0.0));
    if (at.valid == 0u) valid = false;
    LiberaTopologySurfaceVertex v;
    v.position = float4(at.position, 1.0);
    v.normal = float4(at.normal, 0.0);
    v.color = at.color;
    v.uv0 = float4(at.uv, float(at.segment), at.along); // #341: z, w for the particle values of a Procedural Material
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
