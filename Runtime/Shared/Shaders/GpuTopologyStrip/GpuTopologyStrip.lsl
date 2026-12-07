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
