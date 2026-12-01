// Optional private Unity bridge. It never submits engine commands or owns
// Unity objects. Success is a CPU-copy acknowledgement, not GPU completion.
#include "liberafx/LbInterop.h"
#include "liberafx/internal/LbCpuRibbonEngineSessionInternal.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace {
using namespace liberafx;
using namespace liberafx::topology;
using namespace liberafx::topology::internal;

struct Record final {
    std::thread::id thread;
    std::unique_ptr<CpuRibbonEngineSession> session;
    bool failed = false;
};
auto records = std::unordered_map<std::uint64_t, Record>{};
auto recordsMutex = std::mutex{};
auto nextHandle = std::uint64_t{};

struct Span final {
    std::uintptr_t begin = 0, end = 0;
};

auto span(const void* pointer, std::size_t count, std::size_t element,
    std::size_t alignment, Span& output) noexcept -> bool
{
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    const auto maximum = (std::numeric_limits<std::uintptr_t>::max)();
    if (!pointer || begin % alignment || count > maximum / element ||
        count * element > maximum - begin)
    {
        return false;
    }
    output = {begin, begin + count * element};
    return true;
}

template<std::size_t N>
auto disjoint(const std::array<Span, N>& spans) noexcept -> bool
{
    for (auto first = std::size_t{}; first < N; ++first)
    {
        for (auto second = first + 1; second < N; ++second)
        {
            if (spans[first].begin < spans[second].end && spans[second].begin < spans[first].end)
            {
                return false;
            }
        }
    }
    return true;
}

auto find(std::uint64_t handle) noexcept -> Record*
{
    const auto found = records.find(handle);
    return found == records.end() || found->second.thread != std::this_thread::get_id()
        ? nullptr : &found->second;
}

auto drainEmpty(CpuRibbonEngineSession& session) noexcept -> Result
{
    auto host = SpawnableHostEvent{};
    auto game = NamedIoEvent{};
    auto serial = std::uint64_t{};
    auto available = false;
    auto result = session.peekHostEvent(host, serial, available);
    if (result != Result::Ok || available)
    {
        return result == Result::Ok ? Result::UnsupportedBinary : result;
    }
    result = session.peekGameIoEvent(game, serial, available);
    if (result != Result::Ok || available)
    {
        return result == Result::Ok ? Result::UnsupportedBinary : result;
    }
    return Result::Ok;
}
}

extern "C" LIBRA_INTEROP_API std::uint32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_engine_session_abi() noexcept
{
    return 1;
}

static auto createSession(const std::uint8_t* bytes, std::uint64_t byteCount,
    const std::uint8_t* projectId, std::uint64_t* handle, bool diagnostic) noexcept -> std::int32_t
{
    if (!bytes || !byteCount || byteCount > 128u * 1024u * 1024u || !projectId || !handle)
    {
        return static_cast<std::int32_t>(Result::InvalidArgument);
    }
    auto spans = std::array<Span, 3>{};
    if (!span(bytes, static_cast<std::size_t>(byteCount), 1, 1, spans[0]) ||
        !span(projectId, 16, 1, 1, spans[1]) ||
        !span(handle, 1, sizeof(*handle), alignof(std::uint64_t), spans[2]) || !disjoint(spans))
    {
        return static_cast<std::int32_t>(Result::InvalidArgument);
    }
    *handle = 0;
    try
    {
        auto session = std::unique_ptr<CpuRibbonEngineSession>{};
        const auto result = CpuRibbonEngineSession::create(bytes, static_cast<std::size_t>(byteCount),
            "Unity", "unity.asset-guid-local-id.v1", projectId, CoordinateBasis::unity(), session, diagnostic);
        if (result != Result::Ok)
        {
            return static_cast<std::int32_t>(result);
        }
        auto lock = std::lock_guard<std::mutex>{recordsMutex};
        if (nextHandle == (std::numeric_limits<std::uint64_t>::max)())
        {
            auto shutdown = Result::NotReady;
            (void)session->close(shutdown);
            return static_cast<std::int32_t>(Result::CounterOverflow);
        }
        const auto id = ++nextHandle;
        records.emplace(id, Record{std::this_thread::get_id(), std::move(session)});
        *handle = id;
        return static_cast<std::int32_t>(Result::Ok);
    }
    catch (...)
    {
        return static_cast<std::int32_t>(Result::InsufficientWork);
    }
}

extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_engine_session_create(const std::uint8_t* bytes, std::uint64_t byteCount,
    const std::uint8_t* projectId, std::uint64_t* handle) noexcept
{
    return createSession(bytes, byteCount, projectId, handle, false);
}

extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_engine_session_create_diagnostic(const std::uint8_t* bytes, std::uint64_t byteCount,
    const std::uint8_t* projectId, std::uint64_t* handle) noexcept
{
    return createSession(bytes, byteCount, projectId, handle, true);
}

extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_engine_session_info(std::uint64_t handle, std::uint8_t* resourceId,
    char* binding, std::uint32_t bindingCapacity, std::uint32_t* vertexCapacity,
    std::uint32_t* indexCapacity) noexcept
{
    if (!resourceId || !binding || !vertexCapacity || !indexCapacity)
    {
        return static_cast<std::int32_t>(Result::InvalidArgument);
    }
    auto spans = std::array<Span, 4>{};
    if (!span(resourceId, 16, 1, 1, spans[0]) || !span(binding, bindingCapacity, 1, 1, spans[1]) ||
        !span(vertexCapacity, 1, sizeof(*vertexCapacity), alignof(std::uint32_t), spans[2]) ||
        !span(indexCapacity, 1, sizeof(*indexCapacity), alignof(std::uint32_t), spans[3]) ||
        !disjoint(spans))
    {
        return static_cast<std::int32_t>(Result::InvalidArgument);
    }
    try
    {
    auto lock = std::lock_guard<std::mutex>{recordsMutex};
    auto* record = find(handle);
    if (!record)
    {
        return static_cast<std::int32_t>(Result::InvalidHandle);
    }
    if (record->failed)
    {
        return static_cast<std::int32_t>(Result::NotReady);
    }
    const auto& descriptor = record->session->descriptor();
    if (descriptor.materialBinding.size() + 1 > bindingCapacity)
    {
        return static_cast<std::int32_t>(Result::InsufficientWork);
    }
    std::copy(descriptor.materialResourceId.begin(), descriptor.materialResourceId.end(), resourceId);
    std::memcpy(binding, descriptor.materialBinding.c_str(), descriptor.materialBinding.size() + 1);
    *vertexCapacity = static_cast<std::uint32_t>(record->session->vertexCapacity());
    *indexCapacity = static_cast<std::uint32_t>(record->session->indexCapacity());
    return static_cast<std::int32_t>(Result::Ok);
    }
    catch (...)
    {
        return static_cast<std::int32_t>(Result::NotReady);
    }
}

extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_engine_session_advance(std::uint64_t handle, double at, double delta,
    RenderVertex* vertices, std::uint32_t vertexCapacity, std::uint32_t* indices,
    std::uint32_t indexCapacity, std::uint32_t* vertexCount, std::uint32_t* indexCount,
    std::uint64_t* serial) noexcept
{
    if (!vertices || !indices || !vertexCount || !indexCount || !serial)
    {
        return static_cast<std::int32_t>(Result::InvalidArgument);
    }
    auto spans = std::array<Span, 5>{};
    if (!span(vertices, vertexCapacity, sizeof(*vertices), alignof(RenderVertex), spans[0]) ||
        !span(indices, indexCapacity, sizeof(*indices), alignof(std::uint32_t), spans[1]) ||
        !span(vertexCount, 1, sizeof(*vertexCount), alignof(std::uint32_t), spans[2]) ||
        !span(indexCount, 1, sizeof(*indexCount), alignof(std::uint32_t), spans[3]) ||
        !span(serial, 1, sizeof(*serial), alignof(std::uint64_t), spans[4]) || !disjoint(spans))
    {
        return static_cast<std::int32_t>(Result::InvalidArgument);
    }
    *vertexCount = 0;
    *indexCount = 0;
    *serial = 0;
    try
    {
    auto lock = std::lock_guard<std::mutex>{recordsMutex};
    auto* record = find(handle);
    if (!record)
    {
        return static_cast<std::int32_t>(Result::InvalidHandle);
    }
    if (record->failed)
    {
        return static_cast<std::int32_t>(Result::NotReady);
    }
    auto draw = DrawCommand{};
    draw.material.value = 1; // Queue-local token only, never an engine asset or fallback.
    auto writtenVertices = std::size_t{}, writtenIndices = std::size_t{};
    auto stamp = CpuRibbonCpuStamp{};
    auto result = record->session->advanceCopy(0, at, delta, draw, vertices, vertexCapacity,
        indices, indexCapacity, writtenVertices, writtenIndices, stamp);
    if (result == Result::Ok)
    {
        result = drainEmpty(*record->session);
    }
    if (result != Result::Ok)
    {
        if (result != Result::InvalidArgument && result != Result::Busy)
        {
            record->failed = true;
        }
        return static_cast<std::int32_t>(result);
    }
    *vertexCount = static_cast<std::uint32_t>(writtenVertices);
    *indexCount = static_cast<std::uint32_t>(writtenIndices);
    *serial = stamp.copySerial;
    return static_cast<std::int32_t>(Result::Ok);
    }
    catch (...)
    {
        return static_cast<std::int32_t>(Result::NotReady);
    }
}

extern "C" LIBRA_INTEROP_API std::int32_t LIBRA_INTEROP_CALL
libra_cpu_ribbon_engine_session_close(std::uint64_t handle, std::int32_t* shutdownResult) noexcept
{
    if (!shutdownResult)
    {
        return static_cast<std::int32_t>(Result::InvalidArgument);
    }
    try
    {
    auto lock = std::lock_guard<std::mutex>{recordsMutex};
    auto* record = find(handle);
    if (!record)
    {
        return static_cast<std::int32_t>(Result::InvalidHandle);
    }
    auto shutdown = Result::NotReady;
    const auto result = record->session->close(shutdown);
    if (result == Result::Ok)
    {
        *shutdownResult = static_cast<std::int32_t>(shutdown);
        records.erase(handle);
    }
    return static_cast<std::int32_t>(result);
    }
    catch (...)
    {
        return static_cast<std::int32_t>(Result::NotReady);
    }
}
