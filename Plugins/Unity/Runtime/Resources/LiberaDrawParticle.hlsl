// The particle of a LiberaProcedural.shader draw: a ribbon's segment (LIBERA_RIBBON_VALUES, #341), else the one particle of
// the draw (LiberaModelParticle.hlsl). Included after LiberaPixelProgram.hlsl.
#ifndef LIBERA_DRAW_PARTICLE_INCLUDED
#define LIBERA_DRAW_PARTICLE_INCLUDED
#include "LiberaModelParticle.hlsl"
float4 _LiberaLodFade; // quality-lod.md 8.2.9: 1 - fade, 1 - progress, direction
// A mesh with one copy per particle (#351, LiberaFxCpuModelExpansion) has the copy's row in TEXCOORD6; its colour is in the rows
// and not in _Color. LiberaDrawRow goes to the pixels in place of the ribbon's segment, which such a mesh has not.
float LiberaDrawRow(float segment, float4 row)
{
#if defined(LIBERA_RIBBON_VALUES)
    return segment;
#else
    return row.x;
#endif
}
float4 LiberaDrawColor(float4 row)
{
    float4 one = float4(1, 1, 1, 1);
    return _LiberaParameterLayout.z > 0.5 ? LiberaParameterRead(row, LIBERA_CHANNEL_libera_Color, one) : one;
}
// #380: 1 when the draw's mesh is an imported one (LiberaFxCpuModelRenderer). Its V grows up, a Procedural Material's down; its vertex
// colour is not a colour of the effect.
float _LiberaEngineModel;
float2 LiberaMeshUv(float2 uv) { return _LiberaEngineModel > 0.5 ? float2(uv.x, 1.0 - uv.y) : uv; }
float4 LiberaMeshColor(float4 color) { return _LiberaEngineModel > 0.5 ? float4(1, 1, 1, 1) : color; }
// color: the one this draw has after its Render Graph (#337); view: LiberaSceneView; normal and toward: LiberaViewNormal, LiberaViewToward.
ParticleMaterialValues LiberaDrawParticle(float2 segment, float4 color, float4 view, float3 normal, float3 toward)
{
    ParticleMaterialValues particle;
    particle.color = color;
    particle.custom3 = float4(0, 0, 0, 0);
    particle.index = 0;
    particle.spriteCurrent = particle.spriteNext = particle.spriteTime = float4(0, 0, 0, 0);
    particle.view = view;
    particle.lodFade = _LiberaLodFade;
    particle.normal = normal;
    particle.toward = toward;
    particle.axisX = particle.axisY = particle.axisZ = particle.cameraX = particle.cameraY = particle.cameraZ = particle.acrossX = particle.acrossY = float3(0, 0, 0); // LIBERA_SURFACE_AXES sets them
#if defined(LIBERA_RIBBON_VALUES)
    LiberaRibbonSegment(segment);
    particle.standard = LiberaRibbonStandard(LiberaRibbonValue(0u, 0u), LiberaRibbonValue(1u, 0u), liberaRibbonPlace);
    float4 custom[4];
    uint first = uint(_LiberaRibbonLayout.z), count = uint(_LiberaRibbonLayout.w);
    [unroll] for (uint value = 0u; value < 4u; ++value)
    {
        custom[value] = float4(0, 0, 0, 0);
        if (value < count)
            custom[value] = LiberaRibbonCustom(LiberaRibbonValue(0u, first + value), LiberaRibbonValue(1u, first + value), liberaRibbonPlace);
    }
    particle.custom0 = custom[0];
    particle.custom1 = custom[1];
    particle.custom2 = custom[2];
    particle.custom3 = custom[3];
#else
    LiberaModelParticle(float4(segment.x, 0, 0, 0), particle.standard, particle.custom0, particle.custom1, particle.custom2); // a CPU model
#endif
    return particle;
}
// The colour of the Procedural Material on this draw.
float4 LiberaDrawProgram(float2 uv, ParticleMaterialValues particle)
{
    return EvaluatePixel(float2(LiberaRibbonRepeatU(uv.x, _LiberaRibbonRepeat), uv.y), particle);
}
#endif
