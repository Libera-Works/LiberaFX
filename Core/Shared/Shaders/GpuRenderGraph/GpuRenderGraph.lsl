// Render Graph evaluation. Shared operations come from GpuInterpreterCore.lsl; this kernel adds
// the render globals (time, view and draw rows, size scale, quality tier, view projection), custom particle
// attributes (#127: the named slots read the particle's named rows, as in GpuParticle.lsl)
// and op 18, which writes an output.
// Portable Libera shader source: see docs/design/shader-sdk.md.

LIBERA_DECLARATIONS

LIBERA_KERNELS

void RenderMain(uint3 id)
{
    uint i = id.x;
    if (i >= LIBERA_CONST(Capacity)) return;
    LiberaGpuRenderEvaluate(i, LIBERA_CONST(ParticleBase) + i, LIBERA_CONST(Rows)[0], LIBERA_CONST(Rows)[1], LIBERA_CONST(Rows)[2], LIBERA_CONST(Rows)[3],
        LIBERA_CONST(Rows)[4], LIBERA_CONST(Rows)[5], LIBERA_CONST(Rows)[6], LIBERA_CONST(Rows)[7],
        LIBERA_CONST(SizeScale), LIBERA_CONST(QualityTier), float2(LIBERA_CONST(FinishTime), LIBERA_CONST(FinishProgress)),
        LIBERA_CONST(Time), LIBERA_CONST(Clock), LIBERA_CONST(NormalizedAge));
}
