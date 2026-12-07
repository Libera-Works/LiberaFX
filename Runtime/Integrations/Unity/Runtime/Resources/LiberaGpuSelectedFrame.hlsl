#ifndef LIBERA_GPU_SELECTED_FRAME_INCLUDED
#define LIBERA_GPU_SELECTED_FRAME_INCLUDED
#if defined(LIBERA_GPU_COMMITTED_GENERATION)
StructuredBuffer<uint> _LiberaSelectedReceipt;
StructuredBuffer<uint> _LiberaSelectedSelector;
uint _LiberaExpectedSelector;
bool LiberaSelectedFrameReady()
{
    uint source = _LiberaSelectedReceipt[6];
    uint target = (((source >> 1u) + 1u) << 1u) | ((source & 1u) ^ 1u);
    return _LiberaSelectedReceipt[0] == 1u && _LiberaExpectedSelector != 0u &&
        _LiberaSelectedSelector[0] == _LiberaExpectedSelector && target == _LiberaExpectedSelector;
}
#endif
#endif
