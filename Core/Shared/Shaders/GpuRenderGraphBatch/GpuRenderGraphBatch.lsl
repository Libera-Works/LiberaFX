// #265 draw batching (docs/design/draw-batching.md): the Render Graph of several effects' draws of one program, each
// particle with its member's globals (GpuRenderGraphEval.lsl), then its position output moved by the member's origin
// offset so it is relative to the batch origin. Portable Libera shader source: see docs/design/shader-sdk.md.

LIBERA_DECLARATIONS

LIBERA_KERNELS

void RenderMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity)) return;
    uint s = LIBERA_LOAD(SegmentOf, i) * 12u;
    float4 offset = LIBERA_LOAD(Segments, s + 8u);
    float4 state = LIBERA_LOAD(Segments, s + 9u);
    LiberaGpuRenderEvaluate(i, i, LIBERA_LOAD(Segments, s), LIBERA_LOAD(Segments, s + 1u), LIBERA_LOAD(Segments, s + 2u),
        LIBERA_LOAD(Segments, s + 3u), LIBERA_LOAD(Segments, s + 4u), LIBERA_LOAD(Segments, s + 5u), LIBERA_LOAD(Segments, s + 6u),
        LIBERA_LOAD(Segments, s + 7u), offset.w, asuint(state.x), state.yz, state.w,
        LIBERA_LOAD(Segments, s + 10u), LIBERA_LOAD(Segments, s + 11u).x);
    LiberaParticle p = LIBERA_LOAD(Particles, i);
    if (!LiberaParticleGetAlive(p)) return;
    uint base = i * LIBERA_CONST(OutputStride) + LIBERA_CONST(PositionSlot);
    LIBERA_STORE(Outputs, base, LIBERA_LOAD(Outputs, base) + offset.x);
    LIBERA_STORE(Outputs, base + 1u, LIBERA_LOAD(Outputs, base + 1u) + offset.y);
    LIBERA_STORE(Outputs, base + 2u, LIBERA_LOAD(Outputs, base + 2u) + offset.z);
}
