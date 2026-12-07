namespace LibraGpu.Core;

// Embedded in generated Unity transaction kernels. Same layout as the Trace of
// Runtime/Shared/Shaders/GpuParticle (two words per slot). Normal entry points compile without LIBRA_GPU_TRANSACTION.
internal static class GpuExecutionTraceHlsl
{
    internal const string Source = """
#ifndef LIBRA_GPU_TRANSACTION
#define LIBRA_GPU_TRANSACTION 0
#endif
#if LIBRA_GPU_TRANSACTION
RWStructuredBuffer<uint> LibraGpuExecutionTrace;
uint LibraGpuTracePass;

bool LibraGpuTraceAdmission(uint capacity)
{
    uint count, stride;
    LibraGpuExecutionTrace.GetDimensions(count, stride);
    return capacity != 0u && count == (capacity + 1u) * 2u && stride == 4u;
}
void LibraGpuTraceFail(uint capacity)
{
    uint ignored;
    InterlockedOr(LibraGpuExecutionTrace[capacity * 2u], 1u, ignored);
}
void LibraGpuTraceBirth(uint i, uint capacity)
{
    uint previous;
    InterlockedAdd(LibraGpuExecutionTrace[i * 2u + 1u], 1u, previous);
    if (previous != 0u) LibraGpuTraceFail(capacity);
}
void LibraGpuTraceComplete(uint i, uint capacity)
{
    // Not a queue fence. A later consumer still needs an API/UAV barrier.
    DeviceMemoryBarrier();
    uint previous;
    InterlockedCompareExchange(LibraGpuExecutionTrace[i * 2u],
        LibraGpuTracePass - 1u, LibraGpuTracePass, previous);
    if (LibraGpuTracePass == 0u || previous != LibraGpuTracePass - 1u)
        LibraGpuTraceFail(capacity);
}
#endif
""";
}
