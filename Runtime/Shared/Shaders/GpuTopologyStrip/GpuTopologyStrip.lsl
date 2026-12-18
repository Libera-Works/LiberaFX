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

// Catmull-Rom between p1 and p2 at t (p0 and p3 the neighbours, repeated at strip ends), with its
// derivative (the chord when the curve stalls).
float3 LiberaTopologyStripCurve(float3 p0, float3 p1, float3 p2, float3 p3, float t, out float3 derivative)
{
    float t2 = t * t;
    float t3 = t2 * t;
    derivative = 0.5 * ((p2 - p0) + 2.0 * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t + 3.0 * (3.0 * p1 - p0 - 3.0 * p2 + p3) * t2);
    if (length(derivative) <= 0.000000000001) derivative = p2 - p1;
    return 0.5 * (2.0 * p1 + (p2 - p0) * t + (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t2 + (3.0 * p1 - p0 - 3.0 * p2 + p3) * t3);
}

// The unit direction across the strip in host space: across the host tangent and the reference
// (towards the camera, or the fixed up). Plane 1 of a cross ribbon is turned a quarter about the tangent.
float3 LiberaTopologyStripSide(float3 tangent, float3 reference, uint plane)
{
    float3 side = cross(tangent, reference);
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

// #128: a GPU ribbon point's Render Graph Normal (GpuTopologyRender), packed into the point's third vector's .y as
// octahedral lanes in the mantissa of a float in [1, 2) (x: 12 bits, y: 11 bits), so the value is always a finite
// float (a texture copy may canonicalize NaN bit patterns). 0 = no Normal: the strip keeps the draw's facing there.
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

float3 LiberaTopologyStripUnpackNormal(uint bits)
{
    if (bits == 0u) return float3(0.0, 0.0, 0.0);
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

// The reference across the strip at a vertex: the points' Render Graph Normals (unpacked, interpolated) when either
// has one, else the draw's facing reference.
float3 LiberaTopologyStripReference(float3 normalA, float3 normalB, float t, float3 facing)
{
    float3 normal = lerp(normalA, normalB, t);
    return length(normal) > 0.000001 ? normal : facing;
}
