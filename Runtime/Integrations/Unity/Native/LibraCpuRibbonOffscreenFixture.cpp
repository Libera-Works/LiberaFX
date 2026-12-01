// Optional Unity C ABI for the portable private offscreen fixture.
#include "liberafx/internal/LbCpuRibbonOffscreenFixture.h"
#include "liberafx/LbInterop.h"

extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_copy(const std::uint8_t* bytes, std::uint32_t byteCount,
    liberafx::RenderVertex* vertices, std::uint32_t vertexCapacity,
    std::uint32_t* indices, std::uint32_t indexCapacity,
    std::uint32_t* vertexCount, std::uint32_t* indexCount, std::uint64_t* handle) noexcept
{
    return liberafx::topology::cpuRibbonFixtureCopy(bytes, byteCount, vertices, vertexCapacity,
        indices, indexCapacity, vertexCount, indexCount, handle);
}

extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_release(std::uint64_t handle) noexcept
{
    return liberafx::topology::cpuRibbonFixtureRelease(handle);
}

extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_advance_copy(std::uint64_t handle, double at, double delta,
    liberafx::RenderVertex* vertices, std::uint32_t vertexCapacity, std::uint32_t* indices,
    std::uint32_t indexCapacity, std::uint32_t* vertexCount, std::uint32_t* indexCount,
    std::uint64_t* frame) noexcept
{
    return liberafx::topology::cpuRibbonFixtureAdvanceCopy(handle, at, delta, vertices,
        vertexCapacity, indices, indexCapacity, vertexCount, indexCount, frame);
}
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_restart(std::uint64_t oldHandle,
    const std::uint8_t* bytes, std::uint32_t byteCount,
    liberafx::RenderVertex* vertices, std::uint32_t vertexCapacity, std::uint32_t* indices,
    std::uint32_t indexCapacity, std::uint32_t* vertexCount, std::uint32_t* indexCount,
    std::uint64_t* newHandle) noexcept
{
    return liberafx::topology::cpuRibbonFixtureRestart(oldHandle, bytes, byteCount, vertices,
        vertexCapacity, indices, indexCapacity, vertexCount, indexCount, newHandle);
}
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_acquire_frame(
    std::uint64_t handle, std::uint64_t frame, std::uint64_t* ticket) noexcept
{
    return liberafx::topology::cpuRibbonFixtureAcquireFrame(handle, frame, ticket);
}
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_reserve_next(std::uint64_t handle, std::uint64_t* ticket) noexcept
{
    return liberafx::topology::cpuRibbonFixtureReserveNext(handle, ticket);
}
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_advance_reserved(std::uint64_t handle, std::uint64_t ticket,
    double at, double delta, liberafx::RenderVertex* vertices, std::uint32_t vertexCapacity,
    std::uint32_t* indices, std::uint32_t indexCapacity, std::uint32_t* vertexCount,
    std::uint32_t* indexCount, std::uint64_t* frame) noexcept
{
    return liberafx::topology::cpuRibbonFixtureAdvanceReserved(handle, ticket, at, delta, vertices,
        vertexCapacity, indices, indexCapacity, vertexCount, indexCount, frame);
}

extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_acquire(std::uint64_t handle, std::uint64_t* ticket) noexcept
{
    return liberafx::topology::cpuRibbonFixtureAcquire(handle, ticket);
}
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_begin(std::uint64_t handle, std::uint64_t ticket) noexcept
{
    return liberafx::topology::cpuRibbonFixtureBegin(handle, ticket);
}
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_recorded(std::uint64_t handle, std::uint64_t ticket) noexcept
{
    return liberafx::topology::cpuRibbonFixtureRecorded(handle, ticket);
}
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_abandon(std::uint64_t handle, std::uint64_t ticket) noexcept
{
    return liberafx::topology::cpuRibbonFixtureAbandon(handle, ticket);
}
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_complete(std::uint64_t handle, std::uint64_t ticket) noexcept
{
    return liberafx::topology::cpuRibbonFixtureComplete(handle, ticket);
}
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_close(std::uint64_t handle) noexcept
{
    return liberafx::topology::cpuRibbonFixtureClose(handle);
}
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_stop(std::uint64_t handle) noexcept
{
    return liberafx::topology::cpuRibbonFixtureStop(handle);
}
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_force(std::uint64_t handle) noexcept
{
    return liberafx::topology::cpuRibbonFixtureForce(handle);
}
