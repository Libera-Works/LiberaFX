// Fluid 2D surface drawn by vertex id: SurfaceCells.x * SurfaceCells.y quads, two triangles each.
// Portable Libera shader source: see docs/design/shader-sdk.md.
LIBERA_DECLARATIONS

float LiberaFluid2DSurfaceDepth(float2 uv)
{
    return LIBERA_SAMPLE_LEVEL(Fields, saturate(uv), 0).z;
}

SurfaceVaryings SurfaceVertexMain(uint vertexId)
{
    uint corner = vertexId % 6u;
    uint cellIndex = vertexId / 6u;
    uint2 cells = LIBERA_CONST(SurfaceCells);
    uint2 cell = uint2(cellIndex % cells.x, cellIndex / cells.x);
    // Corners of the two triangles: (0,0) (1,0) (0,1) (0,1) (1,0) (1,1).
    float2 offset = float2(corner == 1u || corner == 4u || corner == 5u ? 1.0 : 0.0, corner == 2u || corner == 3u || corner == 5u ? 1.0 : 0.0);
    float2 uv = (float2(cell) + offset) / float2(cells);
    float3 localPosition = float3((uv - float2(0.5, 0.5)) * LIBERA_CONST(DomainSize), 0.0);
    float3 tangentU = float3(1.0, 0.0, 0.0);
    float3 tangentV = float3(0.0, 1.0, 0.0);
    if (LIBERA_CONST(Model) == 2u)
    {
        localPosition.z += (LiberaFluid2DSurfaceDepth(uv) - LIBERA_CONST(InitialDepth)) * LIBERA_CONST(HeightScale);
        float2 texel = float2(1.0, 1.0) / LIBERA_CONST(Grid);
        float2 slope = LiberaFluid2DSlope(LiberaFluid2DSurfaceDepth(uv - float2(texel.x, 0.0)), LiberaFluid2DSurfaceDepth(uv + float2(texel.x, 0.0)),
            LiberaFluid2DSurfaceDepth(uv - float2(0.0, texel.y)), LiberaFluid2DSurfaceDepth(uv + float2(0.0, texel.y)), texel, LIBERA_CONST(PhysicalDomain));
        tangentU.z = slope.x;
        tangentV.z = slope.y;
    }
    float4 worldPosition = LIBERA_TRANSFORM(ModelToWorld, float4(localPosition, 1.0));
    worldPosition.xyz += LIBERA_CONST(PreViewTranslation);
    SurfaceVaryings result;
    result.position = LIBERA_TRANSFORM(ViewProjection, worldPosition);
    result.uv = uv;
    result.world = worldPosition.xyz;
    result.normal = normalize(cross(LIBERA_TRANSFORM(ModelToWorld, float4(tangentU, 0.0)).xyz, LIBERA_TRANSFORM(ModelToWorld, float4(tangentV, 0.0)).xyz));
    // A mirroring matrix, as that of water that lies flat, turns the cross product: the normal stays on the side of the height.
    if (dot(result.normal, LIBERA_TRANSFORM(ModelToWorld, float4(0.0, 0.0, 1.0, 0.0)).xyz) < 0.0) result.normal = -result.normal;
    return result;
}

float4 SurfacePixelMain(SurfaceVaryings varyings)
{
    float4 dye = LIBERA_SAMPLE_LEVEL(Dye, varyings.uv, 0);
    float4 field = LIBERA_SAMPLE_LEVEL(Fields, varyings.uv, 0);
    float3 view = normalize(LIBERA_CONST(Camera).xyz - varyings.world * LIBERA_CONST(Camera).w);
    float3 light = normalize(LIBERA_TRANSFORM(EffectToWorld, float4(LiberaFluid2DLight(), 0.0)).xyz);
    return LiberaFluid2DShade(dye, field, LIBERA_CONST(Model), LIBERA_CONST(Ignition), normalize(varyings.normal), view, light);
}
