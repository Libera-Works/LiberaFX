// GPU particles as Topology sources (#82 W6-2): the GPU twin of the rules in
// Core/Source/Renderer/Ribbon/LbRibbonTopology.cpp. Trail keeps a short history per particle
// slot; Build turns the live particles into strips of points (Trail, Chain or
// Radial) and packs them with atomics; Args writes the indirect draw arguments.
// GpuTopologyDraw draws them. Portable Libera shader source: see docs/design/shader-sdk.md.
//
// Differences from the CPU rules, by design:
// - Chain follows the particle slots, which the GPU emitter fills as a ring in
//   birth order: a particle links to the next live slot (within 64 slots) when
//   that one is younger, or the same age in a later slot. With TrailPoints n of 2 or more, each n slots are a line of
//   their own: the capacity is a multiple of n, so a line keeps its slots when the ring starts again.
// - A slot reused by a new particle starts a new trail (the old one is dropped).
// - The tail taper is computed on the built points; GpuTopologyInterpolate (#409) mixes it for the points between them.
// - Neighbour rules (topology-ops-restore T2) search every slot (the host limits
//   the capacity), keep each particle's MaxNeighbors nearest within the radius
//   (ties by slot) and use the symmetric union of those lists. Shortest Path
//   seeds at the oldest live particle (ties: lowest slot) and relaxes the
//   distances Passes times per step. The Filter drops segments as a sentinel the
//   draw skips.
//
// Rule packs the mode: bits 0-7 rule (0 chain, 1 trail, 2 radial, 3 spatial,
// 4 shortest path, 5 propagation, 6 sequential, 9 surface edges), 8-9 metric, 10-11 falloff,
// 12-13 aggregate, 14 include self, 15 identify, 16-23 passes, 24-31 this relax pass.
// Identify (#88, a CPU particle topology on compute: docs/design/topology-backend.md): each point's
// source slot goes into lane y of its third vector (otherwise the spare side direction, #301) for the readback, as a float
// value (exact below 2^24): small slot bits would be denormals, which some compilers flush on the way to memory.
// Neighbour rules: TrailPoints is MaxNeighbors; Neighbors is (radius, reach,
// blend, filter length); History holds per slot 16 vectors of neighbour slots
// (4 per vector) and 2 colours; Meta the list's last key (distance bits, slot),
// its length and alive; Counters 2 the oldest age bits, 3 the seed (~slot),
// 8 the farthest reached distance bits and 16 + slot the reached distance
// (~bits, 0 unreached).
// Surface Edges (#479): behind its three rows, PointRows holds (n, and how many particles were born, high and low 16 bits), then
// n + 1 starts and the higher corners each of the n corners is joined to (point_set::packSurface), four numbers a vector.
LIBERA_DECLARATIONS

// #277: which points a strip joins, and in which order, always comes from Particles (the last step), Meta, History and
// Counters. What a point shows (position, width, colour, values) comes from Drawn: a fixed-step effect's particles between
// its last two steps, else the same buffer as Particles.
// #92: a particle as the topology sees it: position (and velocity) in effect world through PointRows.
LiberaParticle LiberaTopologyPlace(LiberaParticle p)
{
    float4 position = float4(LiberaParticleGetPosition(p), 1.0);
    float4 velocity = float4(LiberaParticleGetVelocity(p), 0.0);
    LiberaParticleSetPosition(p, float3(dot(LIBERA_LOAD(PointRows, 0u), position), dot(LIBERA_LOAD(PointRows, 1u), position),
        dot(LIBERA_LOAD(PointRows, 2u), position)));
    LiberaParticleSetVelocity(p, float3(dot(LIBERA_LOAD(PointRows, 0u), velocity), dot(LIBERA_LOAD(PointRows, 1u), velocity),
        dot(LIBERA_LOAD(PointRows, 2u), velocity)));
    return p;
}

LiberaParticle LiberaTopologyLoad(uint slot)
{
    return LiberaTopologyPlace(LIBERA_LOAD(Particles, slot));
}

uint LiberaTopologyRuleId()
{
    return LIBERA_CONST(Rule) & 0xffu;
}

uint LiberaTopologyMode(uint shift, uint mask)
{
    return (LIBERA_CONST(Rule) >> shift) & mask;
}

// Lane y of a point's third vector: its source slot when the rule identifies (bit 15), else 0.
float LiberaTopologySourceLane(uint source)
{
    return LiberaTopologyMode(15u, 1u) != 0u ? float(source) : 0.0;
}

bool LiberaTopologyNeighbourRule(uint rule)
{
    return rule == 3u || rule == 4u || rule == 5u;
}

bool LiberaTopologyFinite3(float3 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

bool LiberaTopologyAlive(uint slot)
{
    if (slot >= LIBERA_CONST(Capacity)) return false;
    LiberaParticle p = LiberaTopologyLoad(slot);
    float4 color = LiberaParticleGetColor(p);
    float size = LiberaParticleGetSize(p).x;
    return LiberaParticleGetAlive(p) && LiberaTopologyFinite3(LiberaParticleGetPosition(p)) && isfinite(size) &&
        size >= 0.0 && isfinite(color.x) && isfinite(color.y) && isfinite(color.z) && isfinite(color.w);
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

// Whether the chain goes on from a to b, however far apart they are.
bool LiberaTopologyFollows(uint a, uint b)
{
    if (a == 0xffffffffu || b == 0xffffffffu || a == b) return false;
    uint perLine = LIBERA_CONST(TrailPoints);
    if (perLine > 1u && (b < a || a / perLine != b / perLine)) return false;
    LiberaParticle pa = LiberaTopologyLoad(a);
    LiberaParticle pb = LiberaTopologyLoad(b);
    return LiberaParticleGetAge(pb) < LiberaParticleGetAge(pa) || (LiberaParticleGetAge(pb) == LiberaParticleGetAge(pa) && b > a);
}

bool LiberaTopologyLinked(uint a, uint b)
{
    if (!LiberaTopologyFollows(a, b)) return false;
    float limit = LIBERA_CONST(MaxSegment);
    return limit <= 0.0 || distance(LiberaParticleGetPosition(LiberaTopologyLoad(a)), LiberaParticleGetPosition(LiberaTopologyLoad(b))) <= limit;
}

// #341 Planes bits 9-11: the value rows of a strip point, for a Procedural Material or a Render Graph that reads particle
// values (0 none, 1 standard, then one per four lanes of PointValues; GpuShared/RibbonMaterialValues.lsl). They lie behind the
// points, from PointCapacity * 3; a trail's recorded ones behind its history, from Capacity * TrailPoints * 3.
uint LiberaTopologyValueRows()
{
    return (LIBERA_CONST(Planes) >> 9u) & 7u;
}

// p: the particle in slot `source`.
float4 LiberaTopologyParticleValue(LiberaParticle p, uint source, uint row)
{
    if (row == 0u) return LiberaRibbonParticleStandard(LiberaParticleGetAge(p), LiberaParticleGetLifetime(p), LiberaParticleGetSeed(p));
    return LiberaRibbonPointLanes(p, source, row - 1u);
}

// One point of slot `slot`'s strip: index `j` of `count` (rule-specific source).
struct LiberaTopologyPoint
{
    float3 position;
    float width;
    float4 color;
    uint source; // the slot it came from
    uint recorded; // #341: 1 + the trail point its values were recorded with; 0 the particle's values now
};

uint LiberaTopologyHistoryIndex(uint slot, uint4 meta, uint j)
{
    uint points = LIBERA_CONST(TrailPoints);
    return (slot * points + (meta.x + j) % points) * 3u;
}

uint LiberaTopologyRecordedIndex(uint trailPoint, uint row)
{
    return LIBERA_CONST(Capacity) * LIBERA_CONST(TrailPoints) * 3u + trailPoint * LiberaTopologyValueRows() + row;
}

// #341 the value rows of the stored point `index`.
void LiberaTopologyStoreValues(uint index, uint source, uint recorded)
{
    uint rows = LiberaTopologyValueRows();
    LIBERA_LOOP for (uint row = 0u; row < rows; ++row)
    {
        float4 value = float4(0.0, 0.0, 0.0, 0.0);
        if (recorded != 0u) value = LIBERA_LOAD(History, LiberaTopologyRecordedIndex(recorded - 1u, row));
        else value = LiberaTopologyParticleValue(LIBERA_LOAD(Drawn, source), source, row);
        LIBERA_STORE(Points, LIBERA_CONST(PointCapacity) * 3u + index * rows + row, value);
    }
}

LiberaTopologyPoint LiberaTopologyParticlePoint(uint slot)
{
    LiberaParticle p = LiberaTopologyPlace(LIBERA_LOAD(Drawn, slot));
    LiberaTopologyPoint result;
    result.position = LiberaParticleGetPosition(p);
    result.width = LiberaParticleGetSize(p).x;
    result.color = LiberaParticleGetColor(p);
    result.source = slot;
    result.recorded = 0u;
    return result;
}

// #149 Tile (World): a trail point's emitted length (History width row .y) after adding step. Wrapped into
// [0, repeat length) when the strip's U uses it (Tile (World), Uv.y 0); Uv.y != 0 keeps the raw length (the compute
// readback, which recovers the origin from the first point's U).
float LiberaTopologyEmitted(float emitted, float step)
{
    float result = emitted + step;
    float4 uv = LIBERA_CONST(Uv);
    if (LIBERA_CONST(UvMode) == 4u && uv.y == 0.0 && uv.x > 0.0) result -= floor(result / uv.x) * uv.x;
    return result;
}

// #149 Max Length (Center.w; the Trail rule has no center): the GPU twin of liberafx::ribbon_trail::cutToLength
// (Core/Source/Renderer/Ribbon/LbRibbonTrail.h). Whole segments past the length drop from the tail; the oldest kept point then moves
// along its segment (position, width, color; it keeps its time) so the trail is exactly that long.
uint4 LiberaTopologyCutToLength(uint slot, uint4 meta, LiberaParticle p)
{
    float maxLength = LIBERA_CONST(Center).w;
    uint points = LIBERA_CONST(TrailPoints);
    uint chain = meta.y + ((meta.w & 1u) != 0u ? 1u : 0u);
    if (!(maxLength > 0.0) || meta.y == 0u || chain < 2u) return meta;
    float total = 0.0;
    float3 previous = LIBERA_LOAD(History, LiberaTopologyHistoryIndex(slot, meta, 0u)).xyz;
    LIBERA_LOOP for (uint j = 1u; j < chain; ++j)
    {
        float3 next = j < meta.y ? LIBERA_LOAD(History, LiberaTopologyHistoryIndex(slot, meta, j)).xyz : LiberaParticleGetPosition(p);
        total += distance(previous, next);
        previous = next;
    }
    float excess = total - maxLength;
    if (!(excess > 0.0)) return meta;
    LIBERA_LOOP for (uint guard = 0u; guard < points && meta.y > 0u; ++guard)
    {
        uint index = LiberaTopologyHistoryIndex(slot, meta, 0u);
        bool committed = meta.y > 1u;
        bool head = (meta.w & 1u) != 0u;
        if (!committed && !head) break;
        float4 a = LIBERA_LOAD(History, index);
        uint nextIndex = LiberaTopologyHistoryIndex(slot, meta, 1u);
        float3 b = committed ? LIBERA_LOAD(History, nextIndex).xyz : LiberaParticleGetPosition(p);
        float segment = distance(a.xyz, b);
        if (segment <= excess && committed)
        {
            excess -= segment;
            meta.x = (meta.x + 1u) % points;
            meta.y -= 1u;
            continue;
        }
        float t = segment > 0.0 ? min(1.0, excess / segment) : 0.0;
        float4 color = committed ? LIBERA_LOAD(History, nextIndex + 1u) : LiberaParticleGetColor(p);
        float width = committed ? LIBERA_LOAD(History, nextIndex + 2u).x : LiberaParticleGetSize(p).x;
        float4 row = LIBERA_LOAD(History, index + 2u);
        LIBERA_STORE(History, index, float4(lerp(a.xyz, b, t), a.w));
        LIBERA_STORE(History, index + 1u, lerp(LIBERA_LOAD(History, index + 1u), color, t));
        LIBERA_STORE(History, index + 2u, float4(lerp(row.x, width, t), LiberaTopologyEmitted(row.y, t * segment), 0.0, 0.0));
        LIBERA_LOOP for (uint valueRow = 0u; valueRow < LiberaTopologyValueRows(); ++valueRow)
        {
            uint recorded = LiberaTopologyRecordedIndex(index / 3u, valueRow);
            float4 older = LIBERA_LOAD(History, recorded);
            float4 newer = LiberaTopologyParticleValue(p, slot, valueRow);
            if (committed) newer = LIBERA_LOAD(History, LiberaTopologyRecordedIndex(nextIndex / 3u, valueRow));
            float4 mixed = LiberaRibbonCustom(older, newer, t);
            if (valueRow == 0u) mixed = LiberaRibbonStandard(older, newer, t);
            LIBERA_STORE(History, recorded, mixed);
        }
        break;
    }
    return meta;
}

// Trail: committed points oldest first, then the head (the particle now) when flagged. #277: the newest point of a live
// particle's trail is always the particle: without a head Trail committed it in the last step, so it is drawn from Drawn too.
// Radial: the center, then the particle. Chain: walks `j` links from `slot`.
LiberaTopologyPoint LiberaTopologyStripPoint(uint slot, uint4 meta, uint j)
{
    uint rule = LiberaTopologyRuleId();
    if (rule == 1u)
    {
        bool newest = false;
        if (j + 1u == meta.y && (meta.w & 1u) == 0u) newest = LiberaTopologyAlive(slot);
        if (j < meta.y && !newest)
        {
            uint index = LiberaTopologyHistoryIndex(slot, meta, j);
            LiberaTopologyPoint result;
            float4 head = LIBERA_LOAD(History, index);
            result.position = head.xyz;
            result.color = LIBERA_LOAD(History, index + 1u);
            result.width = LIBERA_LOAD(History, index + 2u).x;
            result.source = slot;
            result.recorded = index / 3u + 1u;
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

// ---- Neighbour rules (3 spatial, 4 shortest path, 5 propagation) ----

uint LiberaTopologyHistoryBase(uint slot)
{
    return slot * 18u;
}

uint LiberaTopologyListed(uint slot, uint q)
{
    float4 packed = LIBERA_LOAD(History, LiberaTopologyHistoryBase(slot) + q / 4u);
    uint lane = q % 4u;
    return asuint(lane == 0u ? packed.x : lane == 1u ? packed.y : lane == 2u ? packed.z : packed.w);
}

// Whether `other` (at distance d) is in `slot`'s list: within the radius and no later than its last key.
bool LiberaTopologyInList(uint slot, uint other, float d)
{
    uint4 meta = LIBERA_LOAD(Meta, slot);
    if (meta.w == 0u || d > LIBERA_CONST(Neighbors).x) return false;
    if (meta.z < LIBERA_CONST(TrailPoints)) return true;
    float last = asfloat(meta.x);
    return d < last || (d == last && other <= meta.y);
}

bool LiberaTopologyEdge(uint a, uint b, float d)
{
    return LiberaTopologyInList(a, b, d) || LiberaTopologyInList(b, a, d);
}

void LiberaTopologyAtomicMax(uint index, uint value)
{
    uint current = LIBERA_LOAD(Counters, index);
    LIBERA_LOOP for (uint guard = 0u; guard < 256u && current < value; ++guard)
    {
        uint previous = LIBERA_ATOMIC_COMPARE_EXCHANGE(Counters, index, current, value);
        if (previous == current) return;
        current = previous;
    }
}

uint LiberaTopologySeed()
{
    uint stored = LIBERA_LOAD(Counters, 3u);
    return stored == 0u ? 0xffffffffu : 0xffffffffu - stored;
}

// Reached distance of a slot (negative when unreached).
float LiberaTopologyReach(uint slot)
{
    uint stored = LIBERA_LOAD(Counters, 16u + slot);
    return stored == 0u ? -1.0 : asfloat(0xffffffffu - stored);
}

void LiberaTopologyOffer(uint slot, float reach)
{
    float limit = LIBERA_CONST(Neighbors).y;
    if (limit > 0.0 && reach > limit) return;
    LiberaTopologyAtomicMax(16u + slot, 0xffffffffu - asuint(reach));
}

float LiberaTopologyInfluence(float reach)
{
    uint falloff = LiberaTopologyMode(10u, 3u);
    float range = LIBERA_CONST(Neighbors).y > 0.0 ? LIBERA_CONST(Neighbors).y : asfloat(LIBERA_LOAD(Counters, 8u));
    if (falloff == 0u || !(range > 0.0)) return 1.0;
    float t = clamp(1.0 - reach / range, 0.0, 1.0);
    return falloff == 1u ? t : t * t * (3.0 - 2.0 * t);
}

// #479: the first value row of the link's stored points `first` and `first + 1` gets the link's own random value.
void LiberaTopologyStoreLinkRandom(uint first)
{
    uint rows = LiberaTopologyValueRows();
    if (rows == 0u) return;
    uint index = LIBERA_CONST(PointCapacity) * 3u + first * rows;
    float4 a = LIBERA_LOAD(Points, index);
    float4 b = LIBERA_LOAD(Points, index + rows);
    a.w = LiberaLinkRandom(a.w, b.w);
    b.w = a.w;
    LIBERA_STORE(Points, index, a);
    LIBERA_STORE(Points, index + rows, b);
}

// One two-point strip: the tail (a) at along 1, the head (b) at along 0.
void LiberaTopologyEmitPair(LiberaTopologyPoint a, LiberaTopologyPoint b)
{
    float span = distance(a.position, b.position);
    float cut = LIBERA_CONST(Neighbors).w;
    if (cut > 0.0 && span > cut) return;
    uint first = LIBERA_ATOMIC_ADD(Counters, 0u, 2u);
    if (first + 2u > LIBERA_CONST(PointCapacity)) return;
    uint segment = LIBERA_ATOMIC_ADD(Counters, 1u, 1u);
    LIBERA_UNROLL for (uint k = 0u; k < 2u; ++k)
    {
        LiberaTopologyPoint strand = b;
        if (k == 0u) strand = a;
        float along = k == 0u ? 1.0 : 0.0;
        float u = LiberaRibbonU(LIBERA_CONST(UvMode), LIBERA_CONST(Uv), k == 0u ? 0.0 : span, span, float(k));
        float4 color = strand.color * LIBERA_CONST(Tint);
        color.w *= lerp(1.0, LIBERA_CONST(TailAlpha), along);
        float width = strand.width * LIBERA_CONST(WidthScale) * lerp(1.0, LIBERA_CONST(TailWidth), along);
        uint index = (first + k) * 3u;
        LIBERA_STORE(Points, index, float4(strand.position, width));
        LIBERA_STORE(Points, index + 1u, color);
        LIBERA_STORE(Points, index + 2u, float4(u, LiberaTopologySourceLane(strand.source), asfloat(first), asfloat(first + 1u)));
        LiberaTopologyStoreValues(first + k, strand.source, strand.recorded);
    }
    LiberaTopologyStoreLinkRandom(first);
    if (segment < LIBERA_CONST(SegmentCapacity)) LIBERA_STORE(Segments, segment, first);
}

// The older particle is the tail (spatial and propagation draw each pair once, from the lower slot).
void LiberaTopologyBuildPairs(uint slot, uint rule)
{
    if (!LiberaTopologyAlive(slot)) return;
    LiberaParticle self = LiberaTopologyLoad(slot);
    uint capacity = LIBERA_CONST(Capacity);
    if (rule == 4u)
    {
        float reach = LiberaTopologyReach(slot);
        if (slot == LiberaTopologySeed() || reach < 0.0) return;
        uint metric = LiberaTopologyMode(8u, 3u);
        uint best = 0xffffffffu;
        float bestReach = 0.0;
        LIBERA_LOOP for (uint other = 0u; other < capacity; ++other)
        {
            if (other == slot || !LiberaTopologyAlive(other)) continue;
            float d = distance(LiberaParticleGetPosition(self), LiberaParticleGetPosition(LiberaTopologyLoad(other)));
            float before = LiberaTopologyReach(other);
            if (before < 0.0 || !LiberaTopologyEdge(slot, other, d)) continue;
            float candidate = before + (metric == 1u ? 1.0 : d);
            if (best == 0xffffffffu || candidate < bestReach) { best = other; bestReach = candidate; }
        }
        if (best == 0xffffffffu) return;
        LiberaTopologyPoint tail = LiberaTopologyParticlePoint(best);
        LiberaTopologyPoint head = LiberaTopologyParticlePoint(slot);
        tail.color.w *= LiberaTopologyInfluence(LiberaTopologyReach(best));
        head.color.w *= LiberaTopologyInfluence(reach);
        LiberaTopologyEmitPair(tail, head);
        return;
    }
    uint colour = 16u + (LiberaTopologyMode(16u, 255u) & 1u);
    LIBERA_LOOP for (uint other = slot + 1u; other < capacity; ++other)
    {
        if (!LiberaTopologyAlive(other)) continue;
        LiberaParticle p = LiberaTopologyLoad(other);
        float d = distance(LiberaParticleGetPosition(self), LiberaParticleGetPosition(p));
        if (!LiberaTopologyEdge(slot, other, d)) continue;
        LiberaTopologyPoint a = LiberaTopologyParticlePoint(slot);
        LiberaTopologyPoint b = LiberaTopologyParticlePoint(other);
        if (rule == 5u)
        {
            a.color = LIBERA_LOAD(History, LiberaTopologyHistoryBase(slot) + colour);
            b.color = LIBERA_LOAD(History, LiberaTopologyHistoryBase(other) + colour);
        }
        bool older = LiberaParticleGetAge(p) > LiberaParticleGetAge(self);
        if (older) LiberaTopologyEmitPair(b, a);
        else LiberaTopologyEmitPair(a, b);
    }
}

// #479: number `index` of the surface behind PointRows.
uint LiberaTopologySurface(uint index)
{
    float4 packed = LIBERA_LOAD(PointRows, 4u + index / 4u);
    uint lane = index % 4u;
    return uint(lane == 0u ? packed.x : lane == 1u ? packed.y : lane == 2u ? packed.z : packed.w);
}

// #479 Surface Edges: the particle number k (ParticleId counts from 0) is the corner k mod n of the surface, and every n are a round.
// A slot holds the newest particle whose number is the slot modulo the capacity (as GpuConstraint takes it).
void LiberaTopologyBuildSurface(uint slot)
{
    if (!LiberaTopologyAlive(slot)) return;
    float4 head = LIBERA_LOAD(PointRows, 3u);
    uint corners = uint(head.x);
    uint born = uint(head.y) * 65536u + uint(head.z);
    uint capacity = LIBERA_CONST(Capacity);
    if (corners == 0u || slot >= born) return;
    uint number = born - 1u - (born - 1u - slot) % capacity;
    uint corner = number % corners;
    uint end = LiberaTopologySurface(corner + 1u);
    LIBERA_LOOP for (uint row = LiberaTopologySurface(corner); row < end; ++row)
    {
        uint other = number - corner + LiberaTopologySurface(corners + 1u + row);
        if (other >= born || born - 1u - other >= capacity) continue; // not born yet, or its slot has a newer one
        uint otherSlot = other % capacity;
        if (LiberaTopologyAlive(otherSlot))
            LiberaTopologyEmitPair(LiberaTopologyParticlePoint(slot), LiberaTopologyParticlePoint(otherSlot));
    }
}

LIBERA_KERNELS

void TrailMain(uint3 id)
{
    uint slot = id.x;
    if (slot >= LIBERA_CONST(Capacity) || LiberaTopologyRuleId() != 1u) return;
    uint4 meta = LIBERA_CONST(Reset) != 0u ? uint4(0u, 0u, 0u, 0u) : LIBERA_LOAD(Meta, slot);
    uint points = LIBERA_CONST(TrailPoints);
    bool alive = LiberaTopologyAlive(slot);
    LiberaParticle p = LiberaTopologyLoad(slot);
    if (alive && ((meta.w & 2u) == 0u || meta.z != LiberaParticleGetSeed(p)))
    {
        meta = uint4(0u, 0u, LiberaParticleGetSeed(p), 2u); // a new particle in this slot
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
    float4 positionTime = float4(LiberaParticleGetPosition(p), LIBERA_CONST(Time));
    meta.w = (meta.w & 4u) | 2u; // 4: this trail has committed a point (its ring keeps the last one)
    bool commit = true;
    bool replaced = false;
    float replacedEmitted = 0.0;
    if (meta.y > 0u)
    {
        uint lastIndex = LiberaTopologyHistoryIndex(slot, meta, meta.y - 1u);
        float4 last = LIBERA_LOAD(History, lastIndex);
        if (last.w == LIBERA_CONST(Time))
        {
            meta.y -= 1u; // the same time again replaces the last point
            replaced = true;
            replacedEmitted = LIBERA_LOAD(History, lastIndex + 2u).y;
        }
        else if (LIBERA_CONST(MinDistance) > 0.0 && distance(last.xyz, positionTime.xyz) < LIBERA_CONST(MinDistance))
        {
            commit = false; // the head follows the particle until it is MinDistance away
            meta.w |= 1u;
        }
    }
    if (commit)
    {
        if (meta.y == points)
        {
            meta.x = (meta.x + 1u) % points;
            meta.y -= 1u;
        }
        // #149: the emitted length runs on from the last committed point, even one Max Age already dropped (a new
        // trail starts at 0).
        float emitted = replacedEmitted; // a replaced oldest point keeps its own
        if (meta.y > 0u || (!replaced && (meta.w & 4u) != 0u))
        {
            uint before = LiberaTopologyHistoryIndex(slot, meta, meta.y > 0u ? meta.y - 1u : points - 1u);
            emitted = LiberaTopologyEmitted(LIBERA_LOAD(History, before + 2u).y,
                distance(LIBERA_LOAD(History, before).xyz, positionTime.xyz));
        }
        uint index = LiberaTopologyHistoryIndex(slot, meta, meta.y);
        LIBERA_STORE(History, index, positionTime);
        LIBERA_STORE(History, index + 1u, LiberaParticleGetColor(p));
        LIBERA_STORE(History, index + 2u, float4(LiberaParticleGetSize(p).x, emitted, 0.0, 0.0));
        LIBERA_LOOP for (uint valueRow = 0u; valueRow < LiberaTopologyValueRows(); ++valueRow)
            LIBERA_STORE(History, LiberaTopologyRecordedIndex(index / 3u, valueRow), LiberaTopologyParticleValue(p, slot, valueRow));
        meta.y += 1u;
        meta.w |= 4u;
    }
    meta = LiberaTopologyCutToLength(slot, meta, p);
    LIBERA_STORE(Meta, slot, meta);
}

void BuildMain(uint3 id)
{
    uint slot = id.x;
    if (slot >= LIBERA_CONST(Capacity)) return;
    uint rule = LiberaTopologyRuleId();
    if (LiberaTopologyNeighbourRule(rule))
    {
        LiberaTopologyBuildPairs(slot, rule);
        return;
    }
    if (rule == 9u)
    {
        LiberaTopologyBuildSurface(slot);
        return;
    }
    uint4 meta = uint4(0u, 0u, 0u, 0u);
    uint count = 0u;
    bool torn = false; // #451: a strip that Max Segment or the Filter cut stays open with Loop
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
        if (!LiberaTopologyAlive(slot)) return;
        uint before = LiberaTopologyPreviousAlive(slot);
        if (LiberaTopologyLinked(before, slot)) return;
        torn = LiberaTopologyFollows(before, slot);
        uint current = slot;
        count = 1u;
        LIBERA_LOOP for (uint guard = 0u; guard < LIBERA_CONST(Capacity); ++guard)
        {
            uint next = LiberaTopologyNextAlive(current);
            if (!LiberaTopologyLinked(current, next) || next == slot)
            {
                if (LiberaTopologyFollows(current, next)) torn = true;
                break;
            }
            current = next;
            count += 1u;
        }
        // A line that is not full stays open.
        if (LIBERA_CONST(TrailPoints) > 1u && count != LIBERA_CONST(TrailPoints)) torn = true;
    }
    if (count < 2u) return;
    // #186 Loop (Planes bit 8): a strip of three or more points is a ring. It gets one more point, the seam (the first
    // point again, U at the loop length), so its last segment closes the loop; bit 31 of the strip's first index marks it.
    // The Filter (Neighbors.w) opens it (#451): a strip with a dropped link, the closing one too, is drawn as its open pieces.
    float cut = LIBERA_CONST(Neighbors).w;
    // Pass 1: the strip's length (u and the taper run along it), with the closing segment on a ring.
    float total = 0.0;
    LiberaTopologyPoint previous = LiberaTopologyStripPoint(slot, meta, 0u);
    LiberaTopologyPoint opening = previous;
    uint chainSlot = slot;
    LIBERA_LOOP for (uint j = 1u; j < count; ++j)
    {
        LiberaTopologyPoint next;
        if (rule == 0u || rule == 6u)
        {
            chainSlot = LiberaTopologyNextAlive(chainSlot);
            next = LiberaTopologyParticlePoint(chainSlot);
        }
        else next = LiberaTopologyStripPoint(slot, meta, j);
        float link = distance(previous.position, next.position);
        if (cut > 0.0 && link > cut) torn = true;
        total += link;
        previous = next;
    }
    // The taper runs along the open strip, as the CPU's topology applies it before the renderer's Loop.
    float openLength = total;
    float joining = distance(previous.position, opening.position);
    bool closed = (LIBERA_CONST(Planes) & 256u) != 0u && count >= 3u && !torn && !(cut > 0.0 && joining > cut);
    uint stored = closed ? count + 1u : count;
    if (closed) total += joining;
    uint first = LIBERA_ATOMIC_ADD(Counters, 0u, stored);
    if (first + stored > LIBERA_CONST(PointCapacity)) return;
    uint segments = LIBERA_ATOMIC_ADD(Counters, 1u, stored - 1u);
    uint firstBits = closed ? (first | 2147483648u) : first;
    // Pass 2: the points, head (last) at along 0 and tail (first) at along 1.
    float travelled = 0.0;
    // #149 Tile (World): a trail's U starts at the length already emitted before its oldest point.
    float origin = rule == 1u && LIBERA_CONST(UvMode) == 4u ? LIBERA_LOAD(History, LiberaTopologyHistoryIndex(slot, meta, 0u) + 2u).y : 0.0;
    chainSlot = slot;
    LiberaTopologyPoint strand = LiberaTopologyStripPoint(slot, meta, 0u);
    LIBERA_LOOP for (uint k = 0u; k < stored; ++k)
    {
        if (k == count)
        {
            // The seam of a ring: the first point again (as stored), with U at the loop length.
            travelled += joining;
            if (segments + k - 1u < LIBERA_CONST(SegmentCapacity))
                LIBERA_STORE(Segments, segments + k - 1u, first + k - 1u);
            float seamU = LiberaRibbonU(LIBERA_CONST(UvMode), LIBERA_CONST(Uv), origin + travelled, total, 1.0);
            uint seam = (first + k) * 3u;
            LIBERA_STORE(Points, seam, LIBERA_LOAD(Points, first * 3u));
            LIBERA_STORE(Points, seam + 1u, LIBERA_LOAD(Points, first * 3u + 1u));
            LIBERA_STORE(Points, seam + 2u, float4(seamU, LIBERA_LOAD(Points, first * 3u + 2u).y, asfloat(firstBits), asfloat(first + count)));
            LiberaTopologyStoreValues(first + k, opening.source, opening.recorded);
            break;
        }
        if (k > 0u)
        {
            LiberaTopologyPoint next;
            if (rule == 0u || rule == 6u)
            {
                chainSlot = LiberaTopologyNextAlive(chainSlot);
                next = LiberaTopologyParticlePoint(chainSlot);
            }
            else next = LiberaTopologyStripPoint(slot, meta, k);
            float stride = distance(strand.position, next.position);
            travelled += stride;
            strand = next;
            // The segment that ends here; the Filter turns a long one into the sentinel the draw skips.
            if (segments + k - 1u < LIBERA_CONST(SegmentCapacity))
                LIBERA_STORE(Segments, segments + k - 1u, cut > 0.0 && stride > cut ? 0xffffffffu : first + k - 1u);
        }
        float along = LiberaRibbonTail(travelled, openLength, 1.0 - float(k) / float(count - 1u));
        float u = LiberaRibbonU(LIBERA_CONST(UvMode), LIBERA_CONST(Uv), origin + travelled, total, float(k) / float(stored - 1u));
        if (rule == 6u)
        {
            // Sequential: red (oldest, the tail) -> green -> blue (newest).
            float t = float(k) / float(count - 1u);
            strand.color.xyz = float3(max(0.0, 1.0 - 2.0 * t), 1.0 - abs(2.0 * t - 1.0), max(0.0, 2.0 * t - 1.0));
        }
        float4 color = strand.color * LIBERA_CONST(Tint);
        color.w *= lerp(1.0, LIBERA_CONST(TailAlpha), along);
        float width = strand.width * LIBERA_CONST(WidthScale) * lerp(1.0, LIBERA_CONST(TailWidth), along);
        uint index = (first + k) * 3u;
        LIBERA_STORE(Points, index, float4(strand.position, width));
        LIBERA_STORE(Points, index + 1u, color);
        LIBERA_STORE(Points, index + 2u, float4(u, LiberaTopologySourceLane(strand.source), asfloat(firstBits), asfloat(first + stored - 1u)));
        LiberaTopologyStoreValues(first + k, strand.source, strand.recorded);
    }
    // #301: lane y holds the spare side direction, unless it identifies the source slot (a readback, not drawn here).
    if (LiberaTopologyMode(15u, 1u) == 0u) LiberaRibbonStoreSpares(first, first + stored - 1u, closed, 1u);
}

// Neighbour rules: each live particle's MaxNeighbors nearest within the radius (ties by slot).
void NeighborsMain(uint3 id)
{
    uint slot = id.x;
    uint rule = LiberaTopologyRuleId();
    if (slot >= LIBERA_CONST(Capacity) || !LiberaTopologyNeighbourRule(rule)) return;
    bool alive = LiberaTopologyAlive(slot);
    LiberaParticle self = LiberaTopologyLoad(slot);
    uint wanted = clamp(LIBERA_CONST(TrailPoints), 1u, 64u);
    float radius = LIBERA_CONST(Neighbors).x;
    float nearest[64];
    uint slots[64];
    uint count = 0u;
    LIBERA_LOOP for (uint other = 0u; alive && other < LIBERA_CONST(Capacity); ++other)
    {
        if (other == slot || !LiberaTopologyAlive(other)) continue;
        float d = distance(LiberaParticleGetPosition(self), LiberaParticleGetPosition(LiberaTopologyLoad(other)));
        if (d > radius) continue;
        if (count == wanted && (d > nearest[count - 1u] || (d == nearest[count - 1u] && other > slots[count - 1u]))) continue;
        uint at = count < wanted ? count : wanted - 1u;
        if (count < wanted) count += 1u;
        LIBERA_LOOP for (uint guard = 0u; guard < 64u && at > 0u; ++guard)
        {
            if (nearest[at - 1u] < d || (nearest[at - 1u] == d && slots[at - 1u] < other)) break;
            nearest[at] = nearest[at - 1u];
            slots[at] = slots[at - 1u];
            at -= 1u;
        }
        nearest[at] = d;
        slots[at] = other;
    }
    uint base = LiberaTopologyHistoryBase(slot);
    LIBERA_LOOP for (uint q = 0u; q < 16u; ++q)
    {
        uint4 lanes = uint4(0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu);
        if (q * 4u < count) lanes.x = slots[q * 4u];
        if (q * 4u + 1u < count) lanes.y = slots[q * 4u + 1u];
        if (q * 4u + 2u < count) lanes.z = slots[q * 4u + 2u];
        if (q * 4u + 3u < count) lanes.w = slots[q * 4u + 3u];
        LIBERA_STORE(History, base + q, asfloat(lanes));
    }
    float last = count == wanted ? nearest[wanted - 1u] : radius;
    uint lastSlot = count == wanted ? slots[wanted - 1u] : 0xffffffffu;
    LIBERA_STORE(Meta, slot, uint4(asuint(last), lastSlot, count, alive ? 1u : 0u));
    LIBERA_STORE(History, base + 16u, LiberaParticleGetColor(self));
    LIBERA_STORE(History, base + 17u, LiberaParticleGetColor(self));
    if (rule == 4u && alive) LiberaTopologyAtomicMax(2u, asuint(max(LiberaParticleGetAge(self), 0.0)));
}

// Shortest Path: the oldest live particle (lowest slot among equals) is the seed.
void SeedMain(uint3 id)
{
    uint slot = id.x;
    if (slot >= LIBERA_CONST(Capacity) || LiberaTopologyRuleId() != 4u || !LiberaTopologyAlive(slot)) return;
    if (asuint(max(LiberaParticleGetAge(LiberaTopologyLoad(slot)), 0.0)) == LIBERA_LOAD(Counters, 2u))
        LiberaTopologyAtomicMax(3u, 0xffffffffu - slot);
}

// One relaxPass: Shortest Path relaxes along every listed pair (both ways); Neighbor Propagation
// mixes each colour toward its neighbours' (ping-pong between the two colours).
void RelaxMain(uint3 id)
{
    uint slot = id.x;
    uint rule = LiberaTopologyRuleId();
    if (slot >= LIBERA_CONST(Capacity) || (rule != 4u && rule != 5u)) return;
    uint relaxPass = LiberaTopologyMode(24u, 255u);
    uint base = LiberaTopologyHistoryBase(slot);
    bool alive = LiberaTopologyAlive(slot);
    LiberaParticle self = LiberaTopologyLoad(slot);
    if (rule == 4u)
    {
        if (slot == LiberaTopologySeed()) LiberaTopologyAtomicMax(16u + slot, 0xffffffffu);
        if (!alive) return;
        uint metric = LiberaTopologyMode(8u, 3u);
        uint count = LIBERA_LOAD(Meta, slot).z;
        LIBERA_LOOP for (uint q = 0u; q < count; ++q)
        {
            uint other = LiberaTopologyListed(slot, q);
            float d = distance(LiberaParticleGetPosition(self), LiberaParticleGetPosition(LiberaTopologyLoad(other)));
            float hop = metric == 1u ? 1.0 : d;
            float mine = LiberaTopologyReach(slot);
            float theirs = LiberaTopologyReach(other);
            if (mine >= 0.0) LiberaTopologyOffer(other, mine + hop);
            if (theirs >= 0.0) LiberaTopologyOffer(slot, theirs + hop);
        }
        float reached = LiberaTopologyReach(slot);
        if (relaxPass + 1u == LiberaTopologyMode(16u, 255u) && reached >= 0.0) LiberaTopologyAtomicMax(8u, asuint(reached));
        return;
    }
    uint source = 16u + (relaxPass & 1u);
    uint target = 16u + ((relaxPass + 1u) & 1u);
    float4 own = LIBERA_LOAD(History, base + source);
    if (!alive)
    {
        LIBERA_STORE(History, base + target, own);
        return;
    }
    uint aggregate = LiberaTopologyMode(12u, 3u);
    float4 total = float4(0.0, 0.0, 0.0, 0.0);
    uint count = 0u;
    if (LiberaTopologyMode(14u, 1u) != 0u)
    {
        total = own;
        count = 1u;
    }
    LIBERA_LOOP for (uint other = 0u; other < LIBERA_CONST(Capacity); ++other)
    {
        if (other == slot || !LiberaTopologyAlive(other)) continue;
        float d = distance(LiberaParticleGetPosition(self), LiberaParticleGetPosition(LiberaTopologyLoad(other)));
        if (!LiberaTopologyEdge(slot, other, d)) continue;
        float4 value = LIBERA_LOAD(History, LiberaTopologyHistoryBase(other) + source);
        total = count == 0u ? value : aggregate == 1u ? max(total, value) : aggregate == 2u ? min(total, value) : total + value;
        count += 1u;
    }
    float4 mixed = own;
    if (count > 0u)
    {
        if (aggregate == 0u) total /= float(count);
        mixed = clamp(lerp(own, total, LIBERA_CONST(Neighbors).z), LIBERA_SPLAT4(-3.0e38), LIBERA_SPLAT4(3.0e38));
    }
    LIBERA_STORE(History, base + target, mixed);
}

void ArgsMain(uint3 id)
{
    if (id.x != 0u) return;
    uint segments = min(LIBERA_LOAD(Counters, 1u), LIBERA_CONST(SegmentCapacity));
    LIBERA_STORE(Counters, 4u, segments * (LIBERA_CONST(Planes) & 255u) * 6u);
    LIBERA_STORE(Counters, 5u, 1u);
    LIBERA_STORE(Counters, 6u, 0u);
    LIBERA_STORE(Counters, 7u, 0u);
}
