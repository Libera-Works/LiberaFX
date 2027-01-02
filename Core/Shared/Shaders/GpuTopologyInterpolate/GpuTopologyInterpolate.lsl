// #409: the Topology Graph's Interpolate on the GPU (docs/design/line-interpolation.md): puts points between the points
// GpuTopology (or GpuTopologyCustom) built and writes a second set of points, segments and counters in the same layout, so
// everything after it reads that set. The CPU twin is LbRibbonInterpolate.cpp. Begin starts the set, Place gives every
// strip its place in it (the strips lie close together, in the order of the built ones), Fill writes the points and the
// segments, Sides the spare side directions (#301).
// A link the Filter dropped stays dropped, its added points lie on its first point and no curve looks over it.
// Portable Libera shader source: see docs/design/shader-sdk.md.

LIBERA_DECLARATIONS

uint LiberaInterpolateBuilt()
{
    return min(LIBERA_LOAD(BuiltCounters, 0u), LIBERA_CONST(BuiltCapacity));
}

float3 LiberaInterpolatePosition(uint i)
{
    return LIBERA_LOAD(BuiltPoints, i * 3u).xyz;
}

// The strip a built point belongs to, or false for a point outside the built range.
bool LiberaInterpolateStrip(uint i, out uint first, out uint last, out bool closed)
{
    first = 0u;
    last = 0u;
    closed = false;
    uint built = LiberaInterpolateBuilt();
    if (i >= built) return false;
    float4 strip = LIBERA_LOAD(BuiltPoints, i * 3u + 2u);
    first = LiberaTopologyStripFirst(strip);
    last = asuint(strip.w);
    closed = LiberaTopologyStripClosed(strip);
    return first <= i && i <= last && last < built;
}

// The Filter's rule (GpuTopology's Build) for the link between two points.
bool LiberaInterpolateDropped(uint a, uint b)
{
    float cut = LIBERA_CONST(FilterLength);
    return cut > 0.0 && distance(LiberaInterpolatePosition(a), LiberaInterpolatePosition(b)) > cut;
}

// Curve 0 Catmull-Rom, 1 B-spline, 2 linear, between p1 and p2 at t. Relative to p1: far from the origin a straight strip
// stays straight.
float3 LiberaInterpolateCurve(uint curve, float3 p0, float3 p1, float3 p2, float3 p3, float t)
{
    float3 a = p0 - p1;
    float3 b = p2 - p1;
    float3 c = p3 - p1;
    if (curve == 2u) return p1 + b * t;
    float t2 = t * t;
    float t3 = t2 * t;
    if (curve == 0u)
        return p1 + 0.5 * (a * (2.0 * t2 - t - t3) + b * (t + 4.0 * t2 - 3.0 * t3) + c * (t3 - t2));
    float s = 1.0 - t;
    return p1 + (a * (s * s * s) + b * (3.0 * t2 - 3.0 * t3 + 3.0 * t + 1.0) + c * t3) / 6.0;
}

// The place of step (0 up to Pieces) of the link that starts at the built point i.
float3 LiberaInterpolatePlace(uint i, uint first, uint last, bool closed, uint step)
{
    uint curve = LIBERA_CONST(Curve);
    // A ring's seam (its last point) is its first point again.
    uint a = closed && i == last ? first : i;
    float3 p1 = LiberaInterpolatePosition(a);
    if (step == 0u && curve != 1u) return p1;
    uint before = LiberaTopologyStripBefore(a, first, last, closed, 1u);
    bool starts = before == a || LiberaInterpolateDropped(before, a);
    if (step == 0u && starts) return p1;
    // At an open strip's last point no link starts: only the B-spline looks at the one before it, and it ends on the point.
    if (a == last) return p1;
    uint b = a + 1u;
    if (LiberaInterpolateDropped(a, b)) return p1;
    float3 p2 = LiberaInterpolatePosition(b);
    // #301: between two points at one place Catmull-Rom would make a small loop.
    if (curve == 0u && LiberaTopologyStripSegmentEmpty(p2 - p1)) return p1;
    uint after = LiberaTopologyStripAfter(b, first, last, closed, 1u);
    bool ends = after == b || LiberaInterpolateDropped(b, after);
    float3 p0 = starts ? (curve == 1u ? 2.0 * p1 - p2 : p1) : LiberaInterpolatePosition(before);
    float3 p3 = ends ? (curve == 1u ? 2.0 * p2 - p1 : p2) : LiberaInterpolatePosition(after);
    return LiberaInterpolateCurve(curve, p0, p1, p2, p3, float(step) / float(LIBERA_CONST(Pieces)));
}

// Writes the point step of the link i to i + 1 (the strip's last point: its only step 0) to its place.
void LiberaInterpolateStore(uint i, uint first, uint last, bool closed, uint start, uint step)
{
    uint pieces = LIBERA_CONST(Pieces);
    bool added = step > 0u && i < last && !LiberaInterpolateDropped(i, i + 1u);
    uint b = added ? i + 1u : i;
    float t = added ? float(step) / float(pieces) : 0.0;
    float4 stripA = LIBERA_LOAD(BuiltPoints, i * 3u + 2u);
    float4 stripB = LIBERA_LOAD(BuiltPoints, b * 3u + 2u);
    float width = lerp(LIBERA_LOAD(BuiltPoints, i * 3u).w, LIBERA_LOAD(BuiltPoints, b * 3u).w, t);
    uint end = start + (last - first) * pieces;
    uint index = start + (i - first) * pieces + step;
    LIBERA_STORE(Points, index * 3u, float4(LiberaInterpolatePlace(i, first, last, closed, step), width));
    LIBERA_STORE(Points, index * 3u + 1u, lerp(LIBERA_LOAD(BuiltPoints, i * 3u + 1u), LIBERA_LOAD(BuiltPoints, b * 3u + 1u), t));
    LIBERA_STORE(Points, index * 3u + 2u, float4(lerp(stripA.x, stripB.x, t), 0.0, asfloat(closed ? (start | 2147483648u) : start), asfloat(end)));
    // #341: the particle values behind the points, mixed as the pixel mixes them.
    uint rows = LIBERA_CONST(ValueRows);
    uint from = LIBERA_CONST(BuiltCapacity) * 3u;
    uint to = LIBERA_CONST(PointCapacity) * 3u + index * rows;
    if (rows > 0u)
        LIBERA_STORE(Points, to, LiberaRibbonStandard(LIBERA_LOAD(BuiltPoints, from + i * rows), LIBERA_LOAD(BuiltPoints, from + b * rows), t));
    LIBERA_LOOP for (uint row = 1u; row < rows; ++row)
        LIBERA_STORE(Points, to + row, LiberaRibbonCustom(LIBERA_LOAD(BuiltPoints, from + i * rows + row), LIBERA_LOAD(BuiltPoints, from + b * rows + row), t));
}

LIBERA_KERNELS

// The new set's counters: every built segment in Pieces, a point more a strip, and the draw's arguments (as GpuTopology's Args).
void BeginMain(uint3 id)
{
    if (id.x != 0u) return;
    uint built = min(LIBERA_LOAD(BuiltCounters, 1u), LIBERA_CONST(BuiltCapacity));
    uint segments = built * LIBERA_CONST(Pieces);
    LIBERA_STORE(Counters, 0u, segments + LiberaInterpolateBuilt() - built);
    LIBERA_STORE(Counters, 1u, segments);
    LIBERA_STORE(Counters, 2u, 0u);
    LIBERA_STORE(Counters, 3u, 0u);
    LIBERA_STORE(Counters, 4u, segments * LIBERA_CONST(Planes) * 6u);
    LIBERA_STORE(Counters, 5u, 1u);
    LIBERA_STORE(Counters, 6u, 0u);
    LIBERA_STORE(Counters, 7u, 0u);
}

// One thread for a built segment: a strip's first one notes where the strip's new points start. A strip has a segment less than
// points, so the strips before it are as many as the number of its first point is larger than that of its first segment.
void PlaceMain(uint3 id)
{
    uint segment = id.x;
    if (segment >= min(LIBERA_LOAD(BuiltCounters, 1u), LIBERA_CONST(BuiltCapacity))) return;
    uint i = LIBERA_LOAD(BuiltSegments, segment) & 2147483647u;
    uint first;
    uint last;
    bool closed;
    if (!LiberaInterpolateStrip(i, first, last, closed) || first != i) return;
    LIBERA_STORE(Starts, i, segment * LIBERA_CONST(Pieces) + i - segment);
}

// One thread for a built point and for the built segment of the same number.
void FillMain(uint3 id)
{
    uint i = id.x;
    uint pieces = LIBERA_CONST(Pieces);
    uint first;
    uint last;
    bool closed;
    if (LiberaInterpolateStrip(i, first, last, closed))
    {
        uint start = LIBERA_LOAD(Starts, first);
        uint steps = i == last ? 1u : pieces;
        LIBERA_LOOP for (uint step = 0u; step < steps; ++step)
            LiberaInterpolateStore(i, first, last, closed, start, step);
    }
    if (i >= min(LIBERA_LOAD(BuiltCounters, 1u), LIBERA_CONST(BuiltCapacity))) return;
    uint a = LIBERA_LOAD(BuiltSegments, i);
    uint from = 2147483648u; // bit 31: dropped
    if (LiberaInterpolateStrip(a & 2147483647u, first, last, closed))
        from = (a & 2147483648u) | (LIBERA_LOAD(Starts, first) + ((a & 2147483647u) - first) * pieces);
    LIBERA_LOOP for (uint piece = 0u; piece < pieces; ++piece)
        LIBERA_STORE(Segments, i * pieces + piece, from + piece);
}

// One thread for a new strip (the one of the built strip's first point).
void SidesMain(uint3 id)
{
    uint i = id.x;
    uint first;
    uint last;
    bool closed;
    if (!LiberaInterpolateStrip(i, first, last, closed) || first != i) return;
    uint start = LIBERA_LOAD(Starts, i);
    LiberaRibbonStoreSpares(start, start + (last - first) * LIBERA_CONST(Pieces), closed, LIBERA_CONST(Curve) == 0u ? LIBERA_CONST(Pieces) : 1u);
}
