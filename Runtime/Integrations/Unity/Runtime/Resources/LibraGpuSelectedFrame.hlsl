#ifndef LIBRA_GPU_SELECTED_FRAME_INCLUDED
#define LIBRA_GPU_SELECTED_FRAME_INCLUDED
#if defined(LIBRA_GPU_COMMITTED_GENERATION)
StructuredBuffer<uint> _LibraSelectedReceipt;
StructuredBuffer<uint> _LibraSelectedSelector;
uint _LibraExpectedSelector;
bool LibraSelectedFrameReady()
{
    uint source = _LibraSelectedReceipt[6];
    uint target = (((source >> 1u) + 1u) << 1u) | ((source & 1u) ^ 1u);
    return _LibraSelectedReceipt[0] == 1u && _LibraExpectedSelector != 0u &&
        _LibraSelectedSelector[0] == _LibraExpectedSelector && target == _LibraExpectedSelector;
}
#endif
#endif
