#pragma once

#include <cstddef>
#include <cstdint>

namespace liberafx::spawnable_host_detail {
// Where the host's end is (Impl::finishIfQuiescent). Values, not iterators or pointers: a phase may add and remove
// instances. A phase that returned an error may have had effects; its cursor is not a place to go on from.
struct RetirementCursor final {
    enum class Phase : std::uint8_t {
        BeginTemplate, VisitInstance, Pump, ReadDue, DispatchDue, NextRound, Done
    };
    Phase phase = Phase::BeginTemplate;
    std::uint32_t round = 0;
    std::size_t templateIndex = 0;
    std::size_t instanceIndex = 0;
    std::size_t instanceCount = 0;
    std::uint64_t instanceId = 0;
    double due = 0;
    bool finalized = false; // an instance left or sent its On Destroy: look at all of them again
    bool notify = false; // On Destroy may have started groups in a scope that is ending
};
struct FinishCursor final {
    enum class Phase : std::uint8_t {
        Retire, AutoEnd, CheckIdle, ReadDue, Destroy, Pump, Dispatch,
        Notify, CheckAfterDestroy, ReadDueAfterDestroy, FinishLifecycle, Done
    };
    Phase phase = Phase::Retire;
    RetirementCursor retirement{};
    unsigned rounds = 0; // how often an ended instance let another one end
    double due = 0;
};
} // namespace liberafx::spawnable_host_detail
