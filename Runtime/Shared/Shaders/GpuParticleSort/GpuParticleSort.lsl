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

// #226 the digit of one slot for the Cells / Buckets methods (docs/design/particle-sort-methods.md). Plan: words 0-3
// method, digits, cells per axis, mode; 4-6 box min; 7-9 1 / cell size; 10 key min; 11 key scale (float bits); 16+
// the rank of each cell. A dead slot or a non-finite position or key gets the last digit (= digits).
uint LiberaGpuSortDigit(uint slot)
{
    uint digits = LIBERA_LOAD(Plan, 1u);
    LiberaSortParticle p = LIBERA_LOAD(Particles, LIBERA_CONST(ParticleBase) + slot);
    if (p.seedAlive.y == 0u) return digits;
    uint4 info = LIBERA_CONST(Info);
    uint row = slot * info.x + info.y;
    float3 position = float3(LIBERA_LOAD(Outputs, row), LIBERA_LOAD(Outputs, row + 1u), LIBERA_LOAD(Outputs, row + 2u));
    if (LIBERA_LOAD(Plan, 0u) == 1u)
    {
        uint n = LIBERA_LOAD(Plan, 2u);
        float3 boxMin = float3(asfloat(LIBERA_LOAD(Plan, 4u)), asfloat(LIBERA_LOAD(Plan, 5u)), asfloat(LIBERA_LOAD(Plan, 6u)));
        float3 inverse = float3(asfloat(LIBERA_LOAD(Plan, 7u)), asfloat(LIBERA_LOAD(Plan, 8u)), asfloat(LIBERA_LOAD(Plan, 9u)));
        float3 scaled = (position - boxMin) * inverse;
        if (!(isfinite(scaled.x) && isfinite(scaled.y) && isfinite(scaled.z))) return digits;
        float last = float(n - 1u);
        uint3 cell = uint3(clamp(floor(scaled), float3(0.0, 0.0, 0.0), float3(last, last, last)));
        return LIBERA_LOAD(Plan, 16u + cell.x + n * (cell.y + n * cell.z));
    }
    float3 d = position - LIBERA_CONST(Camera)[0].xyz;
    float key = info.z == 1u ? -dot(d, LIBERA_CONST(Camera)[1].xyz) : -dot(d, d);
    float bucket = floor((key - asfloat(LIBERA_LOAD(Plan, 10u))) * asfloat(LIBERA_LOAD(Plan, 11u)));
    if (!isfinite(bucket)) return digits;
    return uint(clamp(bucket, 0.0, float(digits - 1u)));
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
    LiberaSortParticle p = LIBERA_LOAD(Particles, LIBERA_CONST(ParticleBase) + i);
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

// #226 Cells / Buckets: a stable counting sort by digit over blocks of 256 slots, with Pass.x = the block count.
// Counts holds (digits + 1) x blocks per-block counts (then offsets), digits + 1 totals and digits + 1 bases.
// Clear also writes the table's padding past Capacity (as the Keys kernel does), so ranks >= Capacity name no slot.
void ClearMain(uint3 id)
{
    uint size = (LIBERA_LOAD(Plan, 1u) + 1u) * (LIBERA_CONST(Pass).x + 2u);
    if (id.x < size) LIBERA_STORE(Counts, id.x, 0u);
    if (id.x >= LIBERA_CONST(Capacity) && id.x < LIBERA_CONST(Info).w) LIBERA_STORE(Keys, id.x, uint2(0xffffffffu, id.x));
}

void DigitsMain(uint3 id)
{
    uint slot = id.x;
    if (slot >= LIBERA_CONST(Capacity)) return;
    uint digit = LiberaGpuSortDigit(slot);
    LIBERA_STORE(Digits, slot, digit);
    LIBERA_ATOMIC_ADD(Counts, digit * LIBERA_CONST(Pass).x + slot / 256u, 1u);
}

void OffsetsMain(uint3 id)
{
    uint digit = id.x;
    uint digits = LIBERA_LOAD(Plan, 1u);
    if (digit > digits) return;
    uint blocks = LIBERA_CONST(Pass).x;
    uint sum = 0u;
    for (uint block = 0u; block < blocks; ++block)
    {
        uint index = digit * blocks + block;
        uint count = LIBERA_LOAD(Counts, index);
        LIBERA_STORE(Counts, index, sum);
        sum += count;
    }
    LIBERA_STORE(Counts, (digits + 1u) * blocks + digit, sum);
}

void BasesMain(uint3 id)
{
    if (id.x != 0u) return;
    uint digits = LIBERA_LOAD(Plan, 1u);
    uint totals = (digits + 1u) * LIBERA_CONST(Pass).x;
    uint sum = 0u;
    for (uint digit = 0u; digit <= digits; ++digit)
    {
        uint total = LIBERA_LOAD(Counts, totals + digit);
        LIBERA_STORE(Counts, totals + digits + 1u + digit, sum);
        sum += total;
    }
}

void ScatterMain(uint3 id)
{
    uint slot = id.x;
    if (slot >= LIBERA_CONST(Capacity)) return;
    uint digits = LIBERA_LOAD(Plan, 1u);
    uint blocks = LIBERA_CONST(Pass).x;
    uint digit = LIBERA_LOAD(Digits, slot);
    uint block = slot / 256u;
    uint rank = 0u;
    for (uint other = block * 256u; other < slot; ++other)
        if (LIBERA_LOAD(Digits, other) == digit) rank += 1u;
    uint position = LIBERA_LOAD(Counts, (digits + 1u) * blocks + digits + 1u + digit) +
        LIBERA_LOAD(Counts, digit * blocks + block) + rank;
    LIBERA_STORE(Keys, position, uint2(digit, slot));
}
