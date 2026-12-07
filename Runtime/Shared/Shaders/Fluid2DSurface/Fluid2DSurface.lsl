// Fluid 2D surface drawn by vertex id: SurfaceCells.x * SurfaceCells.y quads, two triangles each.
// Portable Libra shader source: see docs/design/shader-sdk.md.
LIBRA_DECLARATIONS

float LibraFluid2DSurfaceDepth(float2 uv)
{
    return LIBRA_SAMPLE_LEVEL(Fields, saturate(uv), 0).z;
}

SurfaceVaryings SurfaceVertexMain(uint vertexId)
{
    uint corner = vertexId % 6u;
    uint cellIndex = vertexId / 6u;
    uint2 cells = LIBRA_CONST(SurfaceCells);
    uint2 cell = uint2(cellIndex % cells.x, cellIndex / cells.x);
    // Corners of the two triangles: (0,0) (1,0) (0,1) (0,1) (1,0) (1,1).
    float2 offset = float2(corner == 1u || corner == 4u || corner == 5u ? 1.0 : 0.0, corner == 2u || corner == 3u || corner == 5u ? 1.0 : 0.0);
    float2 uv = (float2(cell) + offset) / float2(cells);
    float3 localPosition = float3((uv - float2(0.5, 0.5)) * LIBRA_CONST(DomainSize), 0.0);
    float3 tangentU = float3(1.0, 0.0, 0.0);
    float3 tangentV = float3(0.0, 1.0, 0.0);
    if (LIBRA_CONST(Model) == 2u)
    {
        localPosition.z += (LibraFluid2DSurfaceDepth(uv) - LIBRA_CONST(InitialDepth)) * LIBRA_CONST(HeightScale);
        float2 texel = float2(1.0, 1.0) / LIBRA_CONST(Grid);
        float2 slope = LibraFluid2DSlope(LibraFluid2DSurfaceDepth(uv - float2(texel.x, 0.0)), LibraFluid2DSurfaceDepth(uv + float2(texel.x, 0.0)),
            LibraFluid2DSurfaceDepth(uv - float2(0.0, texel.y)), LibraFluid2DSurfaceDepth(uv + float2(0.0, texel.y)), texel, LIBRA_CONST(PhysicalDomain));
        tangentU.z = slope.x;
        tangentV.z = slope.y;
    }
    float4 worldPosition = LIBRA_TRANSFORM(ModelToWorld, float4(localPosition, 1.0));
    worldPosition.xyz += LIBRA_CONST(PreViewTranslation);
    SurfaceVaryings result;
    result.position = LIBRA_TRANSFORM(ViewProjection, worldPosition);
    result.uv = uv;
    result.world = worldPosition.xyz;
    result.normal = normalize(cross(LIBRA_TRANSFORM(ModelToWorld, float4(tangentU, 0.0)).xyz, LIBRA_TRANSFORM(ModelToWorld, float4(tangentV, 0.0)).xyz));
    return result;
}

float4 SurfacePixelMain(SurfaceVaryings varyings)
{
    float4 dye = LIBRA_SAMPLE_LEVEL(Dye, varyings.uv, 0);
    float4 field = LIBRA_SAMPLE_LEVEL(Fields, varyings.uv, 0);
    float3 view = normalize(LIBRA_CONST(CameraPosition) - varyings.world);
    // Unreal is Z up.
    return LibraFluid2DShade(dye, field, LIBRA_CONST(Model), LIBRA_CONST(Ignition), normalize(varyings.normal), view, normalize(float3(0.3, 0.5, 0.8)));
}
