// What the particles send out of their system (#402, docs/design/sound.md section 1): their Signals and output Properties go
// to the graph around it, which gets them in the next step, and to the queue that the game may read.
#include "LbCpuParticlesInternal.h"
#include "../Vm/LbVfxProgramAccess.h"

namespace liberafx {
using namespace cpu_particle_detail;

namespace cpu_particle_detail {
void EventQueues::reserve(std::size_t signals)
{
    for (auto* side : {&pending, &delivery})
    {
        side->list.reserve(signals);
        side->rows.reserve(signals * stride);
    }
}
auto EventQueues::bytes() const noexcept -> std::uint64_t
{
    return sizeof(*this) + incoming.capacity() * sizeof(Inbound) + pins.capacity() * sizeof(OutputPin) +
           (pending.list.capacity() + delivery.list.capacity()) * sizeof(SentSignals::Signal) +
           (pending.rows.capacity() + delivery.rows.capacity()) * sizeof(double) + events.capacity() * sizeof(CpuParticleEvent);
}

void System::dropGameEvents(std::uint64_t count) noexcept
{
    if (queues->read) droppedEvents += count; // #109. Without a reader nobody misses them.
}

void System::keepNewest(const Io& io, const double* values, std::uint64_t particle) noexcept
{
    // Explicit LastById only. A later/higher ID wins, never slot order.
    auto& pin = queues->pins[io.pin];
    if (particle < pin.particleId) return;
    pin.particleId = particle;
    std::copy_n(values, io.width, pin.values.begin());
}

void System::sendToGraph(const Io& io, const double* values, std::uint64_t particle) noexcept
{
    auto& queue = *queues;
    auto& [list, rows] = queue.pending;
    queue.sent = true;
    if (!nonzero(io.root)) return;
    if (io.kind == 3)
    {
        try
        {
            rows.resize(rows.size() + queue.stride);
            list.push_back({&io, particle});
        }
        catch (const std::bad_alloc&)
        {
            rows.resize(list.size() * queue.stride);
            ++droppedSignals;
        }
        return;
    }
    if (io.pin >= queue.pins.size() || !values) return;
    keepNewest(io, values, particle);
    // A particle sends its Signals first and then the Properties of the same stage.
    for (auto index = list.size(); index-- > queue.stepStart;)
    {
        const auto& signal = list[index];
        if (signal.particleId != particle || signal.io->stage != io.stage) break;
        std::copy_n(values, io.width, rows.begin() + static_cast<std::ptrdiff_t>(index * queue.stride + io.lane));
    }
}

// What a lane of the batched Update kept beside its entries.
void System::publishRest(BatchEvents& events) noexcept
{
    if (events.publishedExtra != 0)
    {
        queues->sent = true;
        dropGameEvents(events.publishedExtra);
        for (auto pin = std::size_t{}; pin < events.newest.size() && pin < queues->pins.size(); ++pin)
            if (const auto& newest = events.newest[pin]; newest.id != 0)
                keepNewest(*queues->pins[pin].io, newest.values.data(), newest.id);
    }
    droppedSignals += events.lost;
    events.clearPublished();
}
} // namespace cpu_particle_detail

namespace cpu_particle_signals_detail {
// Hands the Signals of one system to the graph around it. The pins of its output Properties have, for each Signal, the
// values of the particle that sent it, as the value of a game's Signal (NamedIo::writeSignalValue); after the last one
// they have those of the step again.
struct Delivery final {
    Instance& graph;
    EventQueues& queue;
    std::uint32_t stage = UINT32_MAX;            // `follows` is what follows from its pins
    OutputPin *begin = nullptr, *end = nullptr;  // those of this stage
    std::array<bool, Instance::kLbFollowing> follows; // NOLINT: Instance::following fills what is read

    auto bind() noexcept -> Result
    {
        for (auto& pin : queue.pins)
        {
            for (auto lane = 0u; lane < pin.io->width; ++lane)
            {
                auto result = graph.bindUnconnectedParameter(pin.io->root.data(), 0, static_cast<std::uint8_t>(lane), pin.parameters[lane]);
                if (result == Result::Ok) result = graph.parameter(pin.parameters[lane], pin.step[lane]);
                if (result != Result::Ok) return result;
            }
            pin.now = pin.step;
            if (const auto result = graph.bindValue(pin.io->root.data(), pin.node); result != Result::Ok) return result;
        }
        return Result::Ok;
    }
    // valueOf(pin): its new values.
    template <class ValueOf>
    auto write(ValueOf&& valueOf) noexcept -> Result
    {
        auto changed = false;
        for (auto* at = begin; at != end; ++at)
        {
            auto& pin = *at;
            const double* values = valueOf(pin);
            if (std::equal(values, values + pin.io->width, pin.now.begin())) continue;
            std::copy_n(values, pin.io->width, pin.now.begin());
            for (auto lane = 0u; lane < pin.io->width; ++lane)
                if (const auto result = graph.setParameter(pin.parameters[lane], values[lane]); result != Result::Ok) return result;
            // (InvalidHandle:) a node nothing reads has no value of its own.
            const auto written = graph.writeValue(pin.node, values);
            if (written != Result::Ok && written != Result::InvalidHandle) return written;
            changed = true;
        }
        return changed ? graph.refreshFollowing(follows.data()) : Result::Ok;
    }
    auto restore() noexcept -> Result
    {
        return write([](const OutputPin& pin) { return pin.step.data(); });
    }
    auto enter(std::uint32_t next) noexcept -> Result
    {
        if (next == stage) return Result::Ok;
        if (const auto result = restore(); result != Result::Ok) return result;
        stage = next;
        auto* const all = queue.pins.data() + queue.pins.size();
        begin = std::find_if(queue.pins.data(), all, [&](const auto& pin) { return pin.io->stage == next; });
        end = std::find_if(begin, all, [&](const auto& pin) { return pin.io->stage != next; });
        if (begin == end) return Result::Ok;
        std::array<ValueHandle, 256> nodes{}; // a stage has at most 256 outputs (parse)
        std::transform(begin, end, nodes.begin(), [](const auto& pin) { return pin.node; });
        return graph.following(nodes.data(), static_cast<std::size_t>(end - begin), follows.data());
    }
    auto run(double time, std::size_t budget) noexcept -> Result
    {
        const auto& [list, rows] = queue.delivery;
        if (list.empty()) return Result::Ok;
        auto result = bind();
        for (auto index = std::size_t{}; index < list.size() && result == Result::Ok; ++index)
        {
            result = enter(list[index].io->stage);
            if (result == Result::Ok)
                result = write([&](const OutputPin& pin) { return rows.data() + index * queue.stride + pin.io->lane; });
            if (result == Result::Ok) result = graph.dispatchSignal(list[index].io->root.data(), time, budget);
        }
        return result == Result::Ok ? restore() : result;
    }
};
} // namespace cpu_particle_signals_detail

auto CpuParticleWorld::prepare(Instance& root) noexcept -> Result
{
    if (const auto result = publishPointSetCounts(root); result != Result::Ok) return result;
    for (auto& system : impl_->systems)
    {
        if (!system->queues) continue;
        auto& queue = *system->queues;
        std::swap(queue.pending, queue.delivery);
        queue.pending.clear();
        queue.delivering = std::exchange(queue.sent, false);
        queue.stepStart = 0;
        for (auto& pin : queue.pins)
        {
            if (std::exchange(pin.particleId, 0) == 0) continue;
            for (auto lane = 0u; lane < pin.io->width; ++lane)
            {
                const auto result = root.setUnconnectedParameter(pin.io->root.data(), 0, static_cast<std::uint8_t>(lane), pin.values[lane]);
                if (result != Result::Ok) return result;
            }
        }
    }
    return Result::Ok;
}

auto CpuParticleWorld::deliverSignals(Instance& root, double time, std::size_t budget) noexcept -> Result
{
    for (auto& system : impl_->systems)
    {
        if (!system->queues) continue;
        auto& queue = *system->queues;
        if (!queue.delivery.list.empty())
        {
            auto delivery = cpu_particle_signals_detail::Delivery{root, queue};
            if (const auto result = delivery.run(time, budget); result != Result::Ok) return result;
        }
        queue.delivery.clear();
        queue.delivering = false;
    }
    return Result::Ok;
}

auto CpuParticleWorld::hasSentSignals() const noexcept -> bool
{
    return std::any_of(impl_->systems.begin(), impl_->systems.end(),
                       [](const auto& system) { return system->queues && !system->queues->pending.list.empty(); });
}

void CpuParticleWorld::signalValueNodes(std::vector<std::array<std::uint8_t, 16>>& out) const
{
    for (const auto& system : impl_->systems)
        for (const auto& stage : system->tables->stages)
            for (const auto& io : stage.io)
                if (io.pin != UINT32_MAX) out.push_back(io.root);
}

auto CpuParticleWorld::popEvent(CpuParticleEvent& out) noexcept -> bool
{
    for (auto& system : impl_->systems)
    {
        auto* queue = system->queues.get();
        if (!queue) continue;
        queue->read = true;
        if (queue->eventCount == 0) continue;
        out = queue->events[queue->eventHead];
        queue->eventHead = (queue->eventHead + 1) % queue->events.size();
        --queue->eventCount;
        return true;
    }
    return false;
}
} // namespace liberafx
