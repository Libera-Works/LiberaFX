// Particle Field (#120, docs/design/field-kinds.md §10.6): gathers one GPU particle system into a Particle Field's
// grid. Every live particle adds itself to the 8 cells around it with trilinear (cloud-in-cell) weights as
// fixed-point integers; integer atomics make the sums independent of the order threads run in. The arithmetic is
// liberafx::particle_field::scatter (Runtime/include/liberafx/LbParticleField.h) line by line, so the CPU and the GPU
// fill the same grid from the same grid coordinates. Portable Libera shader source: see docs/design/shader-sdk.md.
struct LiberaGatherParticle
{
    float4 positionAge;
    float4 velocityLifetime;
    float4 color;
    float4 sizeRotation;
    uint4 seedAlive;
};

LIBERA_DECLARATIONS

float LiberaGpuFieldGatherLane(float value)
{
    return isfinite(value) ? clamp(value, -511.0, 511.0) : 0.0;
}

void LiberaGpuFieldGatherScatter(float3 g, float3 value, bool hasValue)
{
    uint4 dims = LIBERA_CONST(Dims);
    if (!(g.x >= -1.0 && g.y >= -1.0 && g.z >= -1.0 && g.x <= float(dims.x) + 1.0 && g.y <= float(dims.y) + 1.0 &&
          g.z <= float(dims.z) + 1.0))
        return;
    float3 u = g - 0.5;
    float3 b = floor(u);
    float3 f = u - b;
    int bx = int(b.x);
    int by = int(b.y);
    int bz = int(b.z);
    float vx = LiberaGpuFieldGatherLane(value.x);
    float vy = LiberaGpuFieldGatherLane(value.y);
    float vz = LiberaGpuFieldGatherLane(value.z);
    LIBERA_LOOP for (uint corner = 0u; corner < 8u; ++corner)
    {
        uint hx = corner & 1u;
        uint hy = (corner >> 1u) & 1u;
        uint hz = (corner >> 2u) & 1u;
        int cx = bx + int(hx);
        int cy = by + int(hy);
        int cz = bz + int(hz);
        if (cx < 0 || cy < 0 || cz < 0 || cx >= int(dims.x) || cy >= int(dims.y) || cz >= int(dims.z)) continue;
        float wx = hx == 1u ? f.x : 1.0 - f.x;
        float wy = hy == 1u ? f.y : 1.0 - f.y;
        float wz = hz == 1u ? f.z : 1.0 - f.z;
        float w = wx * wy * wz;
        uint weight = uint(floor(w * 32768.0 + 0.5));
        if (weight == 0u) continue;
        uint at = (uint(cx) + dims.x * (uint(cy) + dims.y * uint(cz))) * 4u;
        LIBERA_ATOMIC_ADD(Cells, at, weight);
        if (hasValue)
        {
            LIBERA_ATOMIC_ADD(Cells, at + 1u, uint(int(floor(vx * w * 64.0 + 0.5))));
            LIBERA_ATOMIC_ADD(Cells, at + 2u, uint(int(floor(vy * w * 64.0 + 0.5))));
            LIBERA_ATOMIC_ADD(Cells, at + 3u, uint(int(floor(vz * w * 64.0 + 0.5))));
        }
    }
}

LIBERA_KERNELS

void ClearMain(uint3 id)
{
    uint word = id.x;
    if (word >= LIBERA_CONST(Dims).w * 4u) return;
    LIBERA_STORE(Cells, word, 0u);
}

void GatherMain(uint3 id)
{
    uint slot = id.x;
    if (slot >= LIBERA_CONST(Source).x) return;
    LiberaGatherParticle p = LIBERA_LOAD(Particles, slot);
    if (p.seedAlive.y == 0u) return;
    float3 position = p.positionAge.xyz;
    if (!(isfinite(position.x) && isfinite(position.y) && isfinite(position.z))) return;
    float4 h = float4(position, 1.0);
    float3 g = float3(dot(LIBERA_CONST(GridRow0), h), dot(LIBERA_CONST(GridRow1), h), dot(LIBERA_CONST(GridRow2), h));
    uint channel = LIBERA_CONST(Source).y;
    float3 value = float3(0.0, 0.0, 0.0);
    if (channel == 1u)
    {
        // Effect-world velocity: the Draw Matrix's linear part = the grid rows times the cell size.
        float3 v = p.velocityLifetime.xyz;
        float cell = LIBERA_CONST(Scale).x;
        value = float3(dot(LIBERA_CONST(GridRow0).xyz, v), dot(LIBERA_CONST(GridRow1).xyz, v), dot(LIBERA_CONST(GridRow2).xyz, v)) * cell;
    }
    else if (channel == 2u)
    {
        uint4 words = LIBERA_CONST(Layout);
        uint base = slot * words.x + words.y;
        value.x = asfloat(LIBERA_LOAD(CustomData, base));
        if (words.z > 1u) value.y = asfloat(LIBERA_LOAD(CustomData, base + 1u));
        if (words.z > 2u) value.z = asfloat(LIBERA_LOAD(CustomData, base + 2u));
    }
    LiberaGpuFieldGatherScatter(g, value, channel != 0u);
}
