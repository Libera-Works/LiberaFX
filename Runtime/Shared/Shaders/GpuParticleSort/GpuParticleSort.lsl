// #168 per-particle sort of a GPU renderer (docs/design/particle-sort.md), the GPU side of liberafx/LbParticleSort.h:
// View Depth dot(position - camera, forward) and Distance |position - camera|^2 farthest first, Oldest First larger
// age first, Youngest First smaller age first. Keys are binary32 mapped to unsigned bits that sort in float order;
// a non-finite key, a dead slot and the padding past Capacity sort last. Equal keys keep ascending slot index.
// Portable Libera shader source: see docs/design/shader-sdk.md.
struct LiberaSortParticle
{
    float4 positionAge;
    float4 velocityLifetime;
    float4 color;
    float4 sizeRotation;
    uint4 seedAlive;
};

LIBERA_DECLARATIONS

// Float bits that compare as unsigned in the float's order (negative values flipped, positive given the sign bit).
uint LiberaGpuSortBits(float value)
{
    uint bits = asuint(value);
    return (bits & 0x80000000u) != 0u ? ~bits : bits | 0x80000000u;
}

bool LiberaGpuSortBefore(uint2 a, uint2 b)
{
    return a.x < b.x || (a.x == b.x && a.y < b.y);
}

LIBERA_KERNELS

void KeysMain(uint3 id)
{
    uint i = id.x;
    uint4 info = LIBERA_CONST(Info);
    if (i >= info.w) return;
    uint last = 0xffffffffu;
    if (i >= LIBERA_CONST(Capacity))
    {
        LIBERA_STORE(Keys, i, uint2(last, i));
        return;
    }
    LiberaSortParticle p = LIBERA_LOAD(Particles, i);
    if (p.seedAlive.y == 0u)
    {
        LIBERA_STORE(Keys, i, uint2(last, i));
        return;
    }
    float key = 0.0;
    if (info.z == 1u || info.z == 2u)
    {
        uint row = i * info.x + info.y;
        float3 position = float3(LIBERA_LOAD(Outputs, row), LIBERA_LOAD(Outputs, row + 1u), LIBERA_LOAD(Outputs, row + 2u));
        float3 d = position - LIBERA_CONST(Camera)[0].xyz;
        key = info.z == 1u ? -dot(d, LIBERA_CONST(Camera)[1].xyz) : -dot(d, d);
    }
    else if (info.z == 3u) key = -p.positionAge.w;
    else if (info.z == 4u) key = p.positionAge.w;
    bool finite = (asuint(key) & 0x7f800000u) != 0x7f800000u;
    // A finite key never reaches 0xffffffff (that is NaN's pattern), so live slots stay before dead ones.
    LIBERA_STORE(Keys, i, uint2(finite ? LiberaGpuSortBits(key) : 0xff800000u, i));
}

void StepMain(uint3 id)
{
    uint i = id.x;
    uint4 info = LIBERA_CONST(Info);
    uint4 step = LIBERA_CONST(Pass);
    if (i >= info.w) return;
    uint partner = i ^ step.x;
    if (partner <= i) return;
    uint2 a = LIBERA_LOAD(Keys, i);
    uint2 b = LIBERA_LOAD(Keys, partner);
    bool ascending = (i & step.y) == 0u;
    if (ascending == LiberaGpuSortBefore(b, a))
    {
        LIBERA_STORE(Keys, i, b);
        LIBERA_STORE(Keys, partner, a);
    }
}
