// GPU particles as Topology sources (#82 W6-2): the GPU twin of the rules in
// Runtime/Core/LbRibbonTopology.cpp. Trail keeps a short history per particle
// slot; Build turns the live particles into strips of points (Trail, Chain or
// Radial) and packs them with atomics; Args writes the indirect draw arguments.
// GpuTopologyDraw draws them. Portable Libra shader source: see docs/design/shader-sdk.md.
//
// Differences from the CPU rules, by design:
// - Chain follows the particle slots, which the GPU emitter fills as a ring in
//   birth order: a particle links to the next live slot (within 64 slots) when
//   that one is younger, or the same age in a later slot.
// - A slot reused by a new particle starts a new trail (the old one is dropped).
// - The tail taper is computed on the control points; smoothing interpolates it.
struct LibraTopologyParticle
{
    float4 positionAge;
    float4 velocityLifetime;
    float4 color;
    float4 sizeRotation;
    uint4 seedAlive;
};

LIBRA_DECLARATIONS

bool LibraTopologyFinite3(float3 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

bool LibraTopologyAlive(uint slot)
{
    if (slot >= LIBRA_CONST(Capacity)) return false;
    LibraTopologyParticle p = LIBRA_LOAD(Particles, slot);
    return p.seedAlive.y != 0u && LibraTopologyFinite3(p.positionAge.xyz) && isfinite(p.sizeRotation.x) &&
        p.sizeRotation.x >= 0.0 && isfinite(p.color.x) && isfinite(p.color.y) && isfinite(p.color.z) && isfinite(p.color.w);
}

// Chain links: the next live slot within 64, in ring order, when it was born later.
uint LibraTopologyNextAlive(uint slot)
{
    uint capacity = LIBRA_CONST(Capacity);
    LIBRA_LOOP for (uint step = 1u; step <= 64u && step < capacity; ++step)
    {
        uint next = (slot + step) % capacity;
        if (LibraTopologyAlive(next)) return next;
    }
    return 0xffffffffu;
}

uint LibraTopologyPreviousAlive(uint slot)
{
    uint capacity = LIBRA_CONST(Capacity);
    LIBRA_LOOP for (uint step = 1u; step <= 64u && step < capacity; ++step)
    {
        uint previous = (slot + capacity - step) % capacity;
        if (LibraTopologyAlive(previous)) return previous;
    }
    return 0xffffffffu;
}

bool LibraTopologyLinked(uint a, uint b)
{
    if (a == 0xffffffffu || b == 0xffffffffu || a == b) return false;
    LibraTopologyParticle pa = LIBRA_LOAD(Particles, a);
    LibraTopologyParticle pb = LIBRA_LOAD(Particles, b);
    bool younger = pb.positionAge.w < pa.positionAge.w || (pb.positionAge.w == pa.positionAge.w && b > a);
    if (!younger) return false;
    float limit = LIBRA_CONST(MaxSegment);
    return limit <= 0.0 || distance(pa.positionAge.xyz, pb.positionAge.xyz) <= limit;
}

// One point of slot `slot`'s strip: index `j` of `count` (rule-specific source).
struct LibraTopologyPoint
{
    float3 position;
    float width;
    float4 color;
};

uint LibraTopologyHistoryIndex(uint slot, uint4 meta, uint j)
{
    uint points = LIBRA_CONST(TrailPoints);
    return (slot * points + (meta.x + j) % points) * 3u;
}

LibraTopologyPoint LibraTopologyParticlePoint(uint slot)
{
    LibraTopologyParticle p = LIBRA_LOAD(Particles, slot);
    LibraTopologyPoint result;
    result.position = p.positionAge.xyz;
    result.width = p.sizeRotation.x;
    result.color = p.color;
    return result;
}

// Trail: committed points oldest first, then the head (the particle now) when flagged.
// Radial: the center, then the particle. Chain: walks `j` links from `slot`.
LibraTopologyPoint LibraTopologyStripPoint(uint slot, uint4 meta, uint j)
{
    uint rule = LIBRA_CONST(Rule);
    if (rule == 1u)
    {
        if (j < meta.y)
        {
            uint index = LibraTopologyHistoryIndex(slot, meta, j);
            LibraTopologyPoint result;
            float4 head = LIBRA_LOAD(History, index);
            result.position = head.xyz;
            result.color = LIBRA_LOAD(History, index + 1u);
            result.width = LIBRA_LOAD(History, index + 2u).x;
            return result;
        }
        return LibraTopologyParticlePoint(slot);
    }
    if (rule == 2u)
    {
        LibraTopologyPoint result = LibraTopologyParticlePoint(slot);
        if (j == 0u) result.position = LIBRA_CONST(Center).xyz;
        return result;
    }
    uint current = slot;
    LIBRA_LOOP for (uint step = 0u; step < j; ++step) current = LibraTopologyNextAlive(current);
    return LibraTopologyParticlePoint(current);
}

LIBRA_KERNELS

void TrailMain(uint3 id)
{
    uint slot = id.x;
    if (slot >= LIBRA_CONST(Capacity) || LIBRA_CONST(Rule) != 1u) return;
    uint4 meta = LIBRA_CONST(Reset) != 0u ? uint4(0u, 0u, 0u, 0u) : LIBRA_LOAD(Meta, slot);
    uint points = LIBRA_CONST(TrailPoints);
    bool alive = LibraTopologyAlive(slot);
    LibraTopologyParticle p = LIBRA_LOAD(Particles, slot);
    if (alive && ((meta.w & 2u) == 0u || meta.z != p.seedAlive.x))
    {
        meta = uint4(0u, 0u, p.seedAlive.x, 2u); // a new particle in this slot
    }
    // Points older than the trail's length fall off its tail.
    float cutoff = LIBRA_CONST(Time) - LIBRA_CONST(MaxAge);
    LIBRA_LOOP for (uint guard = 0u; guard < points && meta.y > 0u; ++guard)
    {
        if (LIBRA_LOAD(History, LibraTopologyHistoryIndex(slot, meta, 0u)).w >= cutoff) break;
        meta.x = (meta.x + 1u) % points;
        meta.y -= 1u;
    }
    if (!alive)
    {
        meta.w = 0u; // a dead particle's trail shrinks until it is gone
        LIBRA_STORE(Meta, slot, meta);
        return;
    }
    float4 positionTime = float4(p.positionAge.xyz, LIBRA_CONST(Time));
    meta.w = 2u;
    bool commit = true;
    if (meta.y > 0u)
    {
        float4 last = LIBRA_LOAD(History, LibraTopologyHistoryIndex(slot, meta, meta.y - 1u));
        if (last.w == LIBRA_CONST(Time))
        {
            meta.y -= 1u; // the same time again replaces the last point
        }
        else if (LIBRA_CONST(MinDistance) > 0.0 && distance(last.xyz, positionTime.xyz) < LIBRA_CONST(MinDistance))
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
        uint index = LibraTopologyHistoryIndex(slot, meta, meta.y);
        LIBRA_STORE(History, index, positionTime);
        LIBRA_STORE(History, index + 1u, p.color);
        LIBRA_STORE(History, index + 2u, float4(p.sizeRotation.x, 0.0, 0.0, 0.0));
        meta.y += 1u;
    }
    LIBRA_STORE(Meta, slot, meta);
}

void BuildMain(uint3 id)
{
    uint slot = id.x;
    if (slot >= LIBRA_CONST(Capacity)) return;
    uint rule = LIBRA_CONST(Rule);
    uint4 meta = uint4(0u, 0u, 0u, 0u);
    uint count = 0u;
    if (rule == 1u)
    {
        meta = LIBRA_LOAD(Meta, slot);
        count = meta.y + ((meta.w & 1u) != 0u ? 1u : 0u);
    }
    else if (rule == 2u)
    {
        count = LibraTopologyAlive(slot) ? 2u : 0u;
    }
    else
    {
        // A chain starts where the previous live slot does not link to this one.
        if (!LibraTopologyAlive(slot) || LibraTopologyLinked(LibraTopologyPreviousAlive(slot), slot)) return;
        uint current = slot;
        count = 1u;
        LIBRA_LOOP for (uint guard = 0u; guard < LIBRA_CONST(Capacity); ++guard)
        {
            uint next = LibraTopologyNextAlive(current);
            if (!LibraTopologyLinked(current, next) || next == slot) break;
            current = next;
            count += 1u;
        }
    }
    if (count < 2u) return;
    // Pass 1: the strip's length (u and the taper run along it).
    float total = 0.0;
    LibraTopologyPoint previous = LibraTopologyStripPoint(slot, meta, 0u);
    uint chainSlot = slot;
    LIBRA_LOOP for (uint j = 1u; j < count; ++j)
    {
        LibraTopologyPoint next;
        if (rule == 0u)
        {
            chainSlot = LibraTopologyNextAlive(chainSlot);
            next = LibraTopologyParticlePoint(chainSlot);
        }
        else next = LibraTopologyStripPoint(slot, meta, j);
        total += distance(previous.position, next.position);
        previous = next;
    }
    uint first = LIBRA_ATOMIC_ADD(Counters, 0u, count);
    if (first + count > LIBRA_CONST(PointCapacity)) return;
    uint segments = LIBRA_ATOMIC_ADD(Counters, 1u, count - 1u);
    // Pass 2: the points, head (last) at along 0 and tail (first) at along 1.
    float travelled = 0.0;
    chainSlot = slot;
    LibraTopologyPoint strand = LibraTopologyStripPoint(slot, meta, 0u);
    LIBRA_LOOP for (uint k = 0u; k < count; ++k)
    {
        if (k > 0u)
        {
            LibraTopologyPoint next;
            if (rule == 0u)
            {
                chainSlot = LibraTopologyNextAlive(chainSlot);
                next = LibraTopologyParticlePoint(chainSlot);
            }
            else next = LibraTopologyStripPoint(slot, meta, k);
            travelled += distance(strand.position, next.position);
            strand = next;
        }
        float along = total > 0.0 ? (total - travelled) / total : 1.0 - float(k) / float(count - 1u);
        float u = LIBRA_CONST(UvRepeat) != 0u ? travelled / max(LIBRA_CONST(RepeatLength), 0.000001) : (total > 0.0 ? travelled / total : float(k) / float(count - 1u));
        float4 color = strand.color * LIBRA_CONST(Tint);
        color.w *= lerp(1.0, LIBRA_CONST(TailAlpha), along);
        float width = strand.width * LIBRA_CONST(WidthScale) * lerp(1.0, LIBRA_CONST(TailWidth), along);
        uint index = (first + k) * 3u;
        LIBRA_STORE(Points, index, float4(strand.position, width));
        LIBRA_STORE(Points, index + 1u, color);
        LIBRA_STORE(Points, index + 2u, float4(u, along, asfloat(first), asfloat(first + count - 1u)));
        if (k + 1u < count && segments + k < LIBRA_CONST(SegmentCapacity)) LIBRA_STORE(Segments, segments + k, first + k);
    }
}

void ArgsMain(uint3 id)
{
    if (id.x != 0u) return;
    uint segments = min(LIBRA_LOAD(Counters, 1u), LIBRA_CONST(SegmentCapacity));
    LIBRA_STORE(Counters, 4u, segments * LIBRA_CONST(Subdivisions) * LIBRA_CONST(Planes) * 6u);
    LIBRA_STORE(Counters, 5u, 1u);
    LIBRA_STORE(Counters, 6u, 0u);
    LIBRA_STORE(Counters, 7u, 0u);
}
