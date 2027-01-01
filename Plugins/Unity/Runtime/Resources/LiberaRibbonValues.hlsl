// #341 (docs/design/ribbon-materials.md): the values of the particles a ribbon joins, for its Procedural Material. Keyword
// LIBERA_RIBBON_VALUES: a ribbon whose material reads them (LiberaFxRibbonValues); LIBERA_RIBBON_STRIP: a GPU ribbon, with or
// without rows. Included before LiberaPixelProgram.hlsl.
#ifndef LIBERA_RIBBON_VALUES_INCLUDED
#define LIBERA_RIBBON_VALUES_INCLUDED
float _LiberaRibbonRepeat; // 1: Tile and Tile (World), the material sees 0 to 1 in every repeat
#if defined(LIBERA_RIBBON_STRIP) && !defined(LIBERA_RIBBON_VALUES)
#define LIBERA_RIBBON_VALUES
#endif
#if defined(LIBERA_RIBBON_VALUES)
// One row of y float4 per strip point, after the x points of a GPU ribbon (3 float4 each; 0 for a CPU one's table): the
// standard values first, w float4 of Custom from the z-th, then the Custom floats past 16.
StructuredBuffer<float4> _LiberaRibbonValues;
float4 _LiberaRibbonLayout;
static uint liberaRibbonRow;
static float liberaRibbonPlace;
// The pixel's segment: the row it starts at and the place along it.
void LiberaRibbonSegment(float2 segment)
{
    liberaRibbonRow = uint(_LiberaRibbonLayout.x) * 3u + uint(segment.x) * uint(_LiberaRibbonLayout.y);
    liberaRibbonPlace = segment.y;
}
float4 LiberaRibbonValue(uint side, uint value)
{
    return _LiberaRibbonValues[liberaRibbonRow + side * uint(_LiberaRibbonLayout.y) + value];
}
float LiberaRibbonExtraRaw(uint side, uint lane)
{
    uint value = uint(_LiberaRibbonLayout.z) + 4u + lane / 4u;
    return value < uint(_LiberaRibbonLayout.y) ? LiberaRibbonValue(side, value)[lane % 4u] : 0.0;
}
#define LIBERA_PARTICLE_CUSTOM_READ(particle,channel,kind) ((channel)<16u?ParticleMaterialBuiltinCustom(particle,channel):lerp(ParticleCustomDecode(LiberaRibbonExtraRaw(0u,(channel)-16u),kind),ParticleCustomDecode(LiberaRibbonExtraRaw(1u,(channel)-16u),kind),liberaRibbonPlace))
#endif
#endif
