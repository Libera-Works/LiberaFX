#include "liberafx/engine/Host/LbProfileRecorder.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <array>
#include "../TestCheck.h"
#include <thread>

namespace {
auto clock(void* context) noexcept -> std::uint64_t
{
    return *static_cast<std::uint64_t*>(context);
}
}

int main()
{
    auto counters = std::array<liberafx::ProfileCounter, 16>{};
    auto recorder = liberafx::ProfileRecorder{};
    auto time = std::uint64_t{10};
    recorder.initialize(counters.data(), counters.size(), &clock, &time);
    auto hooks = recorder.hooks(true, true);
    {
        auto outer = liberafx::ProfileScope(hooks, liberafx::ProfileEvent::Evaluate);
        time = 20;
        {
            auto inner = liberafx::ProfileScope(hooks, liberafx::ProfileEvent::Node, 0);
            time = 35;
        }
        time = 50;
    }
    auto value = liberafx::ProfileMeasurement{};
    LIBERAFX_CHECK(recorder.read(static_cast<size_t>(liberafx::ProfileEvent::Evaluate), value));
    LIBERAFX_CHECK(value.calls == 1 && value.inclusiveNs == 40 && value.exclusiveNs == 25 &&
        value.minNs == 40 && value.maxNs == 40);
    LIBERAFX_CHECK(recorder.read(static_cast<size_t>(liberafx::ProfileEvent::Count), value));
    LIBERAFX_CHECK(value.nodeIndex == 0 && value.inclusiveNs == 15 && value.exclusiveNs == 15);
    LIBERAFX_CHECK(liberafx::ProfileRecorder::begin(&recorder, liberafx::ProfileEvent::Node, 100) == 0);
    LIBERAFX_CHECK(recorder.dropped() == 1);
    auto instance = liberafx::Instance{};
    LIBERAFX_CHECK(instance.setProfiling({nullptr, hooks.begin, nullptr}) == liberafx::Result::InvalidArgument);
    LIBERAFX_CHECK(instance.setProfiling(hooks) == liberafx::Result::Ok);
    recorder.initialize(counters.data(), counters.size());
    auto worker = std::thread([&]
    {
        for (auto index = 0; index < 1000; ++index)
        {
            auto scope = liberafx::ProfileScope(hooks, liberafx::ProfileEvent::Evaluate);
        }
    });
    for (auto index = 0; index < 1000; ++index)
    {
        auto scope = liberafx::ProfileScope(hooks, liberafx::ProfileEvent::Evaluate);
        recorder.read(static_cast<size_t>(liberafx::ProfileEvent::Evaluate), value);
        LIBERAFX_CHECK(value.exclusiveNs <= value.inclusiveNs);
    }
    worker.join();
    LIBERAFX_CHECK(recorder.read(static_cast<size_t>(liberafx::ProfileEvent::Evaluate), value));
    LIBERAFX_CHECK(value.calls == 2000 && value.exclusiveNs <= value.inclusiveNs);
}
