// #524: which particles within the radius may be neighbours when a topology has a Min Distance or a Join Group (gpu-topology-joined). Only those
// topologies run these kernels: the others have GpuTopologyNear.lsl. Core chooses (gpu::gpuTopologyJoins).
// After RibbonPointValues.lsl. Portable Libera shader source: see docs/design/shader-sdk.md.

// #524: what two particles compare to be of one group: the word of the attribute, with one zero for a Float.
uint LiberaTopologyGroup(uint slot)
{
    uint group = LIBERA_CONST(Reset);
    uint bits = LiberaRibbonParticleBits(LIBERA_LOAD(Particles, slot), slot, group & 65535u);
    return ((group >> 16u) & 3u) == 0u && asfloat(bits) == 0.0 ? 0u : bits;
}

// Not too near, and the Join Group lets them. Core's twin: ribbon_topology::mayJoin (LbRibbonTopologyInternal.h).
bool LiberaTopologyMayJoin(uint a, uint b, float d)
{
    if (d < LIBERA_CONST(MinDistance)) return false;
    uint joins = LIBERA_CONST(Reset) >> 18u;
    if (joins == 0u) return true;
    return (LiberaTopologyGroup(a) == LiberaTopologyGroup(b)) == (joins == 2u);
}
