// Custom Topology on GPU particles (custom-topology-plan): the GPU twin of
// Core/Source/Renderer/Ribbon/LbRibbonTopologyCustom.cpp. Index is the birth rank among the live particles
// (0 the oldest: the largest age, ties by slot), so the rule graph sees the same points as on
// CPU particles. Rank and the Nearest Point search scan every slot (the host limits the capacity).
// Portable Libera shader source: see docs/design/shader-sdk.md.

LIBERA_DECLARATIONS

LIBERA_KERNELS

// #92: a particle as the rule sees it: position (and velocity) in effect world through PointRows.
LiberaParticle LiberaCustomPlace(LiberaParticle p)
{
    float4 position = float4(LiberaParticleGetPosition(p), 1.0);
    float4 velocity = float4(LiberaParticleGetVelocity(p), 0.0);
    LiberaParticleSetPosition(p, float3(dot(LIBERA_CONST(PointRows)[0], position), dot(LIBERA_CONST(PointRows)[1], position),
        dot(LIBERA_CONST(PointRows)[2], position)));
    LiberaParticleSetVelocity(p, float3(dot(LIBERA_CONST(PointRows)[0], velocity), dot(LIBERA_CONST(PointRows)[1], velocity),
        dot(LIBERA_CONST(PointRows)[2], velocity)));
    return p;
}

LiberaParticle LiberaCustomLoad(uint slot)
{
    return LiberaCustomPlace(LIBERA_LOAD(Particles, slot));
}

// #277: the particle as a built point shows it (gpu-topology's Drawn); ranks, rule outputs and links use the last step.
LiberaParticle LiberaCustomDrawn(uint slot)
{
    return LiberaCustomPlace(LIBERA_LOAD(Drawn, slot));
}

bool LiberaCustomAlive(uint slot)
{
    if (slot >= LIBERA_CONST(Capacity)) return false;
    LiberaParticle p = LiberaCustomLoad(slot);
    return LiberaParticleGetAlive(p) && LiberaGpuFiniteParticle(p);
}

uint LiberaCustomRank(uint slot) { return LIBERA_LOAD(Ranks, slot); }
uint LiberaCustomCount() { return LIBERA_LOAD(Ranks, 2u * LIBERA_CONST(Capacity)); }

void RankMain(uint3 id)
{
    uint i = id.x;
    uint capacity = LIBERA_CONST(Capacity);
    if (i >= capacity) return;
    if (!LiberaCustomAlive(i))
    {
        LIBERA_STORE(Ranks, i, 0xffffffffu);
        return;
    }
    float age = LiberaParticleGetAge(LiberaCustomLoad(i));
    uint rank = 0u;
    uint count = 0u;
    LIBERA_LOOP for (uint j = 0u; j < capacity; ++j)
    {
        if (!LiberaCustomAlive(j)) continue;
        count += 1u;
        float other = LiberaParticleGetAge(LiberaCustomLoad(j));
        if (other > age || (other == age && j < i)) rank += 1u;
    }
    LIBERA_STORE(Ranks, i, rank);
    LIBERA_STORE(Ranks, capacity + rank, i);
    // Every live thread writes the same count.
    LIBERA_STORE(Ranks, 2u * capacity, count);
}

// The rank of the nearest other live particle within radius allowed by pick (ties: the lower rank),
// or -1; distance receives its distance (0 when there is none).
float LiberaCustomNearest(uint slot, float radius, uint pick, out float found)
{
    uint capacity = LIBERA_CONST(Capacity);
    float3 position = LiberaParticleGetPosition(LiberaCustomLoad(slot));
    uint rank = LiberaCustomRank(slot);
    float best = -1.0;
    float bestDistance = 0.0;
    LIBERA_LOOP for (uint j = 0u; j < capacity; ++j)
    {
        if (j == slot || !LiberaCustomAlive(j)) continue;
        uint other = LiberaCustomRank(j);
        if ((pick == 1u && other > rank) || (pick == 2u && other < rank)) continue;
        float d = distance(LiberaParticleGetPosition(LiberaCustomLoad(j)), position);
        if (d > radius) continue;
        if (best < 0.0 || d < bestDistance || (d == bestDistance && float(other) < best))
        {
            best = float(other);
            bestDistance = d;
        }
    }
    found = bestDistance;
    return best;
}

float LiberaCustomInput(uint slot, uint inputIndex)
{
    if (inputIndex >= LIBERA_CONST(InputCount)) return 0.0;
    float4 descriptor = LIBERA_CONST(Inputs)[inputIndex];
    uint kind = uint(descriptor.x);
    float rank = float(LiberaCustomRank(slot));
    float count = float(LiberaCustomCount());
    if (kind == 0u) return rank;
    if (kind == 1u) return count;
    if (kind == 5u) return LiberaParticleGetSize(LiberaCustomLoad(slot)).x;
    if (kind == 4u)
    {
        float target = rank + descriptor.z;
        return target >= 0.0 && target < count ? target : -1.0;
    }
    float d = 0.0;
    float nearest = LiberaCustomNearest(slot, descriptor.z, uint(descriptor.y), d);
    return kind == 2u ? nearest : d;
}

void EvaluateMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity) || !LiberaCustomAlive(i)) return;
    LiberaParticle p = LiberaCustomLoad(i);
    LIBERA_LOOP for (uint n = 0u; n < LiberaGpuInstructionCount(); ++n)
    {
        uint4 first = LIBERA_LOAD(Instructions, 4u + n * 2u);
        uint4 second = LIBERA_LOAD(Instructions, 5u + n * 2u);
        uint op = first.x & 0xffffu;
        uint type = (first.x >> 16u) & 0xffu;
        uint aux = second.z;
        uint4 a = LiberaGpuLoadOperand(first.z, LIBERA_CONST(Capacity), i);
        uint4 b = LiberaGpuLoadOperand(first.w, LIBERA_CONST(Capacity), i);
        uint4 c = LiberaGpuLoadOperand(second.x, LIBERA_CONST(Capacity), i);
        uint4 d = LiberaGpuLoadOperand(second.y, LIBERA_CONST(Capacity), i);
        uint4 result = uint4(0u, 0u, 0u, 0u);
        if (LiberaGpuPureOperation(op, type, first, second, a, b, c, d, result)) { }
        else if (op == LIBERA_OP_READ_ATTRIBUTE) result = LiberaParticleAttribute(p, aux);
        else if (op == LIBERA_OP_READ_UNIFORM)
        {
            if (aux == 1u) result = asuint(float4(LIBERA_CONST(Time), 0.0, 0.0, 0.0));
            else if (aux >= 32u) result = asuint(float4(LiberaCustomInput(i, aux - 32u), 0.0, 0.0, 0.0));
        }
        else if (op == LIBERA_OP_WRITE_ATTRIBUTE)
        {
            float4 v = asfloat(type == 0u || type >= 4u ? LiberaGpuLeaving(a) : a); // #581
            uint width = type >= 4u ? type - 2u : 1u;
            uint base = i * LIBERA_CONST(OutputStride) + aux;
            LIBERA_STORE(Outputs, base, v.x);
            if (width > 1u) LIBERA_STORE(Outputs, base + 1u, v.y);
            if (width > 2u) LIBERA_STORE(Outputs, base + 2u, v.z);
            if (width > 3u) LIBERA_STORE(Outputs, base + 3u, v.w);
        }
        if (op != LIBERA_OP_WRITE_ATTRIBUTE) LiberaGpuStoreResult(first.y, type, LIBERA_CONST(Capacity), i, result);
    }
}

// The rank a live slot links to, or -1 (none, out of range without wrapping, or itself).
int LiberaCustomLink(uint slot)
{
    float link = LIBERA_LOAD(Outputs, slot * LIBERA_CONST(OutputStride) + LIBERA_CONST(Layout).x);
    if (!LiberaGpuIsFinite(link) || abs(link) > 16777216.0) return -1;
    int count = int(LiberaCustomCount());
    if (count <= 0) return -1;
    int target = int(round(link));
    if ((LIBERA_CONST(Layout).w & 1u) != 0u) target = ((target % count) + count) % count;
    else if (target < 0 || target >= count) return -1;
    return target == int(LiberaCustomRank(slot)) ? -1 : target;
}

void LiberaCustomStore(uint index, uint slot, float u, float along, uint first)
{
    LiberaParticle p = LiberaCustomDrawn(slot);
    uint row = slot * LIBERA_CONST(OutputStride);
    uint4 rowLayout = LIBERA_CONST(Layout);
    float scale = LIBERA_LOAD(Outputs, row + rowLayout.y);
    float width = LiberaParticleGetSize(p).x * (LiberaGpuIsFinite(scale) && scale >= 0.0 ? scale : 0.0) * LIBERA_CONST(WidthScale);
    float4 color = float4(LIBERA_LOAD(Outputs, row + rowLayout.z), LIBERA_LOAD(Outputs, row + rowLayout.z + 1u),
        LIBERA_LOAD(Outputs, row + rowLayout.z + 2u), LIBERA_LOAD(Outputs, row + rowLayout.z + 3u));
    if (!LiberaGpuIsFinite(color)) color = float4(1.0, 1.0, 1.0, 1.0);
    LIBERA_STORE(Points, index * 3u, float4(LiberaParticleGetPosition(p), width));
    LIBERA_STORE(Points, index * 3u + 1u, color * LIBERA_CONST(Tint));
    // #193 identify (Layout.w bit 1, a Constraint's link topology): lane y holds the point's source slot.
    float source = (rowLayout.w & 2u) != 0u ? float(slot) : 0.0;
    LIBERA_STORE(Points, index * 3u + 2u, float4(u, source, asfloat(first), asfloat(first + 1u)));
    // #341 Layout.w bits 2-4: the point's value rows behind the points (GpuShared/RibbonMaterialValues.lsl).
    uint rows = (rowLayout.w >> 2u) & 7u;
    uint values = LIBERA_CONST(PointCapacity) * 3u + index * rows;
    if (rows > 0u) LIBERA_STORE(Points, values, LiberaRibbonParticleStandard(LiberaParticleGetAge(p), LiberaParticleGetLifetime(p), LiberaParticleGetSeed(p)));
    LIBERA_LOOP for (uint valueRow = 1u; valueRow < rows; ++valueRow)
        LIBERA_STORE(Points, values + valueRow, LiberaRibbonPointLanes(p, slot, valueRow - 1u));
}

// #634: a slot builds one strip or none; its place follows the birth ranks.
void CountMain(uint3 id)
{
    uint i = id.x;
    uint capacity = LIBERA_CONST(Capacity);
    if (i >= capacity || !LiberaCustomAlive(i)) return;
    int target = LiberaCustomLink(i);
    if (target < 0) return;
    uint other = LIBERA_LOAD(Ranks, capacity + uint(target));
    uint rank = LiberaCustomRank(i);
    // One strip per pair: when both link to each other, the older one draws it.
    if (LiberaCustomLink(other) == int(rank) && rank > uint(target)) return;
    float cut = LIBERA_CONST(FilterLength);
    if (cut > 0.0 && distance(LiberaParticleGetPosition(LiberaCustomDrawn(i)), LiberaParticleGetPosition(LiberaCustomDrawn(other))) > cut) return;
    LIBERA_ATOMIC_ADD(Counters, 0u, 2u);
    LIBERA_ATOMIC_ADD(Counters, 1u, 1u);
    LiberaStripPlacesAdd(rank, 2u, true, false);
}

void BuildMain(uint3 id)
{
    uint i = id.x;
    uint capacity = LIBERA_CONST(Capacity);
    if (i >= capacity || !LiberaCustomAlive(i)) return;
    uint rank = LiberaCustomRank(i);
    if (LIBERA_LOAD(Places, rank) == 0u) return;
    uint target = uint(LiberaCustomLink(i));
    uint other = LIBERA_LOAD(Ranks, capacity + target);
    // The older particle is the tail (along 1), the younger the head (along 0).
    uint tail = rank < target ? i : other;
    uint head = rank < target ? other : i;
    float span = distance(LiberaParticleGetPosition(LiberaCustomDrawn(tail)), LiberaParticleGetPosition(LiberaCustomDrawn(head)));
    uint segment = LiberaStripPlacesBefore(rank).y;
    uint first = segment * 2u;
    if (first + 2u > LIBERA_CONST(PointCapacity)) return; // never: a slot builds one strip
    uint uvMode = LIBERA_CONST(UvMode);
    float4 uv = LIBERA_CONST(Uv);
    LiberaCustomStore(first, tail, LiberaRibbonU(uvMode, uv, 0.0, span, 0.0), 1.0, first);
    LiberaCustomStore(first + 1u, head, LiberaRibbonU(uvMode, uv, span, span, 1.0), 0.0, first);
    if (segment < LIBERA_CONST(SegmentCapacity)) LIBERA_STORE(Segments, segment, first);
}
