// What every ray through the box of a Fluid 3D needs (docs/design/fluid-3d.md section 5): the box, its vertices and the read of a cell.
// Imported first by the draws of the volume and by the pass that finds where the water begins and ends (#470).
LIBERA_DECLARATIONS

// The texture coordinate of a domain position (metres), clamped to the outer cell centres like the
// simulation's own cell-centred trilinear reads (no wrap, no fade at the box faces).
float3 LiberaFluid3DVolumeUvw(float3 position)
{
    float3 grid = max(LIBERA_CONST(Grid).xyz, float3(1.0, 1.0, 1.0));
    float3 p = clamp(position / LIBERA_CONST(Domain).xyz * grid - float3(0.5, 0.5, 0.5), float3(0.0, 0.0, 0.0), grid - float3(1.0, 1.0, 1.0));
    return (p + float3(0.5, 0.5, 0.5)) / grid;
}

// Temperature x, smoke y, water fraction z.
float4 LiberaFluid3DVolumeSampleHeat(float3 position)
{
    return LIBERA_SAMPLE_LEVEL(Heat, LiberaFluid3DVolumeUvw(position), 0.0);
}

// Ray against the box [0, Domain]: x entry, y exit (distances along the ray).
float2 LiberaFluid3DVolumeBox(float3 origin, float3 direction)
{
    // Scalar conditions only: HLSL 2021 rejects a vector condition in ?:.
    float3 safe = float3(abs(direction.x) > 0.0000001 ? direction.x : 0.0000001,
        abs(direction.y) > 0.0000001 ? direction.y : 0.0000001,
        abs(direction.z) > 0.0000001 ? direction.z : 0.0000001);
    float3 inverse = float3(1.0, 1.0, 1.0) / safe;
    float3 a = (float3(0.0, 0.0, 0.0) - origin) * inverse;
    float3 b = (LIBERA_CONST(Domain).xyz - origin) * inverse;
    float3 near = min(a, b);
    float3 far = max(a, b);
    return float2(max(max(near.x, near.y), near.z), min(min(far.x, far.y), far.z));
}

// The 36 vertices of the box, in domain metres.
float3 LiberaFluid3DVolumeCorner(uint vertexId)
{
    uint face = (vertexId / 6u) % 6u;
    uint corner = vertexId % 6u;
    // Two triangles per face: (0,0) (1,0) (0,1) / (0,1) (1,0) (1,1).
    float u = (corner == 1u || corner == 4u || corner == 5u) ? 1.0 : 0.0;
    float v = (corner == 2u || corner == 3u || corner == 5u) ? 1.0 : 0.0;
    float side = float(face % 2u);
    uint axis = face / 2u;
    float3 unit = axis == 0u ? float3(side, u, v) : (axis == 1u ? float3(u, side, v) : float3(u, v, side));
    return unit * LIBERA_CONST(Domain).xyz;
}

float4 LiberaFluid3DVolumeClip(float3 domainPosition)
{
    float3 host = LIBERA_TRANSFORM(DomainToHost, float4(domainPosition, 1.0)).xyz;
    return LIBERA_TRANSFORM(ViewProjection, float4(host + LIBERA_CONST(PreViewTranslation).xyz, 1.0));
}
