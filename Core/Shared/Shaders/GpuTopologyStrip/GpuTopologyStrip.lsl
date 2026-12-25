// The strip geometry of a GPU topology draw (#82 W6-2 / W8-4), shared by every engine's draw:
// which quad corner a vertex is, the strip's direction at a built point and the direction
// across the strip. A quad runs between two stored points, and a corner depends on its point alone, so two neighbouring
// quads share their edge bit by bit (#408). The functions read nothing: the including shader loads the points (from
// buffers or a texture) and supplies its own camera and matrices.
// Portable Libera shader source: see docs/design/shader-sdk.md.

// Vertex vertexId of the draw: one quad (six vertices) per segment and plane.
// end is 0 at the segment's first point and 1 at the next; right is 0 left and 1 right.
// Corners as the CPU ribbon's indices: A-left, A-right, B-left, B-left, A-right, B-right.
void LiberaTopologyStripCorner(uint vertexId, uint planes, out uint segment, out uint plane, out uint end, out uint right)
{
    uint quad = vertexId / 6u;
    uint corner = vertexId % 6u;
    end = (corner == 2u || corner == 3u || corner == 5u) ? 1u : 0u;
    right = (corner == 1u || corner == 4u || corner == 5u) ? 1u : 0u;
    plane = quad % planes;
    segment = quad / planes;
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

// The neighbours of a point of the strip [first, last], reach points away (1, or the pieces of a link between two built
// points, #409): repeated at the ends of an open strip; a ring wraps over its seam (the point before the first is the one
// before the seam, and the other way round).
uint LiberaTopologyStripBefore(uint a, uint first, uint last, bool closed, uint reach)
{
    if (a > first) return a - reach;
    return closed && last > first + reach ? last - reach : a;
}

uint LiberaTopologyStripAfter(uint b, uint first, uint last, bool closed, uint reach)
{
    if (b < last) return b + reach;
    return closed && last > first + reach ? first + reach : b;
}

// #301: a segment between two points at the same place (closer than the CPU strip's 1e-6, which collapses such points)
// draws nothing: its curve has no length of its own, so its direction (and the side across it) only follows rounding
// and turns over within the quad (a bow-tie). The strip runs on through the neighbouring segments as the CPU strip's.
bool LiberaTopologyStripSegmentEmpty(float3 chord)
{
    return length(chord) <= 0.000001;
}

float3 LiberaTopologyStripSafeNormal(float3 v, float3 fallback)
{
    float magnitude = length(v);
    return magnitude > 0.000000000001 ? v / magnitude : fallback;
}

// The strip's direction at the point here between the points before and after it (repeated at an open strip's ends).
// Where the strip folds back onto itself, over links of any length, it is the chord of the quad: the chords of the two quads there are opposite,
// so both place the same edge, with left and right exchanged.
float3 LiberaTopologyStripDirection(float3 before, float3 here, float3 after, float3 chord)
{
    float3 none = float3(0.0, 0.0, 0.0);
    float3 turn = LiberaTopologyStripSafeNormal(here - before, none) + LiberaTopologyStripSafeNormal(after - here, none);
    if (length(turn) <= 0.00001) return chord;
    return 0.5 * (after - before);
}

// #409: how far the neighbours that give a point its direction are. A Catmull-Rom strip (curvePieces above 1) has at its
// built points the direction of the curve, which the points added beside them only come near.
uint LiberaTopologyStripReach(uint i, uint first, uint curvePieces)
{
    return curvePieces > 1u && (i - first) % curvePieces == 0u ? curvePieces : 1u;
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

// #409: the link that a point i of an interpolated strip lies on: Interpolate put pieces - 1 points between two built
// points, so the built ones are pieces apart. Gives the link's four points (the one before it, its two, the one after it)
// and the place t along it. It depends on i alone; the strip's last point is the end of its last link.
uint4 LiberaTopologyStripLink(uint i, uint first, uint last, bool closed, uint pieces, out float t)
{
    uint a = i - (i - first) % pieces;
    if (a >= last && last >= first + pieces) a = last - pieces;
    uint b = min(a + pieces, last);
    t = float(i - a) / float(pieces);
    return uint4(LiberaTopologyStripBefore(a, first, last, closed, pieces), a, b,
        LiberaTopologyStripAfter(b, first, last, closed, pieces));
}

// #301: the strip direction at t without the curve's swing: a Catmull-Rom curve next to a turn first swings the other
// way, which can carry it through a reference parallel to the strip and turn the side over inside the link. Equal to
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

// The side at a point of a Catmull-Rom strip (#409) with the sign the guide direction (host space,
// LiberaTopologyStripGuide) gives it. A Render Graph may have moved the point: a strip that runs against its guide there
// keeps its own side.
float3 LiberaTopologyStripHold(float3 side, float3 tangent, float3 reference, float3 guide, uint plane)
{
    float3 steady = LiberaTopologyStripSafeNormal(guide, float3(0.0, 0.0, 0.0));
    if (dot(steady, tangent) <= 0.0 || LiberaTopologyStripParallel(steady, reference)) return side;
    float3 across = cross(steady, reference);
    if (plane == 1u) across = cross(tangent, across);
    return dot(side, across) < 0.0 ? -side : side;
}

// #412: in a bend tighter than half the width, the lines across the strip at neighbouring points cross, and the quads
// between them turn over and lie on each other. So a corner stops where its line meets the line of a neighbour.
// The strip's direction at the neighbour m of a point, away from m through the point: link from m to the point, onward and
// beyond the points that give m its direction (LiberaTopologyStripReach away from it, onward on the point's side). Zero (the
// neighbour holds nothing) where m is the end of an open strip: there the end alone gives way, or the point before a trail's
// head would move its corner in with every new, still short link. That one quad may keep a small fold.
float3 LiberaTopologyStripAway(float3 beyond, float3 neighbour, float3 onward, float3 link, bool stripEnd)
{
    if (stripEnd || LiberaTopologyStripSegmentEmpty(link)) return float3(0.0, 0.0, 0.0);
    return LiberaTopologyStripDirection(beyond, neighbour, onward, link);
}

// The unit direction along which the lines across the strip are compared: all sides of plane 0 are square to the reference, so
// along it they cross exactly. The surface's own normal for plane 1, and where the strip runs along the reference.
float3 LiberaTopologyStripFacing(float3 side, float3 tangent, float3 reference, uint plane)
{
    float3 front = LiberaTopologyStripSafeNormal(cross(side, tangent), float3(0.0, 0.0, 1.0));
    return plane == 1u || LiberaTopologyStripParallel(tangent, reference) ? front : LiberaTopologyStripSafeNormal(reference, front);
}

// How far a corner may go from its point, at most reach, before it crosses the line across the strip at one neighbour.
// outward: the unit direction to the corner; facing: see LiberaTopologyStripFacing; link and away as above, all in one space.
// A corner that is not held keeps reach bit by bit.
float LiberaTopologyStripHeld(float reach, float3 outward, float3 facing, float3 link, float3 away)
{
    float turn = -dot(outward, away);
    float room = dot(link, away) - dot(link, facing) * dot(away, facing);
    if (turn <= 0.000001 * length(away) || room >= reach * turn) return reach;
    return max(room, 0.0) / turn;
}

// The place across the strip (v) of a corner held at held of reach: the picture is cut there, not squeezed.
float LiberaTopologyStripAcross(float held, float reach, uint right)
{
    if (!(held < reach)) return float(right);
    return right != 0u ? 0.5 + 0.5 * (held / reach) : 0.5 - 0.5 * (held / reach);
}

// Which edge of the picture a corner is (0: v = 0), as on a CPU ribbon (#511). A CPU strip takes its side in LIBERA's axes, a GPU strip in the
// host's (x, y, z: LIBERA's axes there). Where the host's axes are LIBERA's in a mirror, as Godot's are, the cross product points the other
// way. The second plane of a cross ribbon takes one more, and a Width Direction (given, #494) one less: two or none is right already.
uint LiberaTopologyStripEdge(uint right, uint plane, bool given, float3 x, float3 y, float3 z)
{
    bool turned = given ? plane == 1u : plane != 1u;
    return turned && dot(cross(x, y), z) < 0.0 ? 1u - right : right;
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

// #494: a point with a Render Graph Width Direction holds it in the same lanes as a float in [0.5, 1).
uint LiberaTopologyStripPackWidth(float3 direction)
{
    uint bits = LiberaTopologyStripPackNormal(direction);
    return bits == 0u ? 0u : (1056964608u | (bits & 8388607u));
}

float3 LiberaTopologyStripUnpackWidth(uint bits)
{
    if ((bits >> 23u) != 126u) return float3(0.0, 0.0, 0.0);
    return LiberaTopologyStripUnpackDirection(bits);
}

// Whether the Render Graph settled the point's side: a Normal or a Width Direction.
bool LiberaTopologyStripSettled(uint bits)
{
    return LiberaTopologyStripHasNormal(bits) || (bits >> 23u) == 126u;
}

// #494: the side at a point with a Width Direction (given, host space; not zero): the direction itself, with the author's sign.
// Plane 1 of a cross ribbon is turned a quarter about the tangent, as LiberaTopologyStripSide does.
float3 LiberaTopologyStripGiven(float3 given, float3 tangent, uint plane)
{
    float3 side = LiberaTopologyStripSafeNormal(given, float3(0.0, 0.0, 1.0));
    return plane == 1u ? LiberaTopologyStripSafeNormal(cross(tangent, side), side) : side;
}

float3 LiberaTopologyStripUnpackSpare(uint bits)
{
    if ((bits >> 23u) != 128u) return float3(0.0, 0.0, 0.0);
    return LiberaTopologyStripUnpackDirection(bits);
}

// #301: the spare direction (topology space) between two built points, from their third vectors' .y.
float3 LiberaTopologyStripSpare(uint bitsA, uint bitsB, float t)
{
    return lerp(LiberaTopologyStripUnpackSpare(bitsA), LiberaTopologyStripUnpackSpare(bitsB), t);
}
