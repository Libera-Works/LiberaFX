// #341: the value rows a GPU ribbon's strip point gets of its particle (RibbonMaterialValues.lsl reads them in the pixel).
// After Random.lsl. No bindings. Portable Libera shader source: see docs/design/shader-sdk.md.

// The standard row of a live particle. Its custom0 row is (Custom0, Custom1, Custom2, 0).
float4 LiberaRibbonParticleStandard(float age, float lifetime, uint seed)
{
    return float4(lifetime > 0.0 ? clamp(age / lifetime, 0.0, 1.0) : 0.0, age, lifetime, LiberaParticleRandom(seed));
}
