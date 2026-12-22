#pragma once

#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace liberafx::topology::detail {

// Private storage for a future resumable host operation. This object alone
// cannot suspend the host: callers must first implement phase-specific
// continuations and exclude every other host operation at the owner boundary.
class CpuTopologyContinuation final {
public:
    static constexpr std::size_t maxFrames = 32;
    CpuTopologyContinuation() = default;
    CpuTopologyContinuation(const CpuTopologyContinuation&) = delete;
    CpuTopologyContinuation& operator=(const CpuTopologyContinuation&) = delete;
    CpuTopologyContinuation(CpuTopologyContinuation&&) = delete;
    CpuTopologyContinuation& operator=(CpuTopologyContinuation&&) = delete;

    enum class State : std::uint8_t { Idle, Running, Paused, Failed };
    enum class Phase : std::uint8_t {
        StartRoot, Advance, Signal, Finish, FinishRoot, FinishChildren
    };

    // These are also used by the synchronous scheduler. They are values, not
    // iterators or pointers into mutable instance vectors.
    enum class StartBoundaryPhase : std::uint8_t {
        Pump, Dispatch, AutoEnd, AutoEndFinish, Notify, Finish, Done
    };
    enum class AdvanceBoundaryPhase : std::uint8_t {
        Evaluate, Dispatch, Pump, AutoEnd, AutoEndFinish, Notify, Finish, Done
    };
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
        bool finalized = false;
    };
    struct FinishCursor final {
        enum class Phase : std::uint8_t {
            Retire, AutoEnd, CheckIdle, ReadDue, Destroy, Pump, Dispatch,
            Notify, CheckAfterDestroy, ReadDueAfterDestroy, CheckJournal,
            FinishLifecycle, Done
        };
        Phase phase = Phase::Retire;
        RetirementCursor retirement{};
        double due = 0;
    };
    struct SchedulerClock final {
        double previousRealElapsed = 0;
        double requestedRealTime = 0;
        double requestedRealDelta = 0;
        double targetEffectTime = 0;
        double effectDelta = 0;
        double timeScale = 1;
        double initialRootAge = 0;
    };
    struct AdvanceFramesCursor final {
        enum class Phase : std::uint8_t { FindNext, RunBoundary, Complete, Done };
        Phase phase = Phase::FindNext;
        AdvanceBoundaryPhase boundary = AdvanceBoundaryPhase::Evaluate;
        double target = 0;
        double next = 0;
        std::uint32_t round = 0;
    };
    enum class AdvanceParentPhase : std::uint8_t {
        PendingPump, PendingDispatch, PendingPumpAgain, PendingAutoEnd, PendingAutoEndFinish,
        PendingNotify, PendingFinish, StartRoot, RefreshTime, Frames, Done
    };
    struct SchedulerState final {
        SchedulerClock clock{};
        AdvanceParentPhase parent = AdvanceParentPhase::PendingPump;
        StartBoundaryPhase start = StartBoundaryPhase::Pump;
        AdvanceFramesCursor advance{};
        std::array<FinishCursor, 2> finish{};
        std::size_t finishDepth = 0;
    };
    auto scheduler() noexcept -> SchedulerState& { return scheduler_; }

    struct Clock final {
        double requestedRealTime = 0;
        double requestedRealDelta = 0;
        double targetEffectTime = 0;
        double effectDelta = 0;
        double timeScale = 1;
    };

    struct Frame final {
        Phase phase = Phase::Advance;
        std::uint32_t stage = 0;
        std::uint32_t round = 0;
        std::uint32_t templateIndex = 0;
        std::uint32_t instanceIndex = 0;
        std::uint32_t routeIndex = 0;
        std::uint64_t instanceId = 0;
        bool finalizedEarlier = false;
    };

    auto begin(std::uint64_t generation, std::uint64_t epoch, Clock clock) noexcept -> Result
    {
        if (state_ != State::Idle)
        {
            return Result::Busy;
        }
        if (!generation || !epoch || !validClock(clock))
        {
            return Result::InvalidArgument;
        }
        generation_ = generation;
        epoch_ = epoch;
        clock_ = clock;
        count_ = 0;
        failure_ = Result::Ok;
        state_ = State::Running;
        return Result::Ok;
    }

    auto push(Frame frame) noexcept -> Result
    {
        if (state_ != State::Running)
        {
            return Result::NotReady;
        }
        if (count_ == frames_.size())
        {
            return fail(Result::InsufficientWork);
        }
        frames_[count_++] = frame;
        return Result::Ok;
    }

    auto pop(Frame& frame) noexcept -> Result
    {
        frame = {};
        if (state_ != State::Running || !count_)
        {
            return Result::NotReady;
        }
        frame = frames_[--count_];
        frames_[count_] = {};
        return Result::Ok;
    }

    // The returned ticket is valid for this pause only. A complete call-chain
    // must already have been saved before the worker is joined and this is
    // called; this class does not verify scheduler-specific frame contents.
    auto suspend(std::uint64_t& ticket) noexcept -> Result
    {
        ticket = 0;
        if (state_ != State::Running || !count_)
        {
            return Result::NotReady;
        }
        if (sequence_ == (std::numeric_limits<std::uint64_t>::max)())
        {
            return fail(Result::CounterOverflow);
        }
        ticket_ = ++sequence_;
        ticket = ticket_;
        state_ = State::Paused;
        return Result::Ok;
    }

    // These predicates are asserted by the serialized owner, not locks.
    // Queue backpressure and partial scheduler work are not maintenance and
    // must never be routed through this entry point.
    auto resume(std::uint64_t generation, std::uint64_t epoch,
        std::uint64_t ticket, bool workerJoined, bool allCommitted) noexcept -> Result
    {
        if (state_ != State::Paused)
        {
            return Result::NotReady;
        }
        if (generation != generation_ || epoch != epoch_ || !ticket || ticket != ticket_)
        {
            return Result::InvalidHandle;
        }
        if (!workerJoined)
        {
            return Result::Busy;
        }
        if (!allCommitted)
        {
            return Result::NotReady;
        }
        ticket_ = 0;
        state_ = State::Running;
        return Result::Ok;
    }

    auto complete() noexcept -> Result
    {
        if (state_ != State::Running || count_)
        {
            return Result::NotReady;
        }
        state_ = State::Idle;
        generation_ = epoch_ = ticket_ = 0;
        clock_ = {};
        return Result::Ok;
    }

    auto fail(Result failure) noexcept -> Result
    {
        if (failure == Result::Ok || state_ == State::Idle)
        {
            return Result::InvalidArgument;
        }
        if (state_ == State::Failed)
        {
            return failure_;
        }
        failure_ = failure;
        ticket_ = 0;
        state_ = State::Failed;
        return failure;
    }

    // Cleanup only. Monotonic pause sequence is deliberately not reset.
    // The synchronous scheduler may hold references into scheduler_ when an
    // authored root force cancels this protocol. Do not overwrite that
    // storage here; its cursors are reinitialized on their next entry and
    // are not themselves a resumable operation.
    void cancel() noexcept
    {
        state_ = State::Idle;
        generation_ = epoch_ = ticket_ = 0;
        count_ = 0;
        frames_ = {};
        clock_ = {};
        failure_ = Result::Ok;
    }

    auto state() const noexcept -> State { return state_; }
    auto frameCount() const noexcept -> std::size_t { return count_; }
    auto clock() const noexcept -> Clock { return clock_; }
    auto failure() const noexcept -> Result { return failure_; }

private:
    static auto validClock(const Clock& clock) noexcept -> bool
    {
        return std::isfinite(clock.requestedRealTime) && clock.requestedRealTime >= 0 &&
            std::isfinite(clock.requestedRealDelta) && clock.requestedRealDelta >= 0 &&
            std::isfinite(clock.targetEffectTime) && clock.targetEffectTime >= 0 &&
            std::isfinite(clock.effectDelta) && clock.effectDelta >= 0 &&
            std::isfinite(clock.timeScale) && clock.timeScale >= 0;
    }

    std::array<Frame, maxFrames> frames_{};
    SchedulerState scheduler_{};
    Clock clock_{};
    std::size_t count_ = 0;
    std::uint64_t generation_ = 0, epoch_ = 0, sequence_ = 0, ticket_ = 0;
    State state_ = State::Idle;
    Result failure_ = Result::Ok;
};

}
