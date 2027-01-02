#pragma once

#include "liberafx/Numbers.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/engine/Host/LbLifetime.h"
#include <cstddef>
#include <cstdint>
#include <memory>

namespace liberafx {

using GeneratorInstanceId = std::uint64_t;
// #376: the most instances a Spawnable Group may run at once in one host, and the default: only an effect that starts
// groups faster than they end gets there. Storage grows with the instances that run.
inline constexpr std::size_t kLbMaxInstancesPerGroup = LIBERA_MAX_INSTANCES_PER_GROUP;
using GeneratorInstanceAccess = Result (*)(void *, Instance &) noexcept;
// #264: several instances at once (instances[index] for ids[index]).
using GeneratorInstancesAccess = Result (*)(void *, Instance *const *, std::size_t) noexcept;

struct GeneratorCapture final {
    std::uint8_t nodeId[16]{};
    std::uint8_t inputSlot = 0;
    std::uint8_t component = 0;
    double value = 0;
};

// Destroy is a local group output, never a game-facing callback.
enum class GeneratorEventKind : std::uint8_t { Spawn = 1, Stop = 2, Destroy = 3 };
struct GeneratorEvent final {
    GeneratorEventKind kind{};
    std::uint8_t containerId[16]{};
    GeneratorInstanceId instanceId = 0;
    double startTime = 0;
    std::uint64_t seed = 0;
};
struct GeneratorSignalEvent final {
    std::uint8_t containerId[16]{};
    GeneratorInstanceId instanceId = 0;
    std::uint8_t nodeId[16]{};
    double time = 0;
    std::uint64_t seed = 0;
    std::uint64_t sender = 0; // #352: what setSignalSender said when it was sent
};

// #369: what happens in an instance just before a Signal of its owner's graph runs in it; an error keeps the Signal out.
struct GeneratorSignalEntry final {
    Result (*enter)(void* context, GeneratorInstanceId id) noexcept = nullptr;
    void* context = nullptr;
    // Live inputs that came with this Signal: the graph reads them at once, not at its next step.
    const GeneratorCapture* live = nullptr;
    std::size_t liveCount = 0;
};

// #369: a value that leaves an instance with one of its Signals: read when the Signal fires, kept with the queued event.
struct GeneratorSignalValue final {
    std::uint8_t signalNodeId[16]{};
    std::uint8_t sourceNodeId[16]{};
    std::uint32_t width = 0; // 1..4
    std::uint32_t lane = 0;  // its place in the values of an event
};

struct GeneratorLifecycle final {
    std::uint8_t onStartNodeId[16]{};
    std::uint8_t lifeNodeId[16]{};
    std::size_t instructionBudget = 0;
    bool hasOnStart = false;
    bool hasLife = false;
    bool enableDeferredSignals = false;
};

using GeneratorDropped = void (*)(void* context, GeneratorInstanceId id, std::uint64_t seed) noexcept;

// enqueueSpawn may be called concurrently; all other operations belong to one
// owner thread. The Program, bytecode, registry and bindings must outlive the pool.
// Evaluation is synchronous; events are host data, never engine object operations.
class LIBERA_RUNTIME_CORE_API GeneratorPool final {
public:
    static Result create(const Program& program, const std::uint8_t containerId[16],
        std::size_t maxActive, std::size_t memoryBudgetBytes, std::size_t eventCapacity,
        std::unique_ptr<GeneratorPool>& out) noexcept;
    static Result createWithCaptureLimit(const Program& program, const std::uint8_t containerId[16],
        std::size_t maxActive, std::size_t memoryBudgetBytes, std::size_t eventCapacity,
        std::size_t maxCaptureLanes, std::unique_ptr<GeneratorPool>& out) noexcept;
    ~GeneratorPool();
    GeneratorPool(const GeneratorPool&) = delete;
    GeneratorPool& operator=(const GeneratorPool&) = delete;

    // CaptureAtSpawn: values address unconnected template parameter defaults.
    Result spawn(double time, const GeneratorCapture* captures, std::size_t count,
                 GeneratorInstanceId& out) noexcept;
    // Host-internal ownership tag is copied from a deferred command to the
    // materialized slot. It does not alter the public GeneratorEvent ABI.
    Result spawnTagged(double time, const GeneratorCapture* captures, std::size_t count,
                       std::uint64_t ownerTag, GeneratorInstanceId& out) noexcept;
    // Allocation-free signal callback path. The default limit is 16 lanes;
    // createWithCaptureLimit can increase it to at most 256.
    // Owner processes commands outside callback execution. A rejected command
    // remains queued until resources are available or reset clears it.
    Result enqueueSpawn(double time, const GeneratorCapture* captures, std::size_t count) noexcept;
    Result enqueueSpawnTagged(double time, const GeneratorCapture* captures, std::size_t count,
                              std::uint64_t ownerTag) noexcept;
    // #376: a host's pool, configured while empty. A spawn past maxActive or the memory budget is left out and counted
    // (Ok, no instance), and the queues grow instead of refusing, so no number of instances makes the host fail.
    Result leaveOutPastLimits() noexcept;
    // #581: the spawns that wait are lost. How many there were.
    std::size_t dropSpawns() noexcept;
    // How many spawns were left out since the pool was made or reused: past maxActive, or past the memory budget.
    std::uint64_t leftOut(bool memory) const noexcept;
    // #445: the node of an instance that gave `error` and the nodes around it (Program::nodesAround); 0: none did.
    std::size_t failedNodes(Result error, std::uint8_t (*out)[16], std::size_t capacity) const noexcept;
    std::size_t limit(bool memory) const noexcept;
    Result ownerTag(GeneratorInstanceId id, std::uint64_t& out) const noexcept;
    Result cancelSpawnsOwned(std::uint64_t ownerTag) noexcept;
    Result processSpawns(std::size_t maxCommands, std::size_t& processed) noexcept;
    // Configure only while empty. Once configured, spawn creates an initialized
    // instance; the owner applies initial Live values, then explicitly starts it.
    Result configureLifecycle(const GeneratorLifecycle& lifecycle) noexcept;
    Result start(GeneratorInstanceId id) noexcept;
    // After draining and routing a natural Destroy event, retire the frozen
    // instance. Until then its values are readable but it cannot evaluate.
    Result finalize(GeneratorInstanceId id) noexcept;
    // #180, #369: how an Effect node ends when idle, in two steps like the effect alone. closeSignals: it begins to end;
    // Signals from its owner's graph no longer reach it, its own graph still runs. endNow: it is over, as if its Life Time
    // had run out and its Destroy had been taken from the queue; finalize retires it. seed: what that Destroy would carry.
    Result closeSignals(GeneratorInstanceId id) noexcept;
    Result endNow(GeneratorInstanceId id, std::uint64_t &seed) noexcept;
    Result stop(GeneratorInstanceId id) noexcept;
    Result reset() noexcept;
    // #290: ends every instance at once, also one whose Destroy was published but which is not finalized yet, and
    // clears what is queued. No event: `dropped` is told of each instance, so it never fails for want of queue space.
    Result dropAll(GeneratorDropped dropped, void* context) noexcept;
    // Loading-time slabs; reset emits no events and restarts lease-local IDs/seeds.
    // #153: prepares up to `slots` instance slots now (at most maxActive). A spawn that finds none free still makes
    // one within the memory budget; the slot list was reserved to maxActive, so that never reallocates it.
    Result prepareStorage(std::size_t slots = SIZE_MAX) noexcept;
    Result resetForPoolReuse() noexcept;
    // Force is distinct from Stop/Destroy. Owner-thread, job boundary only;
    // Busy never frees running work. No lifecycle callback or Stop event runs.
    // Purges the target's queued lifecycle/signal events, including unpublished
    // natural Destroy, and releases deferred signals with its instance storage.
    // Already retired issued IDs succeed; unknown/zero IDs are rejected.
    Result forceTerminate(GeneratorInstanceId id) noexcept;
    // Also discards queued spawn commands. Other pools are not affected.
    Result forceTerminateAll() noexcept;
    Result pendingForceRequest(GeneratorInstanceId id, std::uint8_t& scope) const noexcept;
    // #257: whether any live instance holds a deferred signal (nextDeferredSignal finds none otherwise).
    bool hasDeferredSignals() const noexcept;
    // #257: the first live instance with an id above `after` that holds a force request (id 0: none), checked under one
    // lock in id order. Busy when an instance is running, as pendingForceRequest.
    Result nextForceRequest(GeneratorInstanceId after, GeneratorInstanceId& id, std::uint8_t& scope) const noexcept;
    // Apply host-selected Live lanes to one instance before evaluate. CaptureAtSpawn
    // lanes must not be passed here; their values stay fixed from spawn.
    Result setLive(GeneratorInstanceId id, const GeneratorCapture* values,
                   std::size_t count) noexcept;
    // Apply CaptureAtSpawn values to a materialized instance before start.
    Result setCaptured(GeneratorInstanceId id, const GeneratorCapture* values,
                       std::size_t count) noexcept;
    // Configure the template's local signal outputs before spawning any instances.
    Result setSignalOutputs(const std::uint8_t* nodeIds, std::size_t count) noexcept;
    // Broadcast a parent signal to every started, non-expiring instance.
    Result dispatchSignal(const std::uint8_t nodeId[16], double time,
                         std::size_t instructionBudget) noexcept;
    // Targeted notification: every call is one arrival; never sets lifetime or
    // invokes ownerDestroy. time must equal the last evaluated effect time.
    Result dispatchSignal(GeneratorInstanceId id, const std::uint8_t nodeId[16],
                          double time, std::size_t instructionBudget) noexcept;
    Result dispatchSignalOwned(const std::uint8_t nodeId[16], double time,
                               std::size_t instructionBudget,
                               std::uint64_t ownerTag, const GeneratorSignalEntry& entry = {}) noexcept;
    Result setTimeContext(GeneratorInstanceId id, double effectTime, double frameDelta) noexcept;
    Result setTimeContext(GeneratorInstanceId id, double effectTime, double frameDelta,
                          double realEffectTime, double realInstanceAge, double realFrameDelta) noexcept;
    Result withInstance(GeneratorInstanceId id, GeneratorInstanceAccess access,
                        void *context) noexcept;
    // #276 (LbGeneratorPoolFrame.cpp): one instance's per-frame preparation under one lock, the same steps and results
    // as setHostQuality, setTimeContext, then (when live is set) setLive with liveResult as the captures' own
    // result, then (when access is set) withInstance(access).
    struct InstanceFrame final {
        HostQualitySnapshot quality{};
        // time: of the host. effectTime: what the instance's graph reads, earlier when the instance stood still (#515).
        double time = 0, effectTime = 0, frameDelta = 0, realEffectTime = 0, realInstanceAge = 0, realFrameDelta = 0;
        bool live = false;
        Result liveResult = Result::Ok;
        const GeneratorCapture *captures = nullptr;
        std::size_t captureCount = 0;
        GeneratorInstanceAccess access = nullptr;
        void *context = nullptr;
    };
    Result prepareInstance(GeneratorInstanceId id, const InstanceFrame &frame) noexcept;
    // #515: the host's time went on by `seconds` and the instance stood still: its start moves on with the time.
    void moveStart(GeneratorInstanceId id, double seconds) noexcept;
    // #515: whether these live values are others than the ones the instance has.
    bool liveDiffers(GeneratorInstanceId id, const GeneratorCapture *values, std::size_t count) const noexcept;
    // #276: true when a pump could find work here: queued spawns, events or signal events, an instance that asked to
    // be ended, or the pool executing (a pump would report Busy).
    bool hasPendingWork() const noexcept;
    // #264: access(context, instances, count) with every id resolved under one lock; scratch holds count pointers.
    // The pool is executing meanwhile (other calls return Busy), so the instances stay in place.
    Result withInstances(const GeneratorInstanceId *ids, std::size_t count, Instance **scratch,
                         GeneratorInstancesAccess access, void *context) noexcept;
    Result setHostQuality(GeneratorInstanceId id, const HostQualitySnapshot& snapshot) noexcept;
    // #213: the instance's seed for its Effect Graph and Emission Random nodes.
    Result setInstanceSeed(GeneratorInstanceId id, std::uint32_t seed, const math::DrawnSeeds& drawn = {}) noexcept;
    Result setDebugHooks(GeneratorInstanceId id, const ExecutionDebugHooks& hooks) noexcept;
    // Deferred-signal lifecycles require monotonic evaluation without skipping
    // their next due time. Other lifecycles retain random-access evaluation.
    Result evaluate(GeneratorInstanceId id, double time) noexcept;
    // Due time is in the effect clock (instance start + local deadline).
    Result nextDeferredSignal(GeneratorInstanceId id, double& time, bool& hasSignal, std::uint32_t* node = nullptr) noexcept;
    Result dispatchDeferredSignal(GeneratorInstanceId id, double time, std::size_t instructionBudget,
                                  bool drop = false) noexcept; // drop: as Instance::dispatchDeferredSignal
    // #376: in every instance, the Signals that are due before `time` (effect clock) are due then.
    Result postponeDeferredSignals(double time) noexcept;
    // Actual evaluated local age, including work draining past Life Time.
    Result elapsed(GeneratorInstanceId id, double& out) noexcept;
    // Send the owner's natural end request at the last evaluated global time.
    // Each instance receives it at most once, even if a callback fails.
    Result ownerDestroy(GeneratorInstanceId id, const std::uint8_t nodeId[16],
                        double time, std::size_t instructionBudget) noexcept;
    // The Life Time of the instance is over and nothing of its own graph waits: evaluate and dispatchSignal refuse it.
    bool over(GeneratorInstanceId id) const noexcept;
    // #369: a Signal in an instance whose Life Time is over or that ends when idle: its On Destroy, or a Signal of a group
    // in it. Its graph is evaluated again from here on, so that a Delay behind the Signal works; Signals of its owner's
    // graph no longer reach it, and only endNow ends it. now: only its times are read; what follows from the instance's
    // age stays as at its last evaluation until the next one. nodeId may be null: its graph runs on, and the caller hands
    // it Signals itself (#402: those of its particles).
    Result runAfterEnd(GeneratorInstanceId id, const std::uint8_t nodeId[16],
                       const InstanceFrame& now, std::size_t instructionBudget) noexcept;
    // Last successful update, including the frozen expiry boundary.
    Result lifetime(GeneratorInstanceId id, LifetimeSample& out) noexcept;
    // port: the node's output port (Instance::valueComponents).
    Result value(GeneratorInstanceId id, const std::uint8_t nodeId[16],
                 double out[4], std::uint8_t& width, std::uint8_t port = 0) noexcept;
    // #281: the same with the node's place kept by the caller (Instance::valueComponents).
    Result value(GeneratorInstanceId id, const std::uint8_t nodeId[16], std::uint8_t port, ValueSource& source,
                 double out[4], std::uint8_t& width) noexcept;
    // value() that also answers while a graph of this pool runs (value() is Busy then): for the thread that runs it.
    Result valueInDispatch(GeneratorInstanceId id, const std::uint8_t nodeId[16],
                           double out[4], std::uint8_t& width, std::uint8_t port = 0) noexcept;
    bool popEvent(GeneratorEvent& out) noexcept;
    // values: room for the lanes given to setSignalValues, written when the pool has such values; or null.
    bool popSignalEvent(GeneratorSignalEvent& out, double* values = nullptr) noexcept;
    // #352: whose Signal runs in the graphs of this pool from now on: the scope tag of an instance of an inner group. 0: none.
    void setSignalSender(std::uint64_t scopeTag) noexcept;
    // Before the first spawn. lanes: the size of one event's values. origins: each event has one lane more, with the number
    // that setSignalOrigin gave last when the Signal was sent.
    Result setSignalValues(const GeneratorSignalValue* values, std::size_t count, std::size_t lanes, bool origins = false) noexcept;
    void setSignalOrigin(std::uint32_t origin) noexcept;
    // Unwired inputs of a running instance and their nodes' values, for the readers of this very call.
    Result writeNow(GeneratorInstanceId id, const GeneratorCapture* values, std::size_t count) noexcept;
    std::size_t pendingEventCount() const noexcept;
    std::size_t pendingSignalEventCount() const noexcept;
    std::size_t activeCount() const noexcept;
    std::size_t waitingSpawns() const noexcept; // queued, for the next processSpawns
    /// #153 Bytes committed against memoryBudgetBytes (the pool's base plus every prepared slot).
    std::size_t reservedBytes() const noexcept;

private:
    struct Impl;
    explicit GeneratorPool(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

}
