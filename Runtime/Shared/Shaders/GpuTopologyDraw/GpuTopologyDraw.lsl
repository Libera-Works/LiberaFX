// Draws the points and segments GpuTopology built (#82 W6-2), like Ribbon Draw:
// the strip faces the camera (or a fixed up), u runs along it, v across (0 left,
// 1 right), a cross ribbon adds a second plane, and smoothing evaluates
// Catmull-Rom between the points. One quad per segment, plane and smoothing step;
// the vertex count comes from the indirect arguments. Portable Libra shader
// source: see docs/design/shader-sdk.md.
LIBRA_DECLARATIONS

float3 LibraTopologyDrawPosition(uint pointIndex)
{
    return LIBRA_LOAD(Points, pointIndex * 3u).xyz;
}

float3 LibraTopologyDrawSafeNormal(float3 v, float3 fallback)
{
    float magnitude = length(v);
    return magnitude > 0.000000000001 ? v / magnitude : fallback;
}

TopologyVaryings TopologyVertexMain(uint vertexId)
{
    TopologyVaryings o;
    o.position = float4(0.0, 0.0, 0.0, 1.0);
    o.color = float4(0.0, 0.0, 0.0, 0.0);
    o.uv = float2(0.0, 0.0);
    o.valid = 0u;
    uint planes = max(LIBRA_CONST(Planes), 1u);
    uint steps = max(LIBRA_CONST(Subdivisions), 1u);
    uint quad = vertexId / 6u;
    uint corner = vertexId % 6u;
    // Corners as the CPU ribbon's indices: A-left, A-right, B-left, B-left, A-right, B-right.
    uint end = (corner == 2u || corner == 3u || corner == 5u) ? 1u : 0u;
    uint right = (corner == 1u || corner == 4u || corner == 5u) ? 1u : 0u;
    uint plane = quad % planes;
    uint step = (quad / planes) % steps;
    uint segment = quad / (planes * steps);
    if (segment >= min(LIBRA_LOAD(Counters, 1u), LIBRA_CONST(SegmentCapacity))) return o;
    uint a = LIBRA_LOAD(Segments, segment);
    float4 strip = LIBRA_LOAD(Points, a * 3u + 2u);
    uint first = asuint(strip.z);
    uint last = asuint(strip.w);
    if (a < first || a >= last) return o;
    uint b = a + 1u;
    float3 p0 = LibraTopologyDrawPosition(a > first ? a - 1u : a);
    float3 p1 = LibraTopologyDrawPosition(a);
    float3 p2 = LibraTopologyDrawPosition(b);
    float3 p3 = LibraTopologyDrawPosition(b < last ? b + 1u : b);
    float t = float(step + end) / float(steps);
    float t2 = t * t;
    float t3 = t2 * t;
    float3 position = 0.5 * (2.0 * p1 + (p2 - p0) * t + (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t2 + (3.0 * p1 - p0 - 3.0 * p2 + p3) * t3);
    float3 derivative = 0.5 * ((p2 - p0) + 2.0 * (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t + 3.0 * (3.0 * p1 - p0 - 3.0 * p2 + p3) * t2);
    if (length(derivative) <= 0.000000000001) derivative = p2 - p1;
    float4 pointA = LIBRA_LOAD(Points, a * 3u);
    float4 pointB = LIBRA_LOAD(Points, b * 3u);
    float width = lerp(pointA.w, pointB.w, t);
    float4 color = lerp(LIBRA_LOAD(Points, a * 3u + 1u), LIBRA_LOAD(Points, b * 3u + 1u), t);
    float u = lerp(strip.x, LIBRA_LOAD(Points, b * 3u + 2u).x, t);
    float3 host = LIBRA_TRANSFORM(SimToHost, float4(position, 1.0)).xyz + LIBRA_CONST(PreViewTranslation).xyz;
    float3 tangent = LibraTopologyDrawSafeNormal(LIBRA_TRANSFORM(SimToHost, float4(derivative, 0.0)).xyz, float3(1.0, 0.0, 0.0));
    float3 reference = LIBRA_CONST(Facing) != 0u ? LIBRA_CONST(Camera).xyz - host
        : LIBRA_TRANSFORM(SimToHost, float4(LIBRA_CONST(Up).xyz, 0.0)).xyz;
    float3 side = cross(tangent, reference);
    if (length(side) <= 0.000000000001)
    {
        float3 axis = abs(tangent.x) <= abs(tangent.y) && abs(tangent.x) <= abs(tangent.z) ? float3(1.0, 0.0, 0.0)
            : (abs(tangent.y) <= abs(tangent.z) ? float3(0.0, 1.0, 0.0) : float3(0.0, 0.0, 1.0));
        side = cross(tangent, axis);
    }
    side = LibraTopologyDrawSafeNormal(side, float3(0.0, 0.0, 1.0));
    if (plane == 1u) side = LibraTopologyDrawSafeNormal(cross(tangent, side), side);
    float halfWidth = 0.5 * width * LIBRA_CONST(WidthToHost);
    float3 corner3 = host + side * (right != 0u ? halfWidth : -halfWidth);
    float4 projected = LIBRA_TRANSFORM(ViewProjection, float4(corner3, 1.0));
    if (!(isfinite(projected.x) && isfinite(projected.y) && isfinite(projected.z) && isfinite(projected.w)) ||
        !(isfinite(color.x) && isfinite(color.y) && isfinite(color.z) && isfinite(color.w))) return o;
    o.position = projected;
    o.color = color;
    o.uv = float2(u, float(right));
    o.valid = 1u;
    return o;
}

float4 TopologyPixelMain(TopologyVaryings varyings)
{
    if (varyings.valid != 1u) LIBRA_DISCARD;
    return LIBRA_SAMPLE_LEVEL(Texture, varyings.uv, 0.0) * varyings.color;
}
