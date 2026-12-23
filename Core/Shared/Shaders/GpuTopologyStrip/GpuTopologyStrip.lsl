// The strip geometry of a GPU topology draw (#82 W6-2 / W8-4), shared by every engine's draw:
// which quad corner a vertex is, the Catmull-Rom curve between built points and the direction
// across the strip. The functions read nothing: the including shader loads the points (from
// buffers or a texture) and supplies its own camera and matrices.
// Portable Libera shader source: see docs/design/shader-sdk.md.

// Vertex vertexId of the draw: one quad (six vertices) per segment, plane and smoothing step.
// end is 0 at the segment's first point and 1 at the next; right is 0 left and 1 right.
// Corners as the CPU ribbon's indices: A-left, A-right, B-left, B-left, A-right, B-right.
void LiberaTopologyStripCorner(uint vertexId, uint planes, uint steps, out uint segment, out uint plane, out uint smoothing, out uint end, out uint right)
{
    uint quad = vertexId / 6u;
    uint corner = vertexId % 6u;
    end = (corner == 2u || corner == 3u || corner == 5u) ? 1u : 0u;
    right = (corner == 1u || corner == 4u || corner == 5u) ? 1u : 0u;
    plane = quad % planes;
    smoothing = (quad / planes) % steps;
    segment = quad / (planes * steps);
}

// #186: a built point's third vector is (u, packed Normal, first, last) of its strip; the first point's index carries
// bit 31 when the strip is closed (a ring). A ring's last point is its seam: the first point again (same place, width,
// colour and Normal) with U at the loop length, so its last segment closes the loop.
uint LiberaTopologyStripFirst(float4 strip)
{
    return asuint(strip.z) & 2147483647u;
}

bool LiberaTopologyStripClosed(float4 strip)
{
    return (asuint(strip.z) & 2147483648u) != 0u;
}

// The Catmull-Rom neighbours of the segment a -> a + 1 of the strip [first, last]: repeated at the ends of an open
// strip; a ring wraps over its seam (the point before the first is the one before the seam, and the other way round).
uint LiberaTopologyStripBefore(uint a, uint first, uint last, bool closed)
{
    if (a > first) return a - 1u;
    return closed && last > first + 1u ? last - 1u : a;
}

uint LiberaTopologyStripAfter(uint b, uint first, uint last, bool closed)
{
    if (b < last) return b + 1u;
    return closed && last > first + 1u ? first + 1u : b;
}

// #301: a segment between two points at the same place (closer than the CPU strip's 1e-6, which collapses such points)
// draws nothing: its curve has no length of its own, so its direction (and the side across it) only follows rounding
// and turns over within the quad (a bow-tie). The strip runs on through the neighbouring segments as the CPU strip's.
bool LiberaTopologyStripSegmentEmpty(float3 a, float3 b)
{
    return length(b - a) <= 0.000001;
}

float3 LiberaTopologyStripSafeNormal(float3 v, float3 fallback)
{
    float magnitude = length(v);
    return magnitude > 0.000000000001 ? v / magnitude : fallback;
}

// The place along a segment of a quad's corners: exactly 0 and 1 at the segment's points (a division may round).
float LiberaTopologyStripPlace(uint smoothing, uint end, uint steps)
{
    return smoothing + end >= steps ? 1.0 : float(smoothing + end) / float(steps);
}

// A point's value between a segment's two points: exactly the second point's at t = 1, so two segments agree there (#408).
float LiberaTopologyStripBetween(float a, float b, float t)
{
    return t < 1.0 ? lerp(a, b, t) : b;
}

float3 LiberaTopologyStripBetween3(float3 a, float3 b, float t)
{
    if (t < 1.0) return lerp(a, b, t);
    return b;
}

// Catmull-Rom between p1 and p2 at t (p0 and p3 the neighbours, repeated at strip ends), with its
// derivative (the chord when the curve stalls: a fold back, where the chords of the two segments are opposite, so both
// place the same edge).
// #408: at its ends the curve is the point itself. The sum rounds there, and the next segment starts on the point: their
// shared edge was two edges, and single pixels between them were left out or drawn twice.
float3 LiberaTopologyStripCurve(float3 p0, float3 p1, float3 p2, float3 p3, float t, out float3 derivative)
{
    if (t <= 0.0 || t >= 1.0)
    {
        derivative = 0.5 * (t <= 0.0 ? p2 - p0 : p3 - p1);
        if (length(derivative) <= 0.000000000001) derivative = p2 - p1;
        return t <= 0.0 ? p1 : p2;
    }
    float t2 = t * t;
    float t3 = t2 * t;
    derivative = 0.5 * ((p2 - p0) + 2.0 * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t + 3.0 * (3.0 * p1 - p0 - 3.0 * p2 + p3) * t2);
    if (length(derivative) <= 0.000000000001) derivative = p2 - p1;
    return 0.5 * (2.0 * p1 + (p2 - p0) * t + (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t2 + (3.0 * p1 - p0 - 3.0 * p2 + p3) * t3);
}

// #301: whether the reference gives the strip no side: it is zero or parallel to the (unit) tangent, up to the
// points' float rounding. The CPU strip uses the same limit (LbRibbonFrame.h parallel).
bool LiberaTopologyStripParallel(float3 tangent, float3 reference)
{
    float3 side = cross(tangent, reference);
    return !(dot(side, side) > 0.0000000001 * dot(reference, reference));
}

// #301: the spare direction at a point with the unit tangent, after a point with the unit tangent before and the spare
// direction carried: where the strip came from, made perpendicular to its direction here; without a turn, the carried
// one (so a straight run keeps the turn before it). 0 when neither gives one. side = spare x reference then has the sign
// of the neighbour's own side (its tangent x reference) for any reference parallel to the tangent.
float3 LiberaTopologyStripSpareStep(float3 carried, float3 before, float3 tangent)
{
    float3 turn = before - tangent * dot(before, tangent);
    if (length(turn) <= 0.00001) turn = carried - tangent * dot(carried, tangent);
    return length(turn) > 0.00001 ? turn / length(turn) : float3(0.0, 0.0, 0.0);
}

// #301: the strip direction at t without the curve's swing: a Catmull-Rom curve next to a turn first swings the other
// way, which can carry it through a reference parallel to the strip and turn the side over inside the segment. Equal to
// the curve's derivative at both ends.
float3 LiberaTopologyStripGuide(float3 p0, float3 p1, float3 p2, float3 p3, float t)
{
    return 0.5 * lerp(p2 - p0, p3 - p1, t);
}

// The unit direction across the strip in host space: across the host tangent and the reference
// (towards the camera, or the fixed up). Where the reference is parallel to the strip the point's spare direction
// (host space, LiberaTopologyStripSpare; 0 none) stands in for the tangent, then a fixed axis. Plane 1 of a cross ribbon
// is turned a quarter about the tangent.
float3 LiberaTopologyStripSide(float3 tangent, float3 reference, float3 spare, uint plane)
{
    float3 side = cross(tangent, reference);
    if (dot(spare, spare) > 0.0) // given only where the reference is parallel
        side = cross(spare, dot(reference, tangent) < 0.0 ? -tangent : tangent);
    if (length(side) <= 0.000000000001)
    {
        float3 axis = abs(tangent.x) <= abs(tangent.y) && abs(tangent.x) <= abs(tangent.z) ? float3(1.0, 0.0, 0.0)
            : (abs(tangent.y) <= abs(tangent.z) ? float3(0.0, 1.0, 0.0) : float3(0.0, 0.0, 1.0));
        side = cross(tangent, axis);
    }
    side = LiberaTopologyStripSafeNormal(side, float3(0.0, 0.0, 1.0));
    if (plane == 1u) side = LiberaTopologyStripSafeNormal(cross(tangent, side), side);
    return side;
}

// The side inside a smoothed segment (0 < t < 1) with the sign the guide direction (host space,
// LiberaTopologyStripGuide) gives it.
float3 LiberaTopologyStripHold(float3 side, float3 tangent, float3 reference, float3 guide, uint plane)
{
    float3 steady = LiberaTopologyStripSafeNormal(guide, float3(0.0, 0.0, 0.0));
    if (LiberaTopologyStripParallel(steady, reference)) return side;
    float3 across = cross(steady, reference);
    if (plane == 1u) across = cross(tangent, across);
    return dot(side, across) < 0.0 ? -side : side;
}

// #128: a GPU ribbon point's Render Graph Normal (GpuTopologyRender), packed into the point's third vector's .y as
// octahedral lanes in the mantissa of a float in [1, 2) (x: 12 bits, y: 11 bits), so the value is always a finite
// float (a texture copy may canonicalize NaN bit patterns). 0 = no Normal: the strip keeps the draw's facing there.
// #301: a point without a Normal holds its spare direction in the same lanes as a float in [2, 4) instead.
float LiberaTopologyStripSignNotZero(float value)
{
    return value >= 0.0 ? 1.0 : -1.0;
}

uint LiberaTopologyStripPackNormal(float3 normal)
{
    float sum = abs(normal.x) + abs(normal.y) + abs(normal.z);
    if (!(sum > 0.000000000001)) return 0u;
    float3 n = normal / sum;
    float x = n.x;
    float y = n.y;
    if (n.z < 0.0)
    {
        x = (1.0 - abs(n.y)) * LiberaTopologyStripSignNotZero(n.x);
        y = (1.0 - abs(n.x)) * LiberaTopologyStripSignNotZero(n.y);
    }
    uint qx = uint(round((clamp(x, -1.0, 1.0) * 0.5 + 0.5) * 4095.0));
    uint qy = uint(round((clamp(y, -1.0, 1.0) * 0.5 + 0.5) * 2047.0));
    return 1065353216u | (qx << 11u) | qy;
}

bool LiberaTopologyStripHasNormal(uint bits)
{
    return (bits >> 23u) == 127u;
}

uint LiberaTopologyStripPackSpare(float3 spare)
{
    uint bits = LiberaTopologyStripPackNormal(spare);
    return bits == 0u ? 0u : (1073741824u | (bits & 8388607u));
}

float3 LiberaTopologyStripUnpackDirection(uint bits)
{
    float x = float((bits >> 11u) & 4095u) / 4095.0 * 2.0 - 1.0;
    float y = float(bits & 2047u) / 2047.0 * 2.0 - 1.0;
    float z = 1.0 - abs(x) - abs(y);
    if (z < 0.0)
    {
        float ox = x;
        x = (1.0 - abs(y)) * LiberaTopologyStripSignNotZero(ox);
        y = (1.0 - abs(ox)) * LiberaTopologyStripSignNotZero(y);
    }
    return LiberaTopologyStripSafeNormal(float3(x, y, z), float3(0.0, 0.0, 0.0));
}

float3 LiberaTopologyStripUnpackNormal(uint bits)
{
    if (!LiberaTopologyStripHasNormal(bits)) return float3(0.0, 0.0, 0.0);
    return LiberaTopologyStripUnpackDirection(bits);
}

float3 LiberaTopologyStripUnpackSpare(uint bits)
{
    if ((bits >> 23u) != 128u) return float3(0.0, 0.0, 0.0);
    return LiberaTopologyStripUnpackDirection(bits);
}

// #301: the spare direction at a vertex between two points (topology space), from their third vectors' .y.
float3 LiberaTopologyStripSpare(uint bitsA, uint bitsB, float t)
{
    return LiberaTopologyStripBetween3(LiberaTopologyStripUnpackSpare(bitsA), LiberaTopologyStripUnpackSpare(bitsB), t);
}

// The reference across the strip at a vertex: the points' Render Graph Normals (unpacked, interpolated) when either
// has one, else the draw's facing reference.
float3 LiberaTopologyStripReference(float3 normalA, float3 normalB, float t, float3 facing)
{
    float3 normal = LiberaTopologyStripBetween3(normalA, normalB, t);
    return length(normal) > 0.000001 ? normal : facing;
}
