#pragma once
// What the C functions of read-backs, payloads and work lists share.
#include "liberafx/Readbacks.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Gpu/LbGpuSource.h"

#include <memory>

struct LiberaGpuSource final
{
    std::shared_ptr<liberafx::gpu::GpuSource> source;
};

namespace liberafx::interop_detail
{
// The description behind a handle, which is not null (LbInteropGpuPayload.cpp).
auto gpuPayloadOf(LiberaGpuPayloadHandle handle) noexcept -> const gpu_payload::ScopePayload&;
// Any thread, 0: loneReadbacks; null: there is no such world (LbInteropEffectWorld.cpp).
auto findReadbacks(LiberaEffectWorldHandle world) -> std::shared_ptr<gpu::Readbacks>;
} // namespace liberafx::interop_detail
