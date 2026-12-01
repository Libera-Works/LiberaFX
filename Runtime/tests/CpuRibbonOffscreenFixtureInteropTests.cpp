#include "liberafx/LbInterop.h"
#include "liberafx/LbRuntimeResult.h"
#include "liberafx/platform/LbRenderQueue.h"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>
#include <vector>

extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_copy(const std::uint8_t*, std::uint32_t,
    liberafx::RenderVertex*, std::uint32_t, std::uint32_t*, std::uint32_t,
    std::uint32_t*, std::uint32_t*, std::uint64_t*) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_release(std::uint64_t) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_advance_copy(std::uint64_t, double, double,
    liberafx::RenderVertex*, std::uint32_t, std::uint32_t*, std::uint32_t,
    std::uint32_t*, std::uint32_t*, std::uint64_t*) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_acquire_frame(std::uint64_t, std::uint64_t, std::uint64_t*) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_reserve_next(std::uint64_t, std::uint64_t*) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_advance_reserved(std::uint64_t, std::uint64_t, double, double,
    liberafx::RenderVertex*, std::uint32_t, std::uint32_t*, std::uint32_t,
    std::uint32_t*, std::uint32_t*, std::uint64_t*) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_restart(std::uint64_t, const std::uint8_t*, std::uint32_t,
    liberafx::RenderVertex*, std::uint32_t, std::uint32_t*, std::uint32_t,
    std::uint32_t*, std::uint32_t*, std::uint64_t*) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_acquire(std::uint64_t, std::uint64_t*) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_begin(std::uint64_t, std::uint64_t) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_recorded(std::uint64_t, std::uint64_t) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_abandon(std::uint64_t, std::uint64_t) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_complete(std::uint64_t, std::uint64_t) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_close(std::uint64_t) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_stop(std::uint64_t) noexcept;
extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_offscreen_fixture_force(std::uint64_t) noexcept;

static_assert(sizeof(liberafx::RenderVertex) == 9 * sizeof(float), "Unity fixture vertex ABI changed");
static_assert(offsetof(liberafx::RenderVertex, uv) == 3 * sizeof(float), "Unity fixture UV ABI changed");
static_assert(offsetof(liberafx::RenderVertex, color) == 5 * sizeof(float), "Unity fixture color ABI changed");

auto main(int argc, char** argv) -> int
{
    auto vertices = std::array<liberafx::RenderVertex, 1024>{};
    auto indices = std::array<std::uint32_t, 3072>{};
    auto vertexCount = std::uint32_t{77};
    auto indexCount = std::uint32_t{88};
    auto handle = std::uint64_t{99};
    const auto bad = std::array<std::uint8_t, 1>{0};
    auto rejected = libra_cpu_ribbon_offscreen_fixture_copy(bad.data(), 1, vertices.data(), 1024,
        indices.data(), 3072, &vertexCount, &vertexCount, &handle);
    if (rejected == 0 || vertexCount != 77 || indexCount != 88 || handle != 99)
    {
        std::cerr << "Overlapping output counts were accepted or modified.\n";
        return 1;
    }
    rejected = libra_cpu_ribbon_offscreen_fixture_copy(bad.data(), 1, vertices.data(), 1023,
        indices.data(), 3072, &vertexCount, &indexCount, &handle);
    if (rejected == 0 || vertexCount != 77 || indexCount != 88 || handle != 99)
    {
        std::cerr << "Insufficient output was accepted or modified.\n";
        return 1;
    }
    vertices[0].position[0] = 123.0f;
    indices[0] = 456;
    rejected = libra_cpu_ribbon_offscreen_fixture_copy(bad.data(), 1, vertices.data(), 1024,
        indices.data(), 3072, &vertexCount, &indexCount, &handle);
    if (rejected == 0 || vertices[0].position[0] != 123.0f || indices[0] != 456 ||
        vertexCount != 77 || indexCount != 88 || handle != 99)
    {
        std::cerr << "Malformed fixture produced output or modified the caller's buffers.\n";
        return 1;
    }
    if (argc != 2)
    {
        std::cout << "SKIP: pass the compiler-produced CPU Ribbon fixture.\n";
        return 77;
    }
    auto file = std::ifstream(argv[1], std::ios::binary);
    if (!file.good())
    {
        std::cerr << "Cannot open the fixture.\n";
        return 1;
    }
    const auto bytes = std::vector<std::uint8_t>{
        std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (bytes.empty() || bytes.size() > 128u * 1024u * 1024u)
    {
        std::cerr << "Invalid fixture size.\n";
        return 1;
    }
    const auto result = libra_cpu_ribbon_offscreen_fixture_copy(bytes.data(),
        static_cast<std::uint32_t>(bytes.size()), vertices.data(), 1024,
        indices.data(), 3072, &vertexCount, &indexCount, &handle);
    if (result != 0 || vertexCount < 4 || vertexCount > vertices.size() ||
        indexCount < 6 || indexCount > indices.size() || indexCount % 3 != 0 || handle == 0)
    {
        std::cerr << "Private fixture did not produce bounded geometry.\n";
        return 1;
    }
    for (auto index = std::size_t{}; index < indexCount; ++index)
    {
        if (indices[index] >= vertexCount)
        {
            std::cerr << "Private fixture returned an invalid index.\n";
            return 1;
        }
    }
    const auto ok = static_cast<std::int32_t>(liberafx::Result::Ok);
    const auto busy = static_cast<std::int32_t>(liberafx::Result::Busy);
    const auto notReady = static_cast<std::int32_t>(liberafx::Result::NotReady);
    const auto invalid = static_cast<std::int32_t>(liberafx::Result::InvalidHandle);
    auto oldFrameTicket = std::uint64_t{};
    auto newFrameTicket = std::uint64_t{};
    auto frame = std::uint64_t{};
    auto nextVertices = std::array<liberafx::RenderVertex, 1024>{};
    auto nextIndices = std::array<std::uint32_t, 3072>{};
    auto nextVertexCount = std::uint32_t{};
    auto nextIndexCount = std::uint32_t{};
    const auto oldFirstPosition = vertices[0].position[0];
    auto wrongAdvance = std::int32_t{};
    auto advanceThread = std::thread([&] {
        wrongAdvance = libra_cpu_ribbon_offscreen_fixture_advance_copy(handle, 0, 0,
            nextVertices.data(), 1024, nextIndices.data(), 3072, &nextVertexCount, &nextIndexCount, &frame);
    });
    advanceThread.join();
    if (wrongAdvance != busy || nextVertexCount != 0 || nextIndexCount != 0 || frame != 0)
    {
        std::cerr << "A different thread advanced the private playback.\n";
        return 1;
    }
    if (libra_cpu_ribbon_offscreen_fixture_advance_copy(handle, 0, 0, nextVertices.data(), 1024,
            nextIndices.data(), 3072, &nextVertexCount, &nextVertexCount, &frame) !=
            static_cast<std::int32_t>(liberafx::Result::InvalidArgument) ||
        nextVertexCount != 0 || frame != 0)
    {
        std::cerr << "Invalid frame outputs modified state or caller storage.\n";
        return 1;
    }
    if (libra_cpu_ribbon_offscreen_fixture_acquire_frame(handle, 1, &oldFrameTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_begin(handle, oldFrameTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_recorded(handle, oldFrameTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_advance_copy(handle, 1.0 / 60.0, 1.0 / 60.0, nextVertices.data(), 1024,
            nextIndices.data(), 3072, &nextVertexCount, &nextIndexCount, &frame) != ok ||
        frame != 2 || nextVertexCount < 4 || nextIndexCount < 6 ||
        vertices[0].position[0] != oldFirstPosition ||
        libra_cpu_ribbon_offscreen_fixture_acquire_frame(handle, 1, &newFrameTicket) != invalid ||
        libra_cpu_ribbon_offscreen_fixture_acquire_frame(handle, frame, &newFrameTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_begin(handle, newFrameTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_recorded(handle, newFrameTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_complete(handle, newFrameTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_complete(handle, oldFrameTicket) != ok)
    {
        std::cerr << "Independent CPU frame admission or simulated retirement failed.\n";
        return 1;
    }
    // Two bounded slots repeatedly circulate. The previous queued callback
    // must finish recording before the next Host advance starts.
    for (auto iteration = 0u; iteration < 64; ++iteration)
    {
        auto prior = std::uint64_t{};
        auto next = std::uint64_t{};
        auto pendingFrame = std::uint64_t{999};
        if (libra_cpu_ribbon_offscreen_fixture_acquire_frame(handle, frame, &prior) != ok ||
            libra_cpu_ribbon_offscreen_fixture_reserve_next(handle, &next) != ok ||
            libra_cpu_ribbon_offscreen_fixture_begin(handle, next) != notReady ||
            libra_cpu_ribbon_offscreen_fixture_advance_reserved(handle, next, 1.0 / 60.0, 0,
                nextVertices.data(), 1024, nextIndices.data(), 3072,
                &nextVertexCount, &nextIndexCount, &pendingFrame) != busy || pendingFrame != 999 ||
            libra_cpu_ribbon_offscreen_fixture_begin(handle, prior) != ok ||
            libra_cpu_ribbon_offscreen_fixture_recorded(handle, prior) != ok ||
            libra_cpu_ribbon_offscreen_fixture_advance_reserved(handle, next, 1.0 / 60.0, 0,
                nextVertices.data(), 1024, nextIndices.data(), 3072,
                &nextVertexCount, &nextIndexCount, &pendingFrame) != ok ||
            pendingFrame != frame + 1 ||
            libra_cpu_ribbon_offscreen_fixture_begin(handle, next) != ok ||
            libra_cpu_ribbon_offscreen_fixture_recorded(handle, next) != ok ||
            libra_cpu_ribbon_offscreen_fixture_complete(handle, next) != ok ||
            libra_cpu_ribbon_offscreen_fixture_complete(handle, prior) != ok)
        {
            std::cerr << "Bounded playback slot reuse or recording barrier failed.\n";
            return 1;
        }
        frame = pendingFrame;
    }
    auto otherThreadResult = std::int32_t{};
    auto otherThread = std::thread([&] {
        otherThreadResult = libra_cpu_ribbon_offscreen_fixture_release(handle);
    });
    otherThread.join();
    if (otherThreadResult != busy)
    {
        std::cerr << "A different thread released the private fixture Host.\n";
        return 1;
    }

    auto tickets = std::array<std::uint64_t, 16>{};
    for (auto& ticket : tickets)
    {
        if (libra_cpu_ribbon_offscreen_fixture_acquire(handle, &ticket) != ok || !ticket)
        {
            std::cerr << "Ticket reservation failed.\n";
            return 1;
        }
    }
    auto replacement = std::uint64_t{999};
    if (libra_cpu_ribbon_offscreen_fixture_acquire(handle, &replacement) !=
            static_cast<std::int32_t>(liberafx::Result::InsufficientWork) || replacement != 999)
    {
        std::cerr << "Ticket capacity was not bounded.\n";
        return 1;
    }
    if (libra_cpu_ribbon_offscreen_fixture_reserve_next(handle, &replacement) !=
            static_cast<std::int32_t>(liberafx::Result::InsufficientWork) || replacement != 999)
    {
        std::cerr << "Full ticket pool advanced or changed reservation output.\n";
        return 1;
    }
    for (auto index = std::size_t{2}; index < tickets.size(); ++index)
    {
        if (libra_cpu_ribbon_offscreen_fixture_abandon(handle, tickets[index]) != ok)
        {
            std::cerr << "Unqueued ticket abandonment failed.\n";
            return 1;
        }
    }
    if (libra_cpu_ribbon_offscreen_fixture_acquire(handle, &replacement) != ok ||
        replacement == tickets[2] ||
        libra_cpu_ribbon_offscreen_fixture_abandon(handle, tickets[2]) != invalid ||
        libra_cpu_ribbon_offscreen_fixture_begin(handle, replacement) != ok ||
        libra_cpu_ribbon_offscreen_fixture_recorded(handle, replacement) != ok ||
        libra_cpu_ribbon_offscreen_fixture_complete(handle, replacement) != ok)
    {
        std::cerr << "Reused ticket slot or simulated submission failed.\n";
        return 1;
    }
    const auto previous = replacement;
    if (libra_cpu_ribbon_offscreen_fixture_acquire(handle, &replacement) != ok ||
        replacement == previous ||
        libra_cpu_ribbon_offscreen_fixture_complete(handle, previous) != invalid ||
        libra_cpu_ribbon_offscreen_fixture_abandon(handle, replacement) != ok)
    {
        std::cerr << "Resubmission reused a stale identity.\n";
        return 1;
    }

    // Recording is paused across stop to exercise admission and ownership.
    // Completion below simulates an adapter's proof; this test has no GPU.
    auto phase = std::atomic<int>{0};
    auto beginStatus = std::int32_t{};
    auto recordedStatus = std::int32_t{};
    auto recording = std::thread([&] {
        beginStatus = libra_cpu_ribbon_offscreen_fixture_begin(handle, tickets[0]);
        phase.store(1, std::memory_order_release);
        while (phase.load(std::memory_order_acquire) != 2)
        {
            std::this_thread::yield();
        }
        recordedStatus = libra_cpu_ribbon_offscreen_fixture_recorded(handle, tickets[0]);
    });
    while (phase.load(std::memory_order_acquire) != 1)
    {
        std::this_thread::yield();
    }
    const auto stopBusy = libra_cpu_ribbon_offscreen_fixture_stop(handle);
    const auto forceBusy = libra_cpu_ribbon_offscreen_fixture_force(handle);
    const auto releaseBusy = libra_cpu_ribbon_offscreen_fixture_release(handle);
    const auto rejectedBegin = libra_cpu_ribbon_offscreen_fixture_begin(handle, tickets[1]);
    const auto wrongRecorded = libra_cpu_ribbon_offscreen_fixture_recorded(handle, tickets[0]);
    const auto prematureComplete = libra_cpu_ribbon_offscreen_fixture_complete(handle, tickets[0]);
    auto closedReservation = std::uint64_t{123};
    const auto rejectedAcquire = libra_cpu_ribbon_offscreen_fixture_acquire(handle, &closedReservation);
    const auto abandoned = libra_cpu_ribbon_offscreen_fixture_abandon(handle, tickets[1]);
    phase.store(2, std::memory_order_release);
    recording.join();
    if (beginStatus != ok || stopBusy != busy || forceBusy != busy || releaseBusy != busy ||
        rejectedBegin != notReady || wrongRecorded != notReady || prematureComplete != notReady ||
        rejectedAcquire != notReady || closedReservation != 123 || abandoned != ok ||
        recordedStatus != ok)
    {
        std::cerr << "Recording/stop admission barrier failed.\n";
        return 1;
    }
    auto wrongCompletion = std::int32_t{};
    auto completionThread = std::thread([&] {
        wrongCompletion = libra_cpu_ribbon_offscreen_fixture_complete(handle, tickets[0]);
    });
    completionThread.join();
    if (wrongCompletion != notReady ||
        libra_cpu_ribbon_offscreen_fixture_complete(handle, tickets[0]) != ok ||
        libra_cpu_ribbon_offscreen_fixture_complete(handle, tickets[0]) != invalid ||
        libra_cpu_ribbon_offscreen_fixture_stop(handle) != ok ||
        libra_cpu_ribbon_offscreen_fixture_stop(handle) != ok ||
        libra_cpu_ribbon_offscreen_fixture_force(handle) != notReady)
    {
        std::cerr << "Completion or stop transition failed.\n";
        return 1;
    }
    if (libra_cpu_ribbon_offscreen_fixture_release(handle) != 0 ||
        libra_cpu_ribbon_offscreen_fixture_release(handle) == 0)
    {
        std::cerr << "Private fixture Host was not released exactly once.\n";
        return 1;
    }

    // A force request also waits for every admitted consumer.
    handle = 0;
    if (libra_cpu_ribbon_offscreen_fixture_copy(bytes.data(), static_cast<std::uint32_t>(bytes.size()),
            vertices.data(), 1024, indices.data(), 3072, &vertexCount, &indexCount, &handle) != ok)
    {
        std::cerr << "Cannot create force fixture.\n";
        return 1;
    }
    auto closedTicket = std::uint64_t{};
    if (libra_cpu_ribbon_offscreen_fixture_acquire(handle, &closedTicket) != ok)
    {
        std::cerr << "Cannot reserve close fixture ticket.\n";
        return 1;
    }
    auto wrongAbandon = std::int32_t{};
    auto abandonThread = std::thread([&] {
        wrongAbandon = libra_cpu_ribbon_offscreen_fixture_abandon(handle, closedTicket);
    });
    abandonThread.join();
    if (wrongAbandon != notReady || libra_cpu_ribbon_offscreen_fixture_close(handle) != ok ||
        libra_cpu_ribbon_offscreen_fixture_begin(handle, closedTicket) != notReady ||
        libra_cpu_ribbon_offscreen_fixture_abandon(handle, closedTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_release(handle) != ok)
    {
        std::cerr << "Closed admission or owner-only abandonment failed.\n";
        return 1;
    }
    handle = 0;
    auto reservedAtStop = std::uint64_t{};
    if (libra_cpu_ribbon_offscreen_fixture_copy(bytes.data(), static_cast<std::uint32_t>(bytes.size()),
            vertices.data(), 1024, indices.data(), 3072, &vertexCount, &indexCount, &handle) != ok ||
        libra_cpu_ribbon_offscreen_fixture_reserve_next(handle, &reservedAtStop) != ok ||
        libra_cpu_ribbon_offscreen_fixture_stop(handle) != busy ||
        libra_cpu_ribbon_offscreen_fixture_advance_reserved(handle, reservedAtStop, 0, 0,
            nextVertices.data(), 1024, nextIndices.data(), 3072, &nextVertexCount, &nextIndexCount,
            &frame) != notReady ||
        libra_cpu_ribbon_offscreen_fixture_abandon(handle, reservedAtStop) != ok ||
        libra_cpu_ribbon_offscreen_fixture_release(handle) != ok)
    {
        std::cerr << "A stop failed to close a next-frame reservation.\n";
        return 1;
    }
    handle = 0;
    if (libra_cpu_ribbon_offscreen_fixture_copy(bytes.data(), static_cast<std::uint32_t>(bytes.size()),
            vertices.data(), 1024, indices.data(), 3072, &vertexCount, &indexCount, &handle) != ok)
    {
        std::cerr << "Cannot recreate force fixture.\n";
        return 1;
    }
    auto first = std::uint64_t{};
    auto second = std::uint64_t{};
    auto deniedRestart = std::uint64_t{91};
    if (libra_cpu_ribbon_offscreen_fixture_acquire(handle, &first) != ok ||
        libra_cpu_ribbon_offscreen_fixture_acquire(handle, &second) != ok ||
        libra_cpu_ribbon_offscreen_fixture_begin(handle, first) != ok ||
        libra_cpu_ribbon_offscreen_fixture_recorded(handle, first) != ok ||
        libra_cpu_ribbon_offscreen_fixture_begin(handle, second) != ok ||
        libra_cpu_ribbon_offscreen_fixture_recorded(handle, second) != ok ||
        libra_cpu_ribbon_offscreen_fixture_force(handle) != busy ||
        libra_cpu_ribbon_offscreen_fixture_restart(handle, bytes.data(), static_cast<std::uint32_t>(bytes.size()),
            nextVertices.data(), 1024, nextIndices.data(), 3072, &nextVertexCount, &nextIndexCount,
            &deniedRestart) != busy || deniedRestart != 91 ||
        libra_cpu_ribbon_offscreen_fixture_stop(handle) != busy ||
        libra_cpu_ribbon_offscreen_fixture_complete(handle, first) != ok ||
        libra_cpu_ribbon_offscreen_fixture_force(handle) != busy ||
        libra_cpu_ribbon_offscreen_fixture_complete(handle, second) != ok ||
        libra_cpu_ribbon_offscreen_fixture_force(handle) != ok ||
        libra_cpu_ribbon_offscreen_fixture_release(handle) != ok ||
        libra_cpu_ribbon_offscreen_fixture_begin(handle, second) != invalid)
    {
        std::cerr << "Force/consumer retirement transition failed.\n";
        return 1;
    }
    // Reset is expressed as two distinct private handles: close the old
    // generation first, retain its submitted draw, then create a new Host.
    auto oldHandle = std::uint64_t{};
    auto newHandle = std::uint64_t{};
    auto duplicateHandle = std::uint64_t{91};
    auto newTicket = std::uint64_t{};
    auto queued = std::uint64_t{};
    auto submitted = std::uint64_t{};
    if (libra_cpu_ribbon_offscreen_fixture_copy(bytes.data(), static_cast<std::uint32_t>(bytes.size()),
            vertices.data(), 1024, indices.data(), 3072, &vertexCount, &indexCount, &oldHandle) != ok ||
        libra_cpu_ribbon_offscreen_fixture_acquire_frame(oldHandle, 1, &submitted) != ok ||
        libra_cpu_ribbon_offscreen_fixture_acquire_frame(oldHandle, 1, &queued) != ok ||
        libra_cpu_ribbon_offscreen_fixture_begin(oldHandle, submitted) != ok ||
        libra_cpu_ribbon_offscreen_fixture_recorded(oldHandle, submitted) != ok ||
        libra_cpu_ribbon_offscreen_fixture_restart(oldHandle, bytes.data(), static_cast<std::uint32_t>(bytes.size()),
            nextVertices.data(), 1024, nextIndices.data(), 3072, &nextVertexCount, &nextIndexCount,
            &newHandle) != ok || !newHandle || newHandle == oldHandle ||
        libra_cpu_ribbon_offscreen_fixture_restart(oldHandle, bytes.data(), static_cast<std::uint32_t>(bytes.size()),
            nextVertices.data(), 1024, nextIndices.data(), 3072, &nextVertexCount, &nextIndexCount,
            &duplicateHandle) != notReady || duplicateHandle != 91 ||
        libra_cpu_ribbon_offscreen_fixture_begin(oldHandle, queued) != notReady ||
        libra_cpu_ribbon_offscreen_fixture_abandon(oldHandle, queued) != ok ||
        libra_cpu_ribbon_offscreen_fixture_release(oldHandle) != busy ||
        libra_cpu_ribbon_offscreen_fixture_acquire_frame(newHandle, 1, &newTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_begin(newHandle, newTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_recorded(newHandle, newTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_complete(newHandle, newTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_complete(oldHandle, submitted) != ok ||
        libra_cpu_ribbon_offscreen_fixture_release(oldHandle) != ok ||
        libra_cpu_ribbon_offscreen_fixture_release(newHandle) != ok)
    {
        std::cerr << "Generation replacement or old consumer retention failed.\n";
        return 1;
    }
    auto closedHandle = std::uint64_t{};
    auto closedTicket2 = std::uint64_t{};
    auto failedReplacement = std::uint64_t{55};
    if (libra_cpu_ribbon_offscreen_fixture_copy(bytes.data(), static_cast<std::uint32_t>(bytes.size()),
            vertices.data(), 1024, indices.data(), 3072, &vertexCount, &indexCount, &closedHandle) != ok ||
        libra_cpu_ribbon_offscreen_fixture_acquire_frame(closedHandle, 1, &closedTicket2) != ok ||
        libra_cpu_ribbon_offscreen_fixture_restart(closedHandle, bad.data(), bad.size(),
            nextVertices.data(), 1024, nextIndices.data(), 3072, &nextVertexCount, &nextIndexCount,
            &failedReplacement) == ok || failedReplacement != 55 ||
        libra_cpu_ribbon_offscreen_fixture_begin(closedHandle, closedTicket2) != notReady ||
        libra_cpu_ribbon_offscreen_fixture_restart(closedHandle, bytes.data(), static_cast<std::uint32_t>(bytes.size()),
            nextVertices.data(), 1024, nextIndices.data(), 3072, &nextVertexCount, &nextIndexCount,
            &failedReplacement) != notReady ||
        libra_cpu_ribbon_offscreen_fixture_abandon(closedHandle, closedTicket2) != ok ||
        libra_cpu_ribbon_offscreen_fixture_release(closedHandle) != ok)
    {
        std::cerr << "Failed restart reopened or retried its old generation.\n";
        return 1;
    }
    // Repeated resets retain each submitted predecessor until simulated
    // completion; the replacement never reuses its predecessor's handle.
    auto generation = std::uint64_t{};
    if (libra_cpu_ribbon_offscreen_fixture_copy(bytes.data(), static_cast<std::uint32_t>(bytes.size()),
            vertices.data(), 1024, indices.data(), 3072, &vertexCount, &indexCount, &generation) != ok)
    {
        std::cerr << "Cannot create repeated-reset fixture.\n";
        return 1;
    }
    for (auto iteration = 0u; iteration < 8; ++iteration)
    {
        auto oldTicket = std::uint64_t{};
        auto newGeneration = std::uint64_t{};
        auto newTicket2 = std::uint64_t{};
        if (libra_cpu_ribbon_offscreen_fixture_acquire_frame(generation, 1, &oldTicket) != ok ||
            libra_cpu_ribbon_offscreen_fixture_begin(generation, oldTicket) != ok ||
            libra_cpu_ribbon_offscreen_fixture_recorded(generation, oldTicket) != ok ||
            libra_cpu_ribbon_offscreen_fixture_restart(generation, bytes.data(), static_cast<std::uint32_t>(bytes.size()),
                nextVertices.data(), 1024, nextIndices.data(), 3072, &nextVertexCount, &nextIndexCount,
                &newGeneration) != ok || !newGeneration || newGeneration == generation ||
            libra_cpu_ribbon_offscreen_fixture_release(generation) != busy ||
            libra_cpu_ribbon_offscreen_fixture_acquire_frame(newGeneration, 1, &newTicket2) != ok ||
            libra_cpu_ribbon_offscreen_fixture_begin(newGeneration, newTicket2) != ok ||
            libra_cpu_ribbon_offscreen_fixture_recorded(newGeneration, newTicket2) != ok ||
            libra_cpu_ribbon_offscreen_fixture_complete(newGeneration, newTicket2) != ok ||
            libra_cpu_ribbon_offscreen_fixture_complete(generation, oldTicket) != ok ||
            libra_cpu_ribbon_offscreen_fixture_release(generation) != ok ||
            libra_cpu_ribbon_offscreen_fixture_begin(generation, oldTicket) != invalid)
        {
            std::cerr << "Repeated reset lost or prematurely released a submitted predecessor.\n";
            return 1;
        }
        generation = newGeneration;
    }
    if (libra_cpu_ribbon_offscreen_fixture_release(generation) != ok)
    {
        std::cerr << "Final repeated-reset generation did not release.\n";
        return 1;
    }
    auto failedHandle = std::uint64_t{};
    auto failedTicket = std::uint64_t{};
    frame = 777;
    nextVertexCount = 73;
    nextIndexCount = 81;
    if (libra_cpu_ribbon_offscreen_fixture_copy(bytes.data(), static_cast<std::uint32_t>(bytes.size()),
            vertices.data(), 1024, indices.data(), 3072, &vertexCount, &indexCount, &failedHandle) != ok ||
        libra_cpu_ribbon_offscreen_fixture_acquire_frame(failedHandle, 1, &failedTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_begin(failedHandle, failedTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_recorded(failedHandle, failedTicket) != ok ||
        libra_cpu_ribbon_offscreen_fixture_advance_copy(failedHandle, -1, 0,
            nextVertices.data(), 1024, nextIndices.data(), 3072, &nextVertexCount, &nextIndexCount,
            &frame) == ok || nextVertexCount != 73 || nextIndexCount != 81 || frame != 777 ||
        libra_cpu_ribbon_offscreen_fixture_complete(failedHandle, failedTicket) != busy ||
        libra_cpu_ribbon_offscreen_fixture_stop(failedHandle) != notReady ||
        libra_cpu_ribbon_offscreen_fixture_release(failedHandle) != notReady)
    {
        std::cerr << "Failed frame did not quarantine its generation and submitted ticket.\n";
        return 1;
    }
    // This ticket represents no actual GPU work: the quarantined test record
    // intentionally remains alive until this isolated test process exits.
    return 0;
}
