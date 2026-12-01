#pragma once

#include "liberafx/LbVfxRuntime.h"
#include "liberafx/platform/LbRenderQueue.h"
#include <cstdint>

namespace liberafx::topology {
// Internal, isolated fixture only; not an authored renderer or Host API.
// Copy acceptance is CPU-only. Keep the handle alive until all consumers are
// closed and their actual GPU use is complete. All submissions must reserve a
// ticket before enqueueing engine work. begin/recorded may run on the recording
// thread; acquire/abandon/close/complete/stop/force/release run on the owner thread.
// complete is legal only after the adapter has independently established GPU
// completion; it is not itself a GPU fence. An unrecorded ticket can be
// abandoned only after its queued callback has ended and the adapter has
// proved completion of any other GPU work associated with that callback.
// Failure/unknown submission must retain the ticket and engine cohort.
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureCopy(const std::uint8_t* bytes, std::uint32_t byteCount,
    RenderVertex* vertices, std::uint32_t vertexCapacity, std::uint32_t* indices,
    std::uint32_t indexCapacity, std::uint32_t* vertexCount, std::uint32_t* indexCount,
    std::uint64_t* handle) noexcept -> std::int32_t;
// Copy creates frame 1. AdvanceCopy mutates only the private owner-thread
// playback and returns an independent CPU copy with the next frame serial.
// Previously copied frames must already have tickets; their buffers remain
// adapter-owned until real GPU completion. On any post-advance failure the
// generation is quarantined, with no usable output.
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureAdvanceCopy(std::uint64_t handle, double at, double delta,
    RenderVertex* vertices, std::uint32_t vertexCapacity, std::uint32_t* indices,
    std::uint32_t indexCapacity, std::uint32_t* vertexCount, std::uint32_t* indexCount,
    std::uint64_t* frame) noexcept -> std::int32_t;
// Bounded pump path: reserve a next-frame ticket before advancing. Reservation
// fails without mutating playback if no ticket is available. AdvanceReserved
// requires all older queued recordings to have reached Submitted (otherwise
// Busy before advance), and turns the reservation into an issued draw ticket.
// The adapter must also reserve its own finite engine-resource slot first.
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureReserveNext(std::uint64_t handle,
    std::uint64_t* ticket) noexcept -> std::int32_t;
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureAdvanceReserved(std::uint64_t handle, std::uint64_t ticket,
    double at, double delta, RenderVertex* vertices, std::uint32_t vertexCapacity,
    std::uint32_t* indices, std::uint32_t indexCapacity, std::uint32_t* vertexCount,
    std::uint32_t* indexCount, std::uint64_t* frame) noexcept -> std::int32_t;
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureAcquireFrame(std::uint64_t handle, std::uint64_t frame,
    std::uint64_t* ticket) noexcept -> std::int32_t;
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureAcquire(std::uint64_t handle, std::uint64_t* ticket) noexcept -> std::int32_t;
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureBegin(std::uint64_t handle, std::uint64_t ticket) noexcept -> std::int32_t;
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureRecorded(std::uint64_t handle, std::uint64_t ticket) noexcept -> std::int32_t;
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureAbandon(std::uint64_t handle, std::uint64_t ticket) noexcept -> std::int32_t;
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureComplete(std::uint64_t handle, std::uint64_t ticket) noexcept -> std::int32_t;
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureClose(std::uint64_t handle) noexcept -> std::int32_t;
// Stop/force close admission immediately. Busy means a previously reserved
// callback or GPU submission still owns a ticket; retry the same action only
// after its actual completion. Opposite pending actions are rejected.
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureStop(std::uint64_t handle) noexcept -> std::int32_t;
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureForce(std::uint64_t handle) noexcept -> std::int32_t;
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureRelease(std::uint64_t handle) noexcept -> std::int32_t;
// Closes the old generation first, then creates a distinct new private Host.
// The old handle remains the caller's responsibility, including outstanding
// GPU tickets. Engine-specific future submission paths must also be closed
// before publishing the replacement. Failure never reopens the old handle.
LIBRA_RUNTIME_CORE_API auto cpuRibbonFixtureRestart(std::uint64_t oldHandle,
    const std::uint8_t* bytes, std::uint32_t byteCount,
    RenderVertex* vertices, std::uint32_t vertexCapacity, std::uint32_t* indices,
    std::uint32_t indexCapacity, std::uint32_t* vertexCount, std::uint32_t* indexCount,
    std::uint64_t* newHandle) noexcept -> std::int32_t;
}
