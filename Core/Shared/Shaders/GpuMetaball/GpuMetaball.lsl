// GPU Metaball Renderer compute kernels: bounds reduction, Wyvill field splatting,
// and Marching Cubes iso-surface extraction. Portable Libera shader source.
struct LiberaMetaballVertex
{
    float4 position;
    float4 normal;
    float4 color;
    float4 uv0;
};

LIBERA_DECLARATIONS

uint LiberaMetaballEncodeOrdered(float v)
{
    uint u = asuint(v);
    uint mask = (u & 0x80000000u) != 0u ? 0xffffffffu : 0x80000000u;
    return u ^ mask;
}

float LiberaMetaballDecodeOrdered(uint u)
{
    uint mask = (u & 0x80000000u) != 0u ? 0x80000000u : 0xffffffffu;
    return asfloat(u ^ mask);
}

// Bounds use an order-preserving uint encoding, so one unsigned atomic min / max is exact
// and never gives up under contention.
void LiberaMetaballAtomicMin(uint index, float value)
{
    LIBERA_ATOMIC_MIN(Bounds, index, LiberaMetaballEncodeOrdered(value));
}

void LiberaMetaballAtomicMax(uint index, float value)
{
    LIBERA_ATOMIC_MAX(Bounds, index, LiberaMetaballEncodeOrdered(value));
}

// The bounds take in a particle that reaches this far along each axis.
void LiberaMetaballGrow(float3 pos, float3 reach)
{
    LiberaMetaballAtomicMin(0u, pos.x - reach.x);
    LiberaMetaballAtomicMin(1u, pos.y - reach.y);
    LiberaMetaballAtomicMin(2u, pos.z - reach.z);
    LiberaMetaballAtomicMax(3u, pos.x + reach.x);
    LiberaMetaballAtomicMax(4u, pos.y + reach.y);
    LiberaMetaballAtomicMax(5u, pos.z + reach.z);
    LIBERA_ATOMIC_ADD(Bounds, 6u, 1u);
}

float3 LiberaMetaballOutput3(uint row, uint slot)
{
    return float3(LIBERA_LOAD(Outputs, row + slot), LIBERA_LOAD(Outputs, row + slot + 1u), LIBERA_LOAD(Outputs, row + slot + 2u));
}

float4 LiberaMetaballOutput4(uint row, uint slot)
{
    return float4(LIBERA_LOAD(Outputs, row + slot), LIBERA_LOAD(Outputs, row + slot + 1u),
        LIBERA_LOAD(Outputs, row + slot + 2u), LIBERA_LOAD(Outputs, row + slot + 3u));
}

bool LiberaMetaballFinite3(float3 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

bool LiberaMetaballFinite4(float4 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z) && isfinite(v.w);
}

// The Core mesher's rule (LbMetaballMesher.cpp): only finite, positive spheres reach the grid.
bool LiberaMetaballActive(uint row, uint4 slots)
{
    float3 pos = LiberaMetaballOutput3(row, slots.x);
    float radius = LIBERA_LOAD(Outputs, row + slots.y);
    float weight = LIBERA_LOAD(Outputs, row + slots.z);
    float4 color = LiberaMetaballOutput4(row, slots.w);
    return LiberaMetaballFinite3(pos) && isfinite(radius) && isfinite(weight) && LiberaMetaballFinite4(color) &&
        radius > 0.0 && weight > 0.0;
}

// The shape of a particle (MetaballShape.lsl): fourteen floats of its row, in the order that Core checks.
LiberaMetaballShape LiberaMetaballRowShape(uint row, uint radius)
{
    uint at = row + LIBERA_CONST(ShapeSlot);
    return LiberaMetaballShapeOf(LIBERA_LOAD(Outputs, row + radius), LIBERA_LOAD(Outputs, at), LiberaMetaballOutput3(at, 1u), LIBERA_LOAD(Outputs, at + 4u),
        LiberaMetaballOutput3(at, 5u), LiberaMetaballOutput3(at, 8u), LiberaMetaballOutput3(at, 11u), LIBERA_CONST(VoxelSize));
}

// As LiberaMetaballActive. Only a Sphere needs its Radius.
bool LiberaMetaballShapeActive(uint row, uint4 slots)
{
    uint at = row + LIBERA_CONST(ShapeSlot);
    float weight = LIBERA_LOAD(Outputs, row + slots.z);
    return LiberaMetaballFinite3(LiberaMetaballOutput3(row, slots.x)) && isfinite(LIBERA_LOAD(Outputs, row + slots.y)) && isfinite(weight) && weight > 0.0 &&
        LiberaMetaballFinite4(LiberaMetaballOutput4(row, slots.w)) && LiberaMetaballFinite4(LiberaMetaballOutput4(at, 0u)) && isfinite(LIBERA_LOAD(Outputs, at + 4u)) &&
        LiberaMetaballFinite3(LiberaMetaballOutput3(at, 5u)) && LiberaMetaballFinite3(LiberaMetaballOutput3(at, 8u)) && LiberaMetaballFinite3(LiberaMetaballOutput3(at, 11u)) &&
        LiberaMetaballShapeExists(LiberaMetaballRowShape(row, slots.y));
}

// The grid keeps colour times density as signed fixed point (two's complement in its uint words): a colour can be above 1 and below 0 (#567).
float4 LiberaMetaballGridColor(uint cell, float density)
{
    return float4(
        float(int(LIBERA_LOAD(Grid, cell * 5u + 1u))),
        float(int(LIBERA_LOAD(Grid, cell * 5u + 2u))),
        float(int(LIBERA_LOAD(Grid, cell * 5u + 3u))),
        float(int(LIBERA_LOAD(Grid, cell * 5u + 4u)))) / (4096.0 * density);
}

uint LiberaMetaballDensity(float f)
{
    return uint(clamp(f * 4096.0, 0.0, 65536.0 * 4096.0));
}

uint LiberaMetaballFixed(float value)
{
    return uint(int(clamp(value * 4096.0, -65536.0 * 4096.0, 65536.0 * 4096.0)));
}

// What a particle adds at a point of the grid (its first word): the field f, and df, the same in fixed point.
void LiberaMetaballAdd(uint at, uint df, float f, float4 color)
{
    LIBERA_ATOMIC_ADD(Grid, at, df);
    LIBERA_ATOMIC_ADD(Grid, at + 1u, LiberaMetaballFixed(f * color.x));
    LIBERA_ATOMIC_ADD(Grid, at + 2u, LiberaMetaballFixed(f * color.y));
    LIBERA_ATOMIC_ADD(Grid, at + 3u, LiberaMetaballFixed(f * color.z));
    LIBERA_ATOMIC_ADD(Grid, at + 4u, LiberaMetaballFixed(f * color.w));
}

uint LiberaMetaballGridIndex(uint x, uint y, uint z, uint nx, uint ny)
{
    return x + nx * (y + ny * z);
}

float LiberaMetaballSampleDensity(int x, int y, int z, uint nx, uint ny, uint nz)
{
    uint cx = uint(clamp(x, 0, int(nx) - 1));
    uint cy = uint(clamp(y, 0, int(ny) - 1));
    uint cz = uint(clamp(z, 0, int(nz) - 1));
    uint idx = LiberaMetaballGridIndex(cx, cy, cz, nx, ny);
    return float(LIBERA_LOAD(Grid, idx * 5u)) / 4096.0;
}

float3 LiberaMetaballVertexNormal(uint x, uint y, uint z, uint nx, uint ny, uint nz)
{
    int ix = int(x);
    int iy = int(y);
    int iz = int(z);
    float gx = LiberaMetaballSampleDensity(ix - 1, iy, iz, nx, ny, nz) - LiberaMetaballSampleDensity(ix + 1, iy, iz, nx, ny, nz);
    float gy = LiberaMetaballSampleDensity(ix, iy - 1, iz, nx, ny, nz) - LiberaMetaballSampleDensity(ix, iy + 1, iz, nx, ny, nz);
    float gz = LiberaMetaballSampleDensity(ix, iy, iz - 1, nx, ny, nz) - LiberaMetaballSampleDensity(ix, iy, iz + 1, nx, ny, nz);
    float len = sqrt(gx * gx + gy * gy + gz * gz);
    return len > 1e-5 ? float3(gx / len, gy / len, gz / len) : float3(0.0, 1.0, 0.0);
}

float3 LiberaMetaballToHostPos(float3 p)
{
    float4 r0 = LIBERA_CONST(Rows)[0];
    float4 r1 = LIBERA_CONST(Rows)[1];
    float4 r2 = LIBERA_CONST(Rows)[2];
    return float3(dot(r0.xyz, p) + r0.w, dot(r1.xyz, p) + r1.w, dot(r2.xyz, p) + r2.w);
}

float3 LiberaMetaballToHostDir(float3 d)
{
    float4 r0 = LIBERA_CONST(Rows)[0];
    float4 r1 = LIBERA_CONST(Rows)[1];
    float4 r2 = LIBERA_CONST(Rows)[2];
    float3 hd = float3(dot(r0.xyz, d), dot(r1.xyz, d), dot(r2.xyz, d));
    float len = length(hd);
    return len > 1e-5 ? (hd / len) : float3(0.0, 1.0, 0.0);
}

uint3 LiberaMetaballCornerOffset(uint c)
{
    uint x = (c == 1u || c == 2u || c == 5u || c == 6u) ? 1u : 0u;
    uint y = c >= 4u ? 1u : 0u;
    uint z = (c == 2u || c == 3u || c == 6u || c == 7u) ? 1u : 0u;
    return uint3(x, y, z);
}

uint2 LiberaMetaballEdgeCorners(uint e)
{
    if (e == 0u) return uint2(0u, 1u);
    if (e == 1u) return uint2(1u, 2u);
    if (e == 2u) return uint2(2u, 3u);
    if (e == 3u) return uint2(3u, 0u);
    if (e == 4u) return uint2(4u, 5u);
    if (e == 5u) return uint2(5u, 6u);
    if (e == 6u) return uint2(6u, 7u);
    if (e == 7u) return uint2(7u, 4u);
    if (e == 8u) return uint2(0u, 4u);
    if (e == 9u) return uint2(1u, 5u);
    if (e == 10u) return uint2(2u, 6u);
    return uint2(3u, 7u);
}

LiberaMetaballVertex LiberaMetaballInterpEdge(uint3 cell, uint edge, float3 origin, float voxel, uint nx, uint ny, uint nz, float iso)
{
    uint2 corners = LiberaMetaballEdgeCorners(edge);
    uint3 ca = cell + LiberaMetaballCornerOffset(corners.x);
    uint3 cb = cell + LiberaMetaballCornerOffset(corners.y);
    uint ia = LiberaMetaballGridIndex(ca.x, ca.y, ca.z, nx, ny);
    uint ib = LiberaMetaballGridIndex(cb.x, cb.y, cb.z, nx, ny);
    float da = float(LIBERA_LOAD(Grid, ia * 5u)) / 4096.0;
    float db = float(LIBERA_LOAD(Grid, ib * 5u)) / 4096.0;
    float denom = db - da;
    float t = abs(denom) > 1e-5 ? clamp((iso - da) / denom, 0.0, 1.0) : 0.5;

    float3 pa = origin + float3(ca) * voxel;
    float3 pb = origin + float3(cb) * voxel;
    float3 pos = pa + t * (pb - pa);

    float3 na = LiberaMetaballVertexNormal(ca.x, ca.y, ca.z, nx, ny, nz);
    float3 nb = LiberaMetaballVertexNormal(cb.x, cb.y, cb.z, nx, ny, nz);
    float3 n = na + t * (nb - na);
    float nlen = length(n);
    n = nlen > 1e-5 ? (n / nlen) : float3(0.0, 1.0, 0.0);

    float4 colA = da > 1e-5 ? LiberaMetaballGridColor(ia, da) : float4(0.0, 0.0, 0.0, 1.0);
    float4 colB = db > 1e-5 ? LiberaMetaballGridColor(ib, db) : float4(0.0, 0.0, 0.0, 1.0);
    float4 col = (da > 1e-5 && db > 1e-5) ? (colA + t * (colB - colA)) : (da > 1e-5 ? colA : colB);

    LiberaMetaballVertex v;
    v.position = float4(LiberaMetaballToHostPos(pos), 1.0);
    v.normal = float4(LiberaMetaballToHostDir(n), 0.0);
    v.color = col;
    v.uv0 = float4(pos.x, pos.z, 0.0, 0.0);
    return v;
}

LIBERA_KERNELS

void ClearMain(uint3 id)
{
    if (id.x != 0u) return;
    LIBERA_STORE(Bounds, 0u, 0xffffffffu);
    LIBERA_STORE(Bounds, 1u, 0xffffffffu);
    LIBERA_STORE(Bounds, 2u, 0xffffffffu);
    for (uint i = 3u; i < 16u; ++i) LIBERA_STORE(Bounds, i, 0u);
    LIBERA_STORE(DrawArgs, 0u, 0u);
    LIBERA_STORE(DrawArgs, 1u, 1u);
    LIBERA_STORE(DrawArgs, 2u, 0u);
    LIBERA_STORE(DrawArgs, 3u, 0u);
}

void ReduceBoundsMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity)) return;
    LiberaParticle p = LIBERA_LOAD(Particles, LIBERA_CONST(ParticleBase) + i);
    if (!LiberaParticleGetAlive(p)) return;
    uint row = i * LIBERA_CONST(OutputStride);
    uint4 slots = LIBERA_CONST(Slots);
    if (!LiberaMetaballActive(row, slots)) return;
    float3 pos = LiberaMetaballOutput3(row, slots.x);
    float radius = LIBERA_LOAD(Outputs, row + slots.y);

    LiberaMetaballGrow(pos, float3(radius, radius, radius));
}

void FinalizeBoundsMain(uint3 id)
{
    if (id.x != 0u) return;
    if (LIBERA_LOAD(Bounds, 6u) == 0u)
    {
        LIBERA_STORE(Bounds, 8u, 0u);
        LIBERA_STORE(Bounds, 9u, 0u);
        LIBERA_STORE(Bounds, 10u, 0u);
        return;
    }
    uint maxRes = clamp(LIBERA_CONST(MaxGridResolution), 8u, 96u);
    float voxel = max(LIBERA_CONST(VoxelSize), 0.005);
    float3 minP = float3(
        LiberaMetaballDecodeOrdered(LIBERA_LOAD(Bounds, 0u)),
        LiberaMetaballDecodeOrdered(LIBERA_LOAD(Bounds, 1u)),
        LiberaMetaballDecodeOrdered(LIBERA_LOAD(Bounds, 2u))) - voxel;
    float3 maxP = float3(
        LiberaMetaballDecodeOrdered(LIBERA_LOAD(Bounds, 3u)),
        LiberaMetaballDecodeOrdered(LIBERA_LOAD(Bounds, 4u)),
        LiberaMetaballDecodeOrdered(LIBERA_LOAD(Bounds, 5u))) + voxel;
    float3 span = maxP - minP;
    float maxSpan = max(span.x, max(span.y, span.z));
    float minVoxel = maxSpan / float(maxRes - 1u);
    if (minVoxel > voxel) voxel = minVoxel;

    uint nx = clamp(uint(ceil(span.x / voxel)) + 1u, 2u, maxRes);
    uint ny = clamp(uint(ceil(span.y / voxel)) + 1u, 2u, maxRes);
    uint nz = clamp(uint(ceil(span.z / voxel)) + 1u, 2u, maxRes);
    LIBERA_STORE(Bounds, 7u, asuint(voxel));
    LIBERA_STORE(Bounds, 8u, nx);
    LIBERA_STORE(Bounds, 9u, ny);
    LIBERA_STORE(Bounds, 10u, nz);
    LIBERA_STORE(Bounds, 11u, asuint(minP.x));
    LIBERA_STORE(Bounds, 12u, asuint(minP.y));
    LIBERA_STORE(Bounds, 13u, asuint(minP.z));
}

// One thread per grid cell (its five words): at the 96^3 maximum this is 13824 groups of 64, inside
// every API's 65535 groups-per-dimension limit (one thread per word would need 69120).
void ClearGridMain(uint3 id)
{
    uint nx = LIBERA_LOAD(Bounds, 8u);
    uint ny = LIBERA_LOAD(Bounds, 9u);
    uint nz = LIBERA_LOAD(Bounds, 10u);
    if (id.x >= nx * ny * nz) return;
    uint base = id.x * 5u;
    LIBERA_STORE(Grid, base, 0u);
    LIBERA_STORE(Grid, base + 1u, 0u);
    LIBERA_STORE(Grid, base + 2u, 0u);
    LIBERA_STORE(Grid, base + 3u, 0u);
    LIBERA_STORE(Grid, base + 4u, 0u);
}

void SplatMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity)) return;
    uint nx = LIBERA_LOAD(Bounds, 8u);
    uint ny = LIBERA_LOAD(Bounds, 9u);
    uint nz = LIBERA_LOAD(Bounds, 10u);
    if (nx < 2u || ny < 2u || nz < 2u) return;

    LiberaParticle p = LIBERA_LOAD(Particles, LIBERA_CONST(ParticleBase) + i);
    if (!LiberaParticleGetAlive(p)) return;
    uint row = i * LIBERA_CONST(OutputStride);
    uint4 slots = LIBERA_CONST(Slots);
    if (!LiberaMetaballActive(row, slots)) return;
    float3 pos = LiberaMetaballOutput3(row, slots.x);
    float radius = LIBERA_LOAD(Outputs, row + slots.y);
    float weight = LIBERA_LOAD(Outputs, row + slots.z);

    float4 color = LiberaMetaballOutput4(row, slots.w);
    float voxel = asfloat(LIBERA_LOAD(Bounds, 7u));
    float3 origin = float3(
        asfloat(LIBERA_LOAD(Bounds, 11u)),
        asfloat(LIBERA_LOAD(Bounds, 12u)),
        asfloat(LIBERA_LOAD(Bounds, 13u)));
    float invR2 = 1.0 / (radius * radius);

    int x0 = max(0, int(floor((pos.x - radius - origin.x) / voxel)));
    int y0 = max(0, int(floor((pos.y - radius - origin.y) / voxel)));
    int z0 = max(0, int(floor((pos.z - radius - origin.z) / voxel)));
    int x1 = min(int(nx) - 1, int(ceil((pos.x + radius - origin.x) / voxel)));
    int y1 = min(int(ny) - 1, int(ceil((pos.y + radius - origin.y) / voxel)));
    int z1 = min(int(nz) - 1, int(ceil((pos.z + radius - origin.z) / voxel)));

    for (int z = z0; z <= z1; ++z)
    {
        float pz = origin.z + float(z) * voxel - pos.z;
        for (int y = y0; y <= y1; ++y)
        {
            float py = origin.y + float(y) * voxel - pos.y;
            for (int x = x0; x <= x1; ++x)
            {
                float px = origin.x + float(x) * voxel - pos.x;
                float d2 = (px * px + py * py + pz * pz) * invR2;
                if (d2 >= 1.0) continue;
                float q = 1.0 - d2;
                float f = weight * q * q * q;
                uint df = LiberaMetaballDensity(f);
                if (df == 0u) continue;
                LiberaMetaballAdd(LiberaMetaballGridIndex(uint(x), uint(y), uint(z), nx, ny) * 5u, df, f, color);
            }
        }
    }
}

void MarchMain(uint3 id)
{
    uint nx = LIBERA_LOAD(Bounds, 8u);
    uint ny = LIBERA_LOAD(Bounds, 9u);
    uint nz = LIBERA_LOAD(Bounds, 10u);
    if (nx < 2u || ny < 2u || nz < 2u) return;
    if (id.x >= nx - 1u || id.y >= ny - 1u || id.z >= nz - 1u) return;

    float iso = LIBERA_CONST(IsoLevel);
    uint cubeIndex = 0u;
    for (uint c = 0u; c < 8u; ++c)
    {
        uint3 co = id + LiberaMetaballCornerOffset(c);
        uint idx = LiberaMetaballGridIndex(co.x, co.y, co.z, nx, ny);
        float val = float(LIBERA_LOAD(Grid, idx * 5u)) / 4096.0;
        if (val >= iso) cubeIndex |= (1u << c);
    }
    if (cubeIndex == 0u || cubeIndex == 255u) return;

    float voxel = asfloat(LIBERA_LOAD(Bounds, 7u));
    float3 origin = float3(
        asfloat(LIBERA_LOAD(Bounds, 11u)),
        asfloat(LIBERA_LOAD(Bounds, 12u)),
        asfloat(LIBERA_LOAD(Bounds, 13u)));

    uint triBase = cubeIndex * 16u;
    for (uint t = 0u; t < 15u; t += 3u)
    {
        int e0 = LIBERA_LOAD(TriTable, triBase + t);
        if (e0 < 0) break;
        int e1 = LIBERA_LOAD(TriTable, triBase + t + 1u);
        int e2 = LIBERA_LOAD(TriTable, triBase + t + 2u);
        // MaxVertices is a multiple of 3, so a triangle either fits whole or starts past the end;
        // FinalizeDraw clamps the reserved count back to what was written.
        uint dst = LIBERA_ATOMIC_ADD(DrawArgs, 0u, 3u);
        if (dst + 3u > LIBERA_CONST(MaxVertices)) break;
        LIBERA_STORE(Vertices, dst, LiberaMetaballInterpEdge(id, uint(e0), origin, voxel, nx, ny, nz, iso));
        LIBERA_STORE(Vertices, dst + 1u, LiberaMetaballInterpEdge(id, uint(e1), origin, voxel, nx, ny, nz, iso));
        LIBERA_STORE(Vertices, dst + 2u, LiberaMetaballInterpEdge(id, uint(e2), origin, voxel, nx, ny, nz, iso));
    }
}

// Runs after March: the vertex count every thread reserved may exceed MaxVertices (a full surface
// keeps reserving); clamp it to the whole triangles that were written.
void FinalizeDrawMain(uint3 id)
{
    if (id.x != 0u) return;
    uint written = LIBERA_CONST(MaxVertices) - LIBERA_CONST(MaxVertices) % 3u;
    uint reserved = LIBERA_LOAD(DrawArgs, 0u);
    LIBERA_STORE(DrawArgs, 0u, min(reserved, written));
}

// In place of ReduceBounds and Splat when the rows have shapes, so that balls pay nothing for them.
void ReduceShapeBoundsMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity)) return;
    LiberaParticle p = LIBERA_LOAD(Particles, LIBERA_CONST(ParticleBase) + i);
    if (!LiberaParticleGetAlive(p)) return;
    uint row = i * LIBERA_CONST(OutputStride);
    uint4 slots = LIBERA_CONST(Slots);
    if (!LiberaMetaballShapeActive(row, slots)) return;
    LiberaMetaballGrow(LiberaMetaballOutput3(row, slots.x), LiberaMetaballShapeReach(LiberaMetaballRowShape(row, slots.y)));
}

void SplatShapesMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity)) return;
    uint nx = LIBERA_LOAD(Bounds, 8u);
    uint ny = LIBERA_LOAD(Bounds, 9u);
    uint nz = LIBERA_LOAD(Bounds, 10u);
    if (nx < 2u || ny < 2u || nz < 2u) return;

    LiberaParticle p = LIBERA_LOAD(Particles, LIBERA_CONST(ParticleBase) + i);
    if (!LiberaParticleGetAlive(p)) return;
    uint row = i * LIBERA_CONST(OutputStride);
    uint4 slots = LIBERA_CONST(Slots);
    if (!LiberaMetaballShapeActive(row, slots)) return;
    LiberaMetaballShape shape = LiberaMetaballRowShape(row, slots.y);
    float3 reach = LiberaMetaballShapeReach(shape);
    float weight = LIBERA_LOAD(Outputs, row + slots.z);
    float4 color = LiberaMetaballOutput4(row, slots.w);
    float core = LIBERA_CONST(ShapeCore);
    float voxel = asfloat(LIBERA_LOAD(Bounds, 7u));
    // The grid's first point from the middle of the shape.
    float3 from = float3(
        asfloat(LIBERA_LOAD(Bounds, 11u)),
        asfloat(LIBERA_LOAD(Bounds, 12u)),
        asfloat(LIBERA_LOAD(Bounds, 13u))) - LiberaMetaballOutput3(row, slots.x);
    int3 first = max(int3(floor((-reach - from) / voxel)), int3(0, 0, 0));
    int3 last = min(int3(ceil((reach - from) / voxel)), int3(int(nx) - 1, int(ny) - 1, int(nz) - 1));
    for (int z = first.z; z <= last.z; ++z)
        for (int y = first.y; y <= last.y; ++y)
            for (int x = first.x; x <= last.x; ++x)
            {
                float f = weight * LiberaMetaballShapeField(shape, from + float3(float(x), float(y), float(z)) * voxel, core);
                uint df = LiberaMetaballDensity(f);
                if (df == 0u) continue;
                LiberaMetaballAdd(LiberaMetaballGridIndex(uint(x), uint(y), uint(z), nx, ny) * 5u, df, f, color);
            }
}
