#pragma once

#include "LbGrowingRing.h"
#include "LbRunningList.h"
#include "liberafx/engine/Host/LbGeneratorPool.h"

#include <algorithm>
#include <atomic>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace liberafx
{
namespace generator_pool_detail
{
// What an instance leaves in its slot. The next one begins with a new SlotRun, so a member added here needs nothing else.
struct SlotRun
{
    GeneratorInstanceId id = 0; // 0: the slot is free
    std::uint64_t ownerTag = 0;
    double start = 0;
    Lifetime lifetime = Lifetime::infinite();
    std::uint64_t seed = 0;
    bool started = false;
    bool expiring = false;
    bool expired = false;
    bool closed = false; // closeSignals
    bool runsOn = false; // runAfterEnd: only endNow ends it
    bool destroyPublished = false;
    bool destroyDelivered = false;
    bool sampleReady = false;
    bool ownerDestroySent = false;
    double sampledAge = 0;
    double signalTime = 0;
    double signalEffectTime = 0;
    Result startResult = Result::Ok;
    Result ownerDestroyResult = Result::Ok;
};
struct GeneratorSlot final : SlotRun
{
    // #297: the instance's buffers, in the slot's GeneratorSlotBlock.
    double *work = nullptr;
    double *defaults = nullptr;
    std::size_t index = 0; // its place in the pool's list
    void *observerOwner = nullptr;
    std::vector<DeferredSignal> deferred; // #376: the Signals that wait at a Delay; empty until one does
    std::optional<Instance> instance;
    // #257: the live captures last applied (setLive); the same values again change nothing and are skipped. The
    // capacity stays with the slot, so a reused slot does not allocate.
    std::vector<GeneratorCapture> liveApplied;

    void begin() noexcept
    {
        static_cast<SlotRun &>(*this) = SlotRun{};
        liveApplied.clear();
        instance.emplace();
    }
};
constexpr auto kLbPoolCacheLine = std::size_t{64};
constexpr auto kLbMaxSlotGrowth = std::size_t{32};

// #297: where one instance's parts lie in a GeneratorSlotBlock: the slot (with its Instance), its work and its defaults side by
// side, each on its own cache line, so the loop over a pool's instances walks memory in order. The Signals that
// wait at a Delay lie elsewhere.
struct SlotLayout final
{
    std::size_t alignment = kLbPoolCacheLine, work = 0, defaults = 0, stride = 0;
    static auto of(const Program &program, std::size_t workBytes, std::size_t defaultBytes) noexcept -> SlotLayout
    {
        auto out = SlotLayout{};
        out.alignment = std::max({kLbPoolCacheLine, alignof(GeneratorSlot), program.workAlignment(), program.defaultsAlignment()});
        const auto up = [&](std::size_t bytes) { return (bytes + out.alignment - 1) / out.alignment * out.alignment; };
        out.work = up(sizeof(GeneratorSlot));
        out.defaults = out.work + up(workBytes);
        out.stride = out.defaults + up(defaultBytes);
        return out;
    }
    auto slotBytes() const noexcept -> std::size_t { return stride; }
};

// The storage of `count` slots in one allocation. Slots never move: an Instance is pointed to while it lives.
class GeneratorSlotBlock final
{
public:
    GeneratorSlotBlock(const SlotLayout &layout, std::size_t count)
        : layout_(layout), count_(count),
          data_(static_cast<std::uint8_t *>(::operator new(layout.slotBytes() * count, std::align_val_t{layout.alignment})))
    {
        static_assert(std::is_nothrow_default_constructible_v<GeneratorSlot>);
        for (auto index = std::size_t{}; index < count; ++index)
        {
            auto base = data_ + layout.stride * index;
            auto slot = ::new (base) GeneratorSlot{};
            slot->work = reinterpret_cast<double *>(base + layout.work);
            slot->defaults = reinterpret_cast<double *>(base + layout.defaults);
        }
    }
    GeneratorSlotBlock(const GeneratorSlotBlock &) = delete;
    auto operator=(const GeneratorSlotBlock &) -> GeneratorSlotBlock & = delete;
    ~GeneratorSlotBlock()
    {
        for (auto index = std::size_t{}; index < count_; ++index) slot(index)->~GeneratorSlot();
        ::operator delete(data_, std::align_val_t{layout_.alignment});
    }
    auto slot(std::size_t index) const noexcept -> GeneratorSlot *
    {
        return std::launder(reinterpret_cast<GeneratorSlot *>(data_ + layout_.stride * index));
    }

private:
    SlotLayout layout_;
    std::size_t count_;
    std::uint8_t *data_;
};
struct SpawnCommand final
{
    double time = 0;
    std::size_t count = 0;
    std::uint64_t ownerTag = 0;
};

// In-place stable ring filtering, including a wrapped/full queue.
template <class T, class Predicate>
void removeQueued(std::vector<T> &queue, std::size_t head, std::size_t &count,
                  Predicate remove) noexcept
{
    auto kept = std::size_t{};
    for (auto index = std::size_t{}; index < count; ++index)
    {
        const auto &item = queue[(head + index) % queue.size()];
        if (remove(item))
        {
            continue;
        }
        if (kept != index)
        {
            queue[(head + kept) % queue.size()] = item;
        }
        ++kept;
    }
    count = kept;
}

// setLive / setCaptured: each value goes to an input nothing is wired to; on a failure the values written so far are
// put back. One bind per value (#257: this runs for every spawn and every live instance whose captures changed).
inline Result applyParameters(Instance &instance, const GeneratorCapture *values, std::size_t count) noexcept
{
    std::array<double, 256> previous; // written before read, up to count
    const auto undo = [&](std::size_t written) {
        for (auto i = written; i-- > 0;)
        {
            auto handle = ParameterHandle{};
            if (instance.bindParameter(values[i].nodeId, values[i].inputSlot, values[i].component, handle) == Result::Ok)
                (void)instance.setParameter(handle, previous[i]);
        }
    };
    for (auto i = std::size_t{}; i < count; ++i)
    {
        if (!std::isfinite(values[i].value))
        {
            undo(i);
            return Result::NonFinite;
        }
        auto handle = ParameterHandle{};
        auto result = instance.bindUnconnectedParameter(values[i].nodeId, values[i].inputSlot, values[i].component, handle);
        if (result == Result::Ok) result = instance.parameter(handle, previous[i]);
        if (result == Result::Ok) result = instance.setParameter(handle, values[i].value);
        if (result != Result::Ok)
        {
            undo(i);
            return result;
        }
    }
    return Result::Ok;
}

// #369: live inputs the graph reads in this very call: the inputs, their nodes' values and what depends on them, as the
// value of a game's Signal at the root (NamedIo::writeSignalValue). A slot's liveApplied keeps what it has now.
inline Result applyNow(Instance &instance, const GeneratorCapture *values, std::size_t count) noexcept
{
    auto result = applyParameters(instance, values, count);
    for (auto first = std::size_t{}; result == Result::Ok && first < count;)
    {
        auto lanes = std::array<double, 4>{};
        auto next = first;
        for (; next < count && next - first < 4 && std::memcmp(values[next].nodeId, values[first].nodeId, 16) == 0; ++next)
        {
            lanes[next - first] = values[next].value;
        }
        auto handle = ValueHandle{};
        // A whole number node cannot be written this way: it has the input's value from the next step on.
        if (instance.bindValue(values[first].nodeId, handle) == Result::Ok && handle.componentCount == next - first)
        {
            const auto written = instance.overrideValue(handle, lanes.data());
            result = written == Result::InvalidHandle ? Result::Ok : written;
        }
        first = next;
    }
    return result;
}
inline Result applyNow(GeneratorSlot &slot, const GeneratorCapture *values, std::size_t count) noexcept
{
    const auto result = applyNow(*slot.instance, values, count);
    for (auto index = std::size_t{}; index < count; ++index)
    {
        for (auto &applied : slot.liveApplied)
        {
            if (applied.inputSlot == values[index].inputSlot && applied.component == values[index].component &&
                std::memcmp(applied.nodeId, values[index].nodeId, 16) == 0)
            {
                applied.value = values[index].value;
            }
        }
    }
    return result;
}
} // namespace generator_pool_detail

using generator_pool_detail::removeQueued;
using generator_pool_detail::GeneratorSlot;
using generator_pool_detail::GeneratorSlotBlock;
using generator_pool_detail::SlotLayout;
using generator_pool_detail::SpawnCommand;

namespace generator_pool_detail
{
// What the owner says about a pool before its first instance. A play reads it and cannot change it: see FixedPart.
struct PoolSettings final
{
    GeneratorLifecycle lifecycle{};
    bool lifecycleConfigured = false;
    std::vector<std::array<std::uint8_t, 16>> signalOutputs; // has room for every node
    // #369: what the queued Signals carry, `signalStride` numbers each; 0: nothing.
    std::vector<GeneratorSignalValue> signalValues;
    std::size_t signalStride = 0;
    bool signalOrigins = false; // the last number is `signalOrigin` as it was
    bool hostPool = false;      // #376: leaveOutPastLimits
};
template <class T> class FixedPart final
{
public:
    auto operator->() const noexcept -> const T * { return &value_; }
    // Only for the functions that set a pool up, which refuse while it has instances or anything queued.
    auto setUp() noexcept -> T & { return value_; }

private:
    T value_;
};

// Everything a play of the pool can change. resetForPoolReuse constructs a new one, so a member added here starts again
// without anybody thinking of it. Only the buffers in Room come back, with nothing in them that counts.
struct PoolPlay
{
    struct Room final
    {
        std::vector<GeneratorEvent> events;
        std::vector<GeneratorSignalEvent> signalEvents;
        std::vector<double> signalLanes; // a row of signalStride for each place of signalEvents
        std::vector<SpawnCommand> commands;
        std::vector<GeneratorCapture> commandCaptures;
        // #257: live slots sorted by id (ids only grow, so a new one goes last), for a find in O(log n): a launcher with
        // hundreds of live instances looks each one up several times a step. It has a place for every slot (grow).
        spawnable_host_detail::RunningList<std::pair<GeneratorInstanceId, GeneratorSlot *>> live;
    };
    explicit PoolPlay(Room &&room) noexcept
        : events(std::move(room.events)), signalEvents(std::move(room.signalEvents)), signalLanes(std::move(room.signalLanes)),
          commands(std::move(room.commands)), commandCaptures(std::move(room.commandCaptures)), live(std::move(room.live))
    {
        live.clear();
    }
    auto takeRoom() noexcept -> Room
    {
        return {std::move(events), std::move(signalEvents), std::move(signalLanes),
                std::move(commands), std::move(commandCaptures), std::move(live)};
    }

    std::vector<GeneratorEvent> events;
    std::vector<GeneratorSignalEvent> signalEvents;
    std::vector<double> signalLanes;
    std::vector<SpawnCommand> commands;
    std::vector<GeneratorCapture> commandCaptures;
    decltype(Room::live) live;
    std::size_t foundAt = 0;   // find: where the last one was, only a place to look first
    std::size_t firstFree = 0; // #376: every slot before it is in use
    std::size_t eventHead = 0, eventCount = 0, signalEventHead = 0, signalEventCount = 0;
    std::size_t active = 0;
    std::size_t commandHead = 0, commandCount = 0;
    GeneratorInstanceId nextId = 1;
    std::uint64_t signalSender = 0; // #352, see setSignalSender
    std::uint32_t signalOrigin = 0;
    std::array<std::uint64_t, 2> leftOut{}; // #376: past maxActive, past the memory budget
};
} // namespace generator_pool_detail

// Four parts: what never changes (const, and `settings`), the play, the slots, and the gate. A new member belongs to the play
// unless it is one of the other three.
struct GeneratorPool::Impl final : generator_pool_detail::PoolPlay
{
    const Program &program;
    const std::array<std::uint8_t, 16> containerId;
    const std::size_t maxActive, budget, workBytes, defaultBytes, maxCaptureLanes;
    const SlotLayout layout;
    generator_pool_detail::FixedPart<generator_pool_detail::PoolSettings> settings;

    // The slots stay from play to play, and each begins again with its next instance (GeneratorSlot::begin).
    std::vector<std::unique_ptr<GeneratorSlotBlock>> blocks;
    std::vector<GeneratorSlot *> slots; // every block's slots, in the order they were added
    std::size_t committed;

    // The gate: it is held while a play is exchanged.
    mutable std::mutex mutex;
    bool rejectEnqueues = false;
    // #276: atomic so hasPendingWork can read it without the lock.
    std::atomic<bool> executing{false};
    // #276: set (with the work) wherever a command, event or signal event is queued; hasPendingWork clears it when it
    // finds nothing queued, so the host's check before each pump takes no lock while nothing waits.
    std::atomic<bool> maybePending{false};
    // The instances count themselves in and out: 0 when none is left.
    std::atomic<std::uint32_t> forcePending{0};    // those that hold a force request (Instance::setForceScope)
    std::atomic<std::uint32_t> deferredPending{0}; // those that hold deferred signals

    Impl(const Program &p, const std::uint8_t *id, std::size_t maximum, std::size_t limit, std::size_t capacity,
         std::size_t base, std::size_t work, std::size_t defaults, const SlotLayout &slotLayout, std::size_t maxLanes)
        : PoolPlay(Room{std::vector<GeneratorEvent>(capacity), std::vector<GeneratorSignalEvent>(capacity), {},
                    std::vector<SpawnCommand>(capacity), std::vector<GeneratorCapture>(capacity * maxLanes), {}}),
          program(p), containerId(copied(id)), maxActive(maximum), budget(limit), workBytes(work), defaultBytes(defaults),
          maxCaptureLanes(maxLanes), layout(slotLayout), committed(base)
    {
        settings.setUp().signalOutputs.reserve(p.nodeCount());
    }
    static auto copied(const std::uint8_t *id) noexcept -> std::array<std::uint8_t, 16>
    {
        auto out = std::array<std::uint8_t, 16>{};
        std::memcpy(out.data(), id, out.size());
        return out;
    }
    auto idle() const noexcept -> bool { return !executing && !active && !commandCount && !eventCount && !signalEventCount; }
    // Ends every instance and forgets the spawns that wait. `each` hears of it first. The lock is open while the instances
    // go, because a node may call the pool then; it is refused.
    template <class Each> void endAll(std::unique_lock<std::mutex> &lock, const Each &each) noexcept
    {
        executing = rejectEnqueues = true;
        for (auto *slot : slots)
        {
            if (slot->id) each(*slot);
            slot->id = 0;
        }
        live.clear();
        active = commandHead = commandCount = firstFree = 0;
        lock.unlock();
        for (auto *slot : slots) slot->instance.reset();
        lock.lock();
        executing = rejectEnqueues = false;
    }
    // #297: adds up to `wanted` slots as one block (fewer when the pool's maximum or its memory budget allows fewer).
    auto grow(std::size_t wanted) -> Result
    {
        const auto count = std::min({wanted, maxActive - slots.size(), (budget - committed) / layout.slotBytes()});
        if (count == 0) return Result::InsufficientWork;
        const auto places = slots.size() + count;
        if (places > slots.capacity()) slots.reserve(growing_ring::grownSize(slots.capacity(), slots.size(), count));
        if (places > live.capacity()) live.reserve(growing_ring::grownSize(live.capacity(), slots.size(), count));
        blocks.push_back(std::make_unique<GeneratorSlotBlock>(layout, count));
        for (auto index = std::size_t{}; index < count; ++index)
        {
            slots.push_back(blocks.back()->slot(index));
            slots.back()->index = slots.size() - 1;
        }
        committed += count * layout.slotBytes();
        return Result::Ok;
    }
    void track(GeneratorSlot &slot) noexcept { live.push_back({slot.id, &slot}); }
    void untrack(GeneratorSlot &slot) noexcept
    {
        const auto at = std::lower_bound(live.begin(), live.end(), slot.id,
            [](const auto &item, GeneratorInstanceId id) { return item.first < id; });
        if (at != live.end() && at->first == slot.id) live.erase(at);
        slot.id = 0;
        firstFree = std::min(firstFree, slot.index);
    }
    auto find(GeneratorInstanceId id) noexcept -> GeneratorSlot *
    {
        if (!id)
        {
            return nullptr;
        }
        // #281: a frame asks for the same instance several times, then for the next one. An id is in the list once.
        if (foundAt < live.size())
        {
            auto *last = live.begin() + foundAt;
            if (last->first == id) return last->second;
            if (++last != live.end() && last->first == id)
            {
                ++foundAt;
                return last->second;
            }
        }
        const auto at = std::lower_bound(live.begin(), live.end(), id,
            [](const auto &item, GeneratorInstanceId key) { return item.first < key; });
        if (at == live.end() || at->first != id)
        {
            return nullptr;
        }
        foundAt = static_cast<std::size_t>(at - live.begin());
        return at->second;
    }
    // #376: what a spawn past a limit answers: a host's pool leaves it out, any other refuses it.
    auto pastLimit(bool memory) noexcept -> Result
    {
        if (!settings->hostPool) return Result::InsufficientWork;
        ++leftOut[memory ? 1 : 0];
        return Result::Ok;
    }
    // Room for one more in a queue: a host's pool doubles a full one.
    auto roomForEvent() noexcept -> bool
    {
        return eventCount < events.size() || (settings->hostPool && growing_ring::makeRoom(events, eventHead, eventCount));
    }
    auto roomForCommand() noexcept -> bool
    {
        return commandCount < commands.size() ||
               (settings->hostPool && growing_ring::makeRoom(commands, commandCaptures, maxCaptureLanes, commandHead, commandCount));
    }
    auto roomForSignal() noexcept -> bool
    {
        if (signalEventCount < signalEvents.size()) return true;
        if (!settings->hostPool) return false;
        return settings->signalStride ? growing_ring::makeRoom(signalEvents, signalLanes, settings->signalStride, signalEventHead, signalEventCount)
                                      : growing_ring::makeRoom(signalEvents, signalEventHead, signalEventCount);
    }
    void emit(GeneratorEventKind kind, const GeneratorSlot &slot) noexcept
    {
        auto &event = events[(eventHead + eventCount) % events.size()];
        event = {};
        event.kind = kind;
        std::memcpy(event.containerId, containerId.data(), 16);
        event.instanceId = slot.id;
        event.startTime = slot.start;
        event.seed = slot.seed;
        ++eventCount;
        maybePending.store(true, std::memory_order_relaxed);
    }
    auto readSignalValues(GeneratorSlot &slot, const std::uint8_t nodeId[16], std::size_t place) noexcept -> Result
    {
        // What this Signal does not carry is 0, not what an earlier one left in the place.
        std::fill_n(signalLanes.data() + place * settings->signalStride, settings->signalStride, 0.0);
        for (const auto &item : settings->signalValues)
        {
            if (std::memcmp(item.signalNodeId, nodeId, 16) != 0)
            {
                continue;
            }
            double value[4]{};
            auto width = std::uint8_t{};
            const auto result = slot.instance->valueComponents(item.sourceNodeId, value, width);
            if (result != Result::Ok || width < item.width)
            {
                return result != Result::Ok ? result : Result::InvalidValueType;
            }
            std::copy_n(value, item.width, signalLanes.data() + place * settings->signalStride + item.lane);
        }
        if (settings->signalOrigins)
        {
            signalLanes[(place + 1) * settings->signalStride - 1] = signalOrigin;
        }
        return Result::Ok;
    }
    // The queued Signals of an instance go, and the values of the others move with them.
    auto removeSignals(GeneratorInstanceId id) noexcept -> void
    {
        if (settings->signalStride)
        {
            auto kept = std::size_t{};
            const auto row = [&](std::size_t index) {
                return signalLanes.data() + ((signalEventHead + index) % signalEvents.size()) * settings->signalStride;
            };
            for (auto index = std::size_t{}; index < signalEventCount; ++index)
            {
                if (signalEvents[(signalEventHead + index) % signalEvents.size()].instanceId == id)
                {
                    continue;
                }
                if (kept != index)
                {
                    std::copy_n(row(index), settings->signalStride, row(kept));
                }
                ++kept;
            }
        }
        removeQueued(signalEvents, signalEventHead, signalEventCount,
                     [id](const auto &event) { return event.instanceId == id; });
    }
    static auto observeSignal(void *context,
                              const std::uint8_t nodeId[16]) noexcept -> Result
    {
        auto slot = static_cast<GeneratorSlot *>(context);
        auto impl = static_cast<Impl *>(slot->observerOwner);
        if (!impl)
        {
            return Result::InvalidHandle;
        }
        auto lock = std::lock_guard<std::mutex>(impl->mutex);
        for (const auto &output : impl->settings->signalOutputs)
        {
            if (std::memcmp(output.data(), nodeId, 16) != 0)
            {
                continue;
            }
            if (!impl->roomForSignal())
            {
                return Result::QueueRejected;
            }
            auto &event = impl->signalEvents[(impl->signalEventHead +
                                              impl->signalEventCount) %
                                             impl->signalEvents.size()];
            event = {};
            std::memcpy(event.containerId, impl->containerId.data(), 16);
            event.instanceId = slot->id;
            std::memcpy(event.nodeId, nodeId, 16);
            event.time = slot->signalEffectTime;
            if (!std::isfinite(event.time))
            {
                return Result::InvalidArgument;
            }
            event.seed = slot->seed;
            event.sender = impl->signalSender;
            if (impl->settings->signalStride)
            {
                const auto place = static_cast<std::size_t>(&event - impl->signalEvents.data());
                if (const auto read = impl->readSignalValues(*slot, nodeId, place); read != Result::Ok)
                {
                    return read;
                }
            }
            ++impl->signalEventCount;
            impl->maybePending.store(true, std::memory_order_relaxed);
            break;
        }
        return Result::Ok;
    }
    auto publishDestroy(GeneratorSlot &slot) noexcept -> Result
    {
        if (slot.destroyPublished)
        {
            return Result::NotReady;
        }
        if (!roomForEvent())
        {
            return Result::QueueRejected;
        }
        emit(GeneratorEventKind::Destroy, slot);
        slot.destroyPublished = true;
        return Result::Ok;
    }
};

} // namespace liberafx
