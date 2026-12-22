#include "liberafx/engine/Gpu/LbGpuVerificationInterop.h"
#include "liberafx/engine/Gpu/LbGpuVerificationHost.h"
#include "liberafx/engine/Gpu/LbGpuVerificationTopology.h"
#include <mutex>
#include <cmath>
#include <cstring>
#include <limits>
#include <thread>
#include <unordered_map>

namespace liberafx::gpu::verification_interop {
using Frame = VerificationHostFrame::Frame;
struct Record final {
    Frame frame;
    std::thread::id thread;
    VerificationTopologyFrame::Frame topology;
};
static auto mutex = std::mutex{};
static auto records = std::unordered_map<std::uint64_t, Record>{};

static auto find(std::uint64_t handle, Frame& frame) -> Result
{
    const auto entry = records.find(handle);
    if (entry == records.end())
    {
        return Result::InvalidHandle;
    }
    if (entry->second.thread != std::this_thread::get_id())
    {
        return Result::Busy;
    }
    frame = entry->second.frame;
    return Result::Ok;
}

static auto store(Frame frame, std::uint64_t* output, LiberaGpuVerificationHostSnapshot* snapshot) -> Result
{
    const auto serial = allocateRecordedNonce();
    if (serial == 0)
    {
        return Result::NotReady;
    }
    const auto handle = serial | (std::uint64_t{1} << 63); // Separate from ordinary low-valued Host handles.
    const auto stamp = frame->stamp();
    const auto clock = frame->clock();
    const auto state = LiberaGpuVerificationHostSnapshot{stamp.generation, stamp.revision,
        stamp.inputRevision, stamp.scopeRevision, clock.realTime, clock.realDelta,
        clock.effectTime, clock.effectDelta, clock.timeScale, std::uint32_t(frame->pendingEvents()),
        (frame->terminal() ? 1u : 0u) | (frame->eventScenario() ? 2u : 0u) |
        (frame->rootControl() ? 4u : 0u)};
    records.emplace(handle, Record{std::move(frame), std::this_thread::get_id()});
    *output = handle;
    *snapshot = state; // Outputs unchanged on allocation/failure.
    return Result::Ok;
}

template<class Operation>
static auto guarded(Operation operation) noexcept -> std::int32_t
{
    try
    {
        const auto lock = std::lock_guard<std::mutex>(mutex);
        return std::int32_t(operation());
    }
    catch (const std::bad_alloc&)
    {
        return std::int32_t(Result::InsufficientWork);
    }
    catch (...)
    {
        return std::int32_t(Result::NotReady);
    }
}
} // namespace liberafx::gpu::verification_interop

using namespace liberafx::gpu::verification_interop;

extern "C" {
uint32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_abi_version(void)
{
    return 3;
}
uint32_t LIBERA_INTEROP_CALL libera_gpu_control_clock_abi_version(void)
{
    return 1;
}
static int32_t validateControl(uint64_t candidate, uint64_t selected,
    uint64_t revision, const uint32_t* actual, const uint32_t* expected, bool root)
{
    return guarded([&]()
    {
        if (!actual || !expected)
        {
            return liberafx::Result::InvalidArgument;
        }
        auto source = Frame{}, next = Frame{};
        auto result = find(selected, source);
        if (result != liberafx::Result::Ok)
        {
            return result;
        }
        result = find(candidate, next);
        if (result != liberafx::Result::Ok)
        {
            return result;
        }
        const auto clock = next->clock();
        const auto oldClock = source->clock();
        const auto stamp = next->stamp();
        auto time = float{};
        std::memcpy(&time, actual + 12, sizeof(time));
        const auto capacity = expected[7] & 511u;
        const auto planes = ((expected[7] >> 9u) & 1u) + 1u;
        const auto profile = (expected[7] >> 10u) & 1u;
        const auto trailPoints = (expected[7] >> 11u) & 15u;
        const auto parent = expected[4];
        const auto lastBirth = std::uint64_t(actual[5]) | (std::uint64_t(actual[6]) << 32u);
        const auto terminalPolicy = root && next->terminal() ? (1u << 15u) : 0u;
        const auto modeReady = root ?
            source->rootControl() && next->rootControl() && next->rootControlEventsReady() :
            !source->rootControl() && !next->rootControl() && !next->terminal() &&
                next->pendingEvents() == 0 && next->events().empty();
        const auto id63 = [](auto low, auto high)
        {
            return (low | high) != 0u && high <= 0x7fffffffu;
        };
        // Explicit NEW authority: GPU acknowledged execution/geometry/image
        // transaction, NOT validatePublication's CPU-reconstructed topology.
        // Root ABI separately allows the audited, CPU-owned terminal batch.
        if (!modeReady || !next->isPreparedFrom(source) || source->terminal() ||
            source->eventScenario() || next->eventScenario() || source->pendingEvents() != 0 ||
            !source->events().empty() || (terminalPolicy != 0u && actual[7] != 0u) ||
            stamp.inputRevision != revision || revision == 0 ||
            stamp.revision != source->stamp().revision + 1 ||
            stamp.generation != source->stamp().generation || stamp.scopeRevision != source->stamp().scopeRevision ||
            !std::isfinite(clock.realTime) || !std::isfinite(clock.realDelta) || clock.realDelta < 0 ||
            clock.realTime != oldClock.realTime + clock.realDelta ||
            clock.effectTime != clock.realTime || clock.effectDelta != clock.realDelta || clock.timeScale != 1 ||
            clock.effectTime < 0 || clock.effectTime > double(std::numeric_limits<float>::max()) ||
            !std::isfinite(time) || time != float(clock.effectTime) ||
            actual[0] != 1u || actual[1] != 1u || actual[2] != 1u ||
            !id63(expected[0], expected[1]) || !id63(expected[2], expected[3]) ||
            actual[3] != expected[0] || actual[4] != expected[1] ||
            actual[9] != expected[2] || actual[10] != expected[3] ||
            actual[8] != parent || actual[11] != expected[5] ||
            actual[12] != expected[6] || actual[13] != expected[7] ||
            actual[14] != expected[2] || actual[15] != expected[3] ||
            capacity == 0u || capacity > 256u || actual[6] > 0x7fffffffu || actual[7] > capacity ||
            lastBirth < actual[7] ||
            expected[7] != (capacity | ((planes - 1u) << 9u) | (profile << 10u) |
                (trailPoints << 11u) | terminalPolicy) ||
            (trailPoints != 0u && (capacity > 64u || trailPoints < 2u || trailPoints > 8u)) ||
            (parent >> 1u) == 0u || (parent >> 1u) == 0x7fffffffu ||
            expected[5] != ((((parent >> 1u) + 1u) << 1u) | ((parent & 1u) ^ 1u)))
        {
            return liberafx::Result::NotReady;
        }
        return liberafx::Result::Ok;
    });
}
int32_t LIBERA_INTEROP_CALL libera_gpu_control_clock_validate(uint64_t candidate, uint64_t selected,
    uint64_t revision, const uint32_t* actual, const uint32_t* expected)
{
    return validateControl(candidate, selected, revision, actual, expected, false);
}
uint32_t LIBERA_INTEROP_CALL libera_gpu_control_root_abi_version(void)
{
    return 1;
}
int32_t LIBERA_INTEROP_CALL libera_gpu_control_root_create(const uint8_t* bytes, uint32_t count,
    uint64_t revision, uint64_t* output, LiberaGpuVerificationHostSnapshot* snapshot)
{
    return guarded([&]()
    {
        if (!output || !snapshot)
        {
            return liberafx::Result::InvalidArgument;
        }
        auto frame = Frame{};
        const auto result = liberafx::gpu::VerificationHostFrame::createRootControl(bytes, count, frame, revision);
        return result == liberafx::Result::Ok ? store(std::move(frame), output, snapshot) : result;
    });
}
int32_t LIBERA_INTEROP_CALL libera_gpu_control_root_validate(uint64_t candidate, uint64_t selected,
    uint64_t revision, const uint32_t* actual, const uint32_t* expected)
{
    return validateControl(candidate, selected, revision, actual, expected, true);
}
int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_create_events(uint64_t revision,
    uint64_t* output, LiberaGpuVerificationHostSnapshot* snapshot)
{
    return guarded([&]()
    {
        if (!output || !snapshot)
        {
            return liberafx::Result::InvalidArgument;
        }
        auto frame = Frame{};
        const auto result = liberafx::gpu::VerificationHostFrame::create(
            liberafx::gpu::VerificationHostFrame::eventFixture(), 0, 0, frame, revision);
        return result == liberafx::Result::Ok ? store(std::move(frame), output, snapshot) : result;
    });
}
int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_prepare_event(uint64_t source, double time, double delta,
    uint64_t revision, uint64_t* output, LiberaGpuVerificationHostSnapshot* snapshot)
{
    return guarded([&]()
    {
        if (!output || !snapshot)
        {
            return liberafx::Result::InvalidArgument;
        }
        auto expected = Frame{}, candidate = Frame{};
        const auto found = find(source, expected);
        if (found != liberafx::Result::Ok)
        {
            return found;
        }
        const auto result = liberafx::gpu::VerificationHostFrame::prepare(
            expected, time, delta, 1, false, candidate, revision, false, true);
        return result == liberafx::Result::Ok ? store(std::move(candidate), output, snapshot) : result;
    });
}
int32_t LIBERA_INTEROP_CALL libera_gpu_verification_topology_prepare(uint64_t candidate, uint64_t source,
    const uint8_t* before, const uint8_t* after, const uint32_t* ids, const uint32_t* planned,
    uint32_t capacity, uint32_t start, uint32_t count, uint32_t selector, const uint32_t* receipt)
{
    return guarded([&]()
    {
        auto old = Frame{}, next = Frame{};
        auto result = find(source, old);
        if (result != liberafx::Result::Ok)
        {
            return result;
        }
        result = find(candidate, next);
        if (result != liberafx::Result::Ok)
        {
            return result;
        }
        auto& target = records.find(candidate)->second.topology;
        if (!receipt || target || !next->isPreparedFrom(old))
        {
            return liberafx::Result::NotReady;
        }
        auto words = std::array<uint32_t, 9>{};
        std::copy_n(receipt, 9, words.begin());
        return liberafx::gpu::VerificationTopologyFrame::prepare(records.find(source)->second.topology,
            before, after, ids, planned, capacity, start, count, selector, words, target);
    });
}
int32_t LIBERA_INTEROP_CALL libera_gpu_verification_ribbon_copy(uint64_t selected, LiberaSpriteVertex* vertices,
    uint32_t vertexCapacity, uint32_t* indices, uint32_t indexCapacity, uint32_t* vertexCount, uint32_t* indexCount)
{
    return guarded([&]()
    {
        if (!vertexCount || !indexCount || (vertexCapacity && !vertices) || (indexCapacity && !indices))
        {
            return liberafx::Result::InvalidArgument;
        }
        auto host = Frame{};
        const auto found = find(selected, host);
        if (found != liberafx::Result::Ok)
        {
            return found;
        }
        const auto& geometry = records.find(selected)->second.topology;
        if (!geometry || !host->isCurrent() || host->terminal())
        {
            return liberafx::Result::NotReady;
        }
        auto copy = liberafx::gpu::VerificationTopologyFrame::RibbonCopy{};
        const auto result = geometry->copyRibbon(copy);
        if (result != liberafx::Result::Ok)
        {
            return result;
        }
        *vertexCount = uint32_t(copy.vertices.size());
        *indexCount = uint32_t(copy.indices.size());
        if (copy.vertices.size() > vertexCapacity || copy.indices.size() > indexCapacity)
        {
            return liberafx::Result::InsufficientWork;
        }
        if (!copy.vertices.empty())
        {
            std::copy(copy.vertices.begin(), copy.vertices.end(), vertices);
        }
        if (!copy.indices.empty())
        {
            std::copy(copy.indices.begin(), copy.indices.end(), indices);
        }
        return liberafx::Result::Ok;
    });
}
int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_prepare_force(uint64_t source,
    uint64_t inputRevision, uint64_t* output, LiberaGpuVerificationHostSnapshot* snapshot)
{
    return guarded([&]()
    {
        if (!output || !snapshot)
        {
            return liberafx::Result::InvalidArgument;
        }
        auto expected = Frame{}, candidate = Frame{};
        const auto found = find(source, expected);
        if (found != liberafx::Result::Ok)
        {
            return found;
        }
        const auto result = liberafx::gpu::VerificationHostFrame::prepare(
            expected, expected->clock().realTime, 0, 1, false, candidate, inputRevision, true);
        return result == liberafx::Result::Ok ? store(std::move(candidate), output, snapshot) : result;
    });
}
int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_create(double time, double delta,
    uint64_t inputRevision, uint64_t* output, LiberaGpuVerificationHostSnapshot* snapshot)
{
    return guarded([&]()
    {
        if (!output || !snapshot)
        {
            return liberafx::Result::InvalidArgument;
        }
        auto frame = Frame{};
        const auto result = liberafx::gpu::VerificationHostFrame::create(
            liberafx::gpu::VerificationHostFrame::clockFixture(), time, delta, frame, inputRevision);
        return result == liberafx::Result::Ok ? store(std::move(frame), output, snapshot) : result;
    });
}
int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_prepare(uint64_t source, double time, double delta,
    uint64_t inputRevision, uint64_t* output, LiberaGpuVerificationHostSnapshot* snapshot)
{
    return guarded([&]()
    {
        if (!output || !snapshot)
        {
            return liberafx::Result::InvalidArgument;
        }
        auto expected = Frame{}, candidate = Frame{};
        const auto found = find(source, expected);
        if (found != liberafx::Result::Ok)
        {
            return found;
        }
        const auto result = liberafx::gpu::VerificationHostFrame::prepare(
            expected, time, delta, 1, false, candidate, inputRevision);
        return result == liberafx::Result::Ok ? store(std::move(candidate), output, snapshot) : result;
    });
}
int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_validate(uint64_t candidate, uint64_t selected,
    uint64_t inputRevision, uint32_t sourceSelector, const uint32_t* actual, const uint32_t* expected,
    uint32_t target)
{
    return guarded([&]()
    {
        if (!actual || !expected)
        {
            return liberafx::Result::InvalidArgument;
        }
        auto source = Frame{}, next = Frame{};
        auto result = find(selected, source);
        if (result != liberafx::Result::Ok)
        {
            return result;
        }
        result = find(candidate, next);
        if (result != liberafx::Result::Ok)
        {
            return result;
        }
        auto words = std::array<std::uint32_t, 9>{}, required = words;
        std::copy_n(actual, 9, words.begin());
        std::copy_n(expected, 9, required.begin());
        const auto& topology = records.find(candidate)->second.topology;
        if (topology && topology->receipt() != words)
        {
            return liberafx::Result::NotReady;
        }
        return next->validatePublication(source, inputRevision, sourceSelector, words, required, target);
    });
}
int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_cancel(uint64_t handle)
{
    return guarded([&]()
    {
        auto frame = Frame{};
        const auto result = find(handle, frame);
        if (result == liberafx::Result::Ok)
        {
            frame->cancelScope();
        }
        return result;
    });
}
int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_release(uint64_t handle)
{
    // Whitelisted Hosts have only portable builtin CPU state, no callbacks or
    // engine resources. Finalizer-thread release is safe; it NEVER cancels the
    // shared scope and is NOT GPU-resource retirement or final-consumer proof.
    return guarded([&]()
    {
        return records.erase(handle) == 1 ? liberafx::Result::Ok : liberafx::Result::InvalidHandle;
    });
}
int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_claim(uint64_t selected,
    LiberaGpuVerificationEventCursor* cursor, LiberaSpawnableHostEvent* event)
{
    return guarded([&]()
    {
        if (!cursor || !event)
        {
            return liberafx::Result::InvalidArgument;
        }
        auto frame = Frame{};
        const auto found = find(selected, frame);
        if (found != liberafx::Result::Ok)
        {
            return found;
        }
        auto token = liberafx::gpu::VerificationHostFrame::EventCursor{};
        auto data = liberafx::SpawnableHostEvent{};
        const auto result = frame->claimEvent(token, data);
        if (result != liberafx::Result::Ok)
        {
            return result;
        }
        auto owned = LiberaSpawnableHostEvent{};
        owned.kind = std::uint32_t(data.kind); owned.instanceId = data.instanceId;
        owned.time = data.time; owned.seed = data.seed;
        std::copy_n(data.containerId, 16, owned.containerId);
        std::copy_n(data.signalNodeId, 16, owned.signalNodeId);
        owned.parentInstanceId = data.parentInstanceId;
        *cursor = {token.frame.generation, token.frame.revision, token.frame.inputRevision,
            token.frame.scopeRevision, token.sequence};
        *event = owned;
        return result;
    });
}
int32_t LIBERA_INTEROP_CALL libera_gpu_verification_host_ack(uint64_t selected,
    const LiberaGpuVerificationEventCursor* cursor)
{
    return guarded([&]()
    {
        if (!cursor)
        {
            return liberafx::Result::InvalidArgument;
        }
        auto frame = Frame{};
        const auto found = find(selected, frame);
        return found == liberafx::Result::Ok ? frame->acknowledgeEvent({{cursor->generation,
            cursor->revision, cursor->inputRevision, cursor->scopeRevision}, cursor->sequence}) : found;
    });
}
}
