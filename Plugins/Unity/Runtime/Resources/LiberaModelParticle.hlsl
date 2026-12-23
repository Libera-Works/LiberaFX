// #337: the particle values of a Procedural Model's instance for its pixel program (Editor/Models/Graph/ModelParticleValues.cs):
// LIBERA FX's own material parameters, with the custom lanes in the three flipbook parameters. Zero where the draw passes
// none (a metaball, a program that reads none). Included after LiberaGpuModel.hlsl where the shader draws GPU models.
#ifndef LIBERA_MODEL_PARTICLE_INCLUDED
#define LIBERA_MODEL_PARTICLE_INCLUDED
#include "../LiberaParams/Parameters.hlsl"
// row: the instance of a mesh with one copy per particle (x), as in Parameters.hlsl; 0 for every other draw.
void LiberaModelParticle(float4 row, out float4 standard, out float4 custom0, out float4 custom1, out float4 custom2)
{
    float4 zero = float4(0, 0, 0, 0);
    standard = LiberaParameterRead(row, LIBERA_CHANNEL_libera_ParticleTime, zero).yxzw; // normalized age, age, lifetime, random
    custom0 = LiberaParameterRead(row, LIBERA_CHANNEL_libera_FlipbookCurrent, zero);
    custom1 = LiberaParameterRead(row, LIBERA_CHANNEL_libera_FlipbookNext, zero);
    custom2 = LiberaParameterRead(row, LIBERA_CHANNEL_libera_FlipbookTime, zero);
}
#endif
