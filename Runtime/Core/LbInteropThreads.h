#pragma once
// #251: LiberaParallelFor / LiberaWorkerThreadsHandle to Core's Threads (LbInteropThreads.cpp).
#include "LbInteropInternal.h"
#include "liberafx/LbInteropPlayback.h"
#include "liberafx/platform/LbThreads.h"

namespace liberafx::interop_detail {
// Form A (function non-null, lanes 1..16) or form B (handle non-zero); neither = one thread. The Threads stay valid
// for the life of the library.
auto toThreads(std::uint32_t lanes, LiberaParallelFor function, void* user, LiberaWorkerThreadsHandle handle,
               Threads& out) -> LiberaResult;
// #259: LiberaThreads (NULL = one thread, nothing in the background).
auto toThreads(const LiberaThreads* threads, Threads& out) -> LiberaResult;
} // namespace liberafx::interop_detail
