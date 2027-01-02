// #225: the lanes a GPU ribbon's strip point gets of its particle's declared attributes, for its Procedural Material and its
// Render Graph. The module declares Particles and PointValues: a word per lane, four to a value row: the attribute's packet
// slot, and from bit 16 its kind (0 float, 1 int, 2 uint, 3 bool). A slot past the particle's last word is an attribute that
// nothing writes: 0. A named one comes from the last step, also when p is drawn between two (#277).
// After GpuLayout.generated.lsl. Portable Libera shader source: see docs/design/shader-sdk.md.

// The word of the particle in slot `source` at a packet slot.
uint LiberaRibbonParticleBits(LiberaParticle p, uint source, uint slot)
{
    uint bits = 0u;
    if (slot < LIBERA_PARTICLE_NAMED_SLOT)
    {
        bits = LiberaParticleAttribute(p, slot).x;
    }
    else
    {
        uint word = slot - LIBERA_PARTICLE_NAMED_SLOT;
        if (word / 4u < LiberaParticle_ROWS(LIBERA_LAYOUT(Particles)))
            bits = LiberaParticleNamedGet(LIBERA_LOAD_ROW(Particles, source, word / 4u), word % 4u, 0u).x;
    }
    return bits;
}

float LiberaRibbonPointLane(LiberaParticle p, uint source, uint lane)
{
    uint value = LIBERA_LOAD(PointValues, lane);
    uint slot = value & 65535u;
    uint kind = value >> 16u;
    uint bits = LiberaRibbonParticleBits(p, source, slot);
    if (kind == 1u) return float(asint(bits));
    if (kind == 2u) return float(bits);
    if (kind == 3u) return bits != 0u ? 1.0 : 0.0;
    return asfloat(bits);
}

// Value row 1 + `group` of the particle in slot `source`.
float4 LiberaRibbonPointLanes(LiberaParticle p, uint source, uint group)
{
    uint lane = group * 4u;
    return float4(LiberaRibbonPointLane(p, source, lane), LiberaRibbonPointLane(p, source, lane + 1u),
        LiberaRibbonPointLane(p, source, lane + 2u), LiberaRibbonPointLane(p, source, lane + 3u));
}
