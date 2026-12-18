namespace LiberaFx.Converter.Gpu;

// Embedded in generated Unity transaction kernels. Same layout as the Trace of
// Runtime/Shared/Shaders/GpuParticle (two words per slot). Normal entry points compile without LIBERA_GPU_TRANSACTION.
internal static class GpuExecutionTraceHlsl
{
    internal const string Source = """
#ifndef LIBERA_GPU_TRANSACTION
#define LIBERA_GPU_TRANSACTION 0
#endif
#if LIBERA_GPU_TRANSACTION
RWStructuredBuffer<uint> LiberaGpuExecutionTrace;
uint LiberaGpuTracePass;

bool LiberaGpuTraceAdmission(uint capacity)
{
    uint count, stride;
    LiberaGpuExecutionTrace.GetDimensions(count, stride);
    return capacity != 0u && count == (capacity + 1u) * 2u && stride == 4u;
}
void LiberaGpuTraceFail(uint capacity)
{
    uint ignored;
    InterlockedOr(LiberaGpuExecutionTrace[capacity * 2u], 1u, ignored);
}
void LiberaGpuTraceBirth(uint i, uint capacity)
{
    uint previous;
    InterlockedAdd(LiberaGpuExecutionTrace[i * 2u + 1u], 1u, previous);
    if (previous != 0u) LiberaGpuTraceFail(capacity);
}
void LiberaGpuTraceComplete(uint i, uint capacity)
{
    // Not a queue fence. A later consumer still needs an API/UAV barrier.
    DeviceMemoryBarrier();
    uint previous;
    InterlockedCompareExchange(LiberaGpuExecutionTrace[i * 2u],
        LiberaGpuTracePass - 1u, LiberaGpuTracePass, previous);
    if (LiberaGpuTracePass == 0u || previous != LiberaGpuTracePass - 1u)
        LiberaGpuTraceFail(capacity);
}
#endif
""";
}
