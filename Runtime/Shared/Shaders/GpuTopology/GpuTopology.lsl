// GPU particles as Topology sources (#82 W6-2): the GPU twin of the rules in
// Runtime/Core/LbRibbonTopology.cpp. Trail keeps a short history per particle
// slot; Build turns the live particles into strips of points (Trail, Chain or
// Radial) and packs them with atomics; Args writes the indirect draw arguments.
// GpuTopologyDraw draws them. Portable Libera shader source: see docs/design/shader-sdk.md.
//
// Differences from the CPU rules, by design:
// - Chain follows the particle slots, which the GPU emitter fills as a ring in
//   birth order: a particle links to the next live slot (within 64 slots) when
//   that one is younger, or the same age in a later slot.
// - A slot reused by a new particle starts a new trail (the old one is dropped).
// - The tail taper is computed on the control points; smoothing interpolates it.
struct LiberaTopologyParticle
{
    float4 positionAge;
    float4 velocityLifetime;
    float4 color;
    float4 sizeRotation;
    uint4 seedAlive;
};

LIBERA_DECLARATIONS

bool LiberaTopologyFinite3(float3 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

bool LiberaTopologyAlive(uint slot)
{
    if (slot >= LIBERA_CONST(Capacity)) return false;
    LiberaTopologyParticle p = LIBERA_LOAD(Particles, slot);
    return p.seedAlive.y != 0u && LiberaTopologyFinite3(p.positionAge.xyz) && isfinite(p.sizeRotation.x) &&
        p.sizeRotation.x >= 0.0 && isfinite(p.color.x) && isfinite(p.color.y) && isfinite(p.color.z) && isfinite(p.color.w);
}

// Chain links: the next live slot within 64, in ring order, when it was born later.
uint LiberaTopologyNextAlive(uint slot)
{
    uint capacity = LIBERA_CONST(Capacity);
    LIBERA_LOOP for (uint step = 1u; step <= 64u && step < capacity; ++step)
    {
        uint next = (slot + step) % capacity;
        if (LiberaTopologyAlive(next)) return next;
    }
    return 0xffffffffu;
}

uint LiberaTopologyPreviousAlive(uint slot)
{
    uint capacity = LIBERA_CONST(Capacity);
    LIBERA_LOOP for (uint step = 1u; step <= 64u && step < capacity; ++step)
    {
        uint previous = (slot + capacity - step) % capacity;
        if (LiberaTopologyAlive(previous)) return previous;
    }
    return 0xffffffffu;
}

bool LiberaTopologyLinked(uint a, uint b)
{
    if (a == 0xffffffffu || b == 0xffffffffu || a == b) return false;
    LiberaTopologyParticle pa = LIBERA_LOAD(Particles, a);
    LiberaTopologyParticle pb = LIBERA_LOAD(Particles, b);
    bool younger = pb.positionAge.w < pa.positionAge.w || (pb.positionAge.w == pa.positionAge.w && b > a);
    if (!younger) return false;
    float limit = LIBERA_CONST(MaxSegment);
    return limit <= 0.0 || distance(pa.positionAge.xyz, pb.positionAge.xyz) <= limit;
}

// One point of slot `slot`'s strip: index `j` of `count` (rule-specific source).
struct LiberaTopologyPoint
{
    float3 position;
    float width;
    float4 color;
};

uint LiberaTopologyHistoryIndex(uint slot, uint4 meta, uint j)
{
    uint points = LIBERA_CONST(TrailPoints);
    return (slot * points + (meta.x + j) % points) * 3u;
}

LiberaTopologyPoint LiberaTopologyParticlePoint(uint slot)
{
    LiberaTopologyParticle p = LIBERA_LOAD(Particles, slot);
    LiberaTopologyPoint result;
    result.position = p.positionAge.xyz;
    result.width = p.sizeRotation.x;
    result.color = p.color;
    return result;
}

// Trail: committed points oldest first, then the head (the particle now) when flagged.
// Radial: the center, then the particle. Chain: walks `j` links from `slot`.
LiberaTopologyPoint LiberaTopologyStripPoint(uint slot, uint4 meta, uint j)
{
    uint rule = LIBERA_CONST(Rule);
    if (rule == 1u)
    {
        if (j < meta.y)
        {
            uint index = LiberaTopologyHistoryIndex(slot, meta, j);
            LiberaTopologyPoint result;
            float4 head = LIBERA_LOAD(History, index);
            result.position = head.xyz;
            result.color = LIBERA_LOAD(History, index + 1u);
            result.width = LIBERA_LOAD(History, index + 2u).x;
            return result;
        }
        return LiberaTopologyParticlePoint(slot);
    }
    if (rule == 2u)
    {
        LiberaTopologyPoint result = LiberaTopologyParticlePoint(slot);
        if (j == 0u) result.position = LIBERA_CONST(Center).xyz;
        return result;
    }
    uint current = slot;
    LIBERA_LOOP for (uint step = 0u; step < j; ++step) current = LiberaTopologyNextAlive(current);
    return LiberaTopologyParticlePoint(current);
}

LIBERA_KERNELS

void TrailMain(uint3 id)
{
    uint slot = id.x;
    if (slot >= LIBERA_CONST(Capacity) || LIBERA_CONST(Rule) != 1u) return;
    uint4 meta = LIBERA_CONST(Reset) != 0u ? uint4(0u, 0u, 0u, 0u) : LIBERA_LOAD(Meta, slot);
    uint points = LIBERA_CONST(TrailPoints);
    bool alive = LiberaTopologyAlive(slot);
    LiberaTopologyParticle p = LIBERA_LOAD(Particles, slot);
    if (alive && ((meta.w & 2u) == 0u || meta.z != p.seedAlive.x))
    {
        meta = uint4(0u, 0u, p.seedAlive.x, 2u); // a new particle in this slot
    }
    // Points older than the trail's length fall off its tail.
    float cutoff = LIBERA_CONST(Time) - LIBERA_CONST(MaxAge);
    LIBERA_LOOP for (uint guard = 0u; guard < points && meta.y > 0u; ++guard)
    {
        if (LIBERA_LOAD(History, LiberaTopologyHistoryIndex(slot, meta, 0u)).w >= cutoff) break;
        meta.x = (meta.x + 1u) % points;
        meta.y -= 1u;
    }
    if (!alive)
    {
        meta.w = 0u; // a dead particle's trail shrinks until it is gone
        LIBERA_STORE(Meta, slot, meta);
        return;
    }
    float4 positionTime = float4(p.positionAge.xyz, LIBERA_CONST(Time));
    meta.w = 2u;
    bool commit = true;
    if (meta.y > 0u)
    {
        float4 last = LIBERA_LOAD(History, LiberaTopologyHistoryIndex(slot, meta, meta.y - 1u));
        if (last.w == LIBERA_CONST(Time))
        {
            meta.y -= 1u; // the same time again replaces the last point
        }
        else if (LIBERA_CONST(MinDistance) > 0.0 && distance(last.xyz, positionTime.xyz) < LIBERA_CONST(MinDistance))
        {
            commit = false; // the head follows the particle until it is MinDistance away
            meta.w = 3u;
        }
    }
    if (commit)
    {
        if (meta.y == points)
        {
            meta.x = (meta.x + 1u) % points;
            meta.y -= 1u;
        }
        uint index = LiberaTopologyHistoryIndex(slot, meta, meta.y);
        LIBERA_STORE(History, index, positionTime);
        LIBERA_STORE(History, index + 1u, p.color);
        LIBERA_STORE(History, index + 2u, float4(p.sizeRotation.x, 0.0, 0.0, 0.0));
        meta.y += 1u;
    }
    LIBERA_STORE(Meta, slot, meta);
}

void BuildMain(uint3 id)
{
    uint slot = id.x;
    if (slot >= LIBERA_CONST(Capacity)) return;
    uint rule = LIBERA_CONST(Rule);
    uint4 meta = uint4(0u, 0u, 0u, 0u);
    uint count = 0u;
    if (rule == 1u)
    {
        meta = LIBERA_LOAD(Meta, slot);
        count = meta.y + ((meta.w & 1u) != 0u ? 1u : 0u);
    }
    else if (rule == 2u)
    {
        count = LiberaTopologyAlive(slot) ? 2u : 0u;
    }
    else
    {
        // A chain starts where the previous live slot does not link to this one.
        if (!LiberaTopologyAlive(slot) || LiberaTopologyLinked(LiberaTopologyPreviousAlive(slot), slot)) return;
        uint current = slot;
        count = 1u;
        LIBERA_LOOP for (uint guard = 0u; guard < LIBERA_CONST(Capacity); ++guard)
        {
            uint next = LiberaTopologyNextAlive(current);
            if (!LiberaTopologyLinked(current, next) || next == slot) break;
            current = next;
            count += 1u;
        }
    }
    if (count < 2u) return;
    // Pass 1: the strip's length (u and the taper run along it).
    float total = 0.0;
    LiberaTopologyPoint previous = LiberaTopologyStripPoint(slot, meta, 0u);
    uint chainSlot = slot;
    LIBERA_LOOP for (uint j = 1u; j < count; ++j)
    {
        LiberaTopologyPoint next;
        if (rule == 0u)
        {
            chainSlot = LiberaTopologyNextAlive(chainSlot);
            next = LiberaTopologyParticlePoint(chainSlot);
        }
        else next = LiberaTopologyStripPoint(slot, meta, j);
        total += distance(previous.position, next.position);
        previous = next;
    }
    uint first = LIBERA_ATOMIC_ADD(Counters, 0u, count);
    if (first + count > LIBERA_CONST(PointCapacity)) return;
    uint segments = LIBERA_ATOMIC_ADD(Counters, 1u, count - 1u);
    // Pass 2: the points, head (last) at along 0 and tail (first) at along 1.
    float travelled = 0.0;
    chainSlot = slot;
    LiberaTopologyPoint strand = LiberaTopologyStripPoint(slot, meta, 0u);
    LIBERA_LOOP for (uint k = 0u; k < count; ++k)
    {
        if (k > 0u)
        {
            LiberaTopologyPoint next;
            if (rule == 0u)
            {
                chainSlot = LiberaTopologyNextAlive(chainSlot);
                next = LiberaTopologyParticlePoint(chainSlot);
            }
            else next = LiberaTopologyStripPoint(slot, meta, k);
            travelled += distance(strand.position, next.position);
            strand = next;
        }
        float along = total > 0.0 ? (total - travelled) / total : 1.0 - float(k) / float(count - 1u);
        float u = LIBERA_CONST(UvRepeat) != 0u ? travelled / max(LIBERA_CONST(RepeatLength), 0.000001) : (total > 0.0 ? travelled / total : float(k) / float(count - 1u));
        float4 color = strand.color * LIBERA_CONST(Tint);
        color.w *= lerp(1.0, LIBERA_CONST(TailAlpha), along);
        float width = strand.width * LIBERA_CONST(WidthScale) * lerp(1.0, LIBERA_CONST(TailWidth), along);
        uint index = (first + k) * 3u;
        LIBERA_STORE(Points, index, float4(strand.position, width));
        LIBERA_STORE(Points, index + 1u, color);
        LIBERA_STORE(Points, index + 2u, float4(u, along, asfloat(first), asfloat(first + count - 1u)));
        if (k + 1u < count && segments + k < LIBERA_CONST(SegmentCapacity)) LIBERA_STORE(Segments, segments + k, first + k);
    }
}

void ArgsMain(uint3 id)
{
    if (id.x != 0u) return;
    uint segments = min(LIBERA_LOAD(Counters, 1u), LIBERA_CONST(SegmentCapacity));
    LIBERA_STORE(Counters, 4u, segments * LIBERA_CONST(Subdivisions) * LIBERA_CONST(Planes) * 6u);
    LIBERA_STORE(Counters, 5u, 1u);
    LIBERA_STORE(Counters, 6u, 0u);
    LIBERA_STORE(Counters, 7u, 0u);
}
