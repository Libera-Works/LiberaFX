#pragma once

#include "LbGrowingRing.h"
#include "LbCostTiming.h"
#include "LbNamedIoEventRing.h"
#include "LbSpawnableHostCursors.h"
#include "../Fields/LbWorldField.h"
#include "../Particles/LbBirthSpread.h"
#include "liberafx/engine/Renderer/LbRadialBlurCards.h"
#include "liberafx/engine/Host/LbBuiltinSignals.h"
#include "liberafx/engine/Host/LbEffectLifecycle.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbFrameInputs.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "LbRunningList.h"
#include "LbPlayRecord.h"
#include "LbScopeRecord.h"
#include "LbTicks.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "../Math/LbRandomMath.h"
namespace liberafx::json { class Value; }
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace liberafx {
// #391: one renderer of the package's engine and its Feature Level.
struct RendererLevel final {
  std::string id;
  std::uint8_t level = 0;
};
// #144 stage 5: the reserved World matrix property an unconnected placement reads (Editor/Models/Graph/WorldOriginLowering.cs).
inline constexpr const char *kLbWorldOriginProperty = "__LFX_WORLD_ORIGIN";
}
namespace liberafx::spawnable_host_detail {
// #264: GuardedCpuWorld's stop for a missed flush (test and Debug builds): prints and aborts.
[[noreturn]] void pendingCpuWorldTouched() noexcept;
inline auto nextHostGeneration(std::uint64_t& out) noexcept -> Result {
  static auto generation=std::atomic<std::uint64_t>{1};
  auto next=generation.load(std::memory_order_relaxed);
  do {
    if (next==UINT64_MAX) return Result::CounterOverflow;
  } while (!generation.compare_exchange_weak(next,next+1,std::memory_order_relaxed));
  out=next;
  return Result::Ok;
}
inline constexpr auto kLbBytecodeHeaderBytes = std::size_t{32};

inline auto isNonzero(const std::uint8_t id[16]) noexcept -> bool {
  for (auto index = 0u; index < 16; ++index) {
    if (id[index]) {
      return true;
    }
  }
  return false;
}

inline auto sameId(const std::uint8_t left[16],
                   const std::uint8_t right[16]) noexcept -> bool {
  return std::memcmp(left, right, 16) == 0;
}

struct OwnerOperation final {
  bool &busy;
  explicit OwnerOperation(bool &value) noexcept : busy(value) { busy = true; }
  ~OwnerOperation() { busy = false; }
};
// An OwnerOperation that may run graphs: what it sent has the Output Properties of its end (docs/design/game-api.md §8).
template <typename Host> struct GraphOperation final {
  Host &host;
  OwnerOperation operation;
  explicit GraphOperation(Host &value) noexcept : host(value), operation(value.operationActive) { value.dropping = false; }
  GraphOperation(const GraphOperation &) = delete;
  GraphOperation &operator=(const GraphOperation &) = delete;
  ~GraphOperation() {
    const auto *properties = host.signalProperties();
    if (!properties || !properties->isOpen() || properties->joins) return;
    if (const auto result = host.closeSignalStep(); result != Result::Ok && host.failure == Result::Ok) host.failure = result;
  }
};

struct CpuStep; // LbSpawnableHostCpuStep.h

struct OwnerTagOperation final {
  std::uint64_t &current;
  std::uint64_t previous;
  OwnerTagOperation(std::uint64_t &value, std::uint64_t next) noexcept
      : current(value), previous(value) {
    current = next;
  }
  ~OwnerTagOperation() { current = previous; }
};

struct CpuWorldOperation final {
  CpuParticleWorld *&current;
  CpuParticleWorld *previous;
  CpuWorldOperation(CpuParticleWorld *&value, CpuParticleWorld *next) noexcept
      : current(value), previous(value) {
    current = next;
  }
  ~CpuWorldOperation() { current = previous; }
};

inline auto validScope(const SpawnableScope &scope) noexcept -> bool {
  if (scope.kind == SpawnableScopeKind::Effect) {
    return !scope.instanceId && !isNonzero(scope.containerId);
  }
  return scope.kind == SpawnableScopeKind::Instance && scope.instanceId &&
         isNonzero(scope.containerId);
}

struct AlignedBuffer final {
  void *data = nullptr;
  std::size_t alignment = 16;
  ~AlignedBuffer() { release(); }
  void release() noexcept {
    if (data) {
      ::operator delete(data, std::align_val_t{alignment});
    }
    data = nullptr;
  }
  AlignedBuffer() = default;
  AlignedBuffer(const AlignedBuffer &) = delete;
  AlignedBuffer &operator=(const AlignedBuffer &) = delete;
  auto allocate(std::size_t bytes, std::size_t requested) noexcept -> Result {
    alignment = std::max<std::size_t>(requested, 16);
    if (!bytes) {
      return Result::Ok;
    }
    try {
      data = ::operator new(bytes, std::align_val_t{alignment});
      std::memset(data, 0, bytes);
      return Result::Ok;
    } catch (const std::bad_alloc &) {
      return Result::InsufficientWork;
    }
  }
};

// #153: host-owned per-frame scratch. The vector keeps its capacity across frames; leased marks it borrowed.
template <class T> struct ScratchVector final {
  std::vector<T> items;
  bool leased = false;
};

// #153: borrows a host's scratch vector for one call, so per-frame scratch allocates nothing once warm. The common
// call uses the host's vector in place: no vector object is built or moved, which also matters in MSVC Debug
// builds, where every new vector allocates an iterator-debug proxy. A nested call finds the scratch leased and
// uses its own vector for that call.
template <class T> struct ScratchLease final {
  spawnable_host_detail::ScratchVector<T> &home;
  const bool nested;
  std::optional<std::vector<T>> own;
  std::vector<T> &value;
  explicit ScratchLease(ScratchVector<T> &scratch) noexcept
      : home(scratch), nested(scratch.leased), value(nested ? own.emplace() : scratch.items) {
    home.leased = true;
    value.clear();
  }
  ~ScratchLease() {
    if (!nested) home.leased = false;
  }
  ScratchLease(const ScratchLease &) = delete;
  ScratchLease &operator=(const ScratchLease &) = delete;
};

struct CurveStore final {
  struct Item final {
    std::array<std::uint8_t, 16> nodeId{};
    std::uint32_t nodeIndex = 0;
    std::vector<CurveKey> keys;
  };
  std::vector<Item> items;
  std::vector<CurveOverrideView> views;
  void rebuildViews() {
    views.clear();
    views.reserve(items.size());
    for (const auto &item : items) {
      views.push_back({item.nodeIndex, item.keys.data(), item.keys.size()});
    }
  }
};

struct SpawnCallbackContext final {
  GeneratorPool *pool = nullptr;
  std::uint64_t *ownerTag = nullptr;
  // #231: the target template's quality Stop (TemplateState::qualityStopped): spawns are dropped while it holds.
  const bool *stopped = nullptr;
  // #254: counts the spawns dropped while stopped (TemplateState::qualitySkippedSpawns).
  std::uint64_t *skipped = nullptr;
  std::array<std::array<std::uint8_t, 16>, 4> nodeIds{};
  std::array<std::uint8_t, 4> widths{};
  std::uint8_t inputCount = 0;
};

struct SignalInputCallbackContext final {
  GeneratorPool *pool = nullptr;
  std::uint64_t *ownerTag = nullptr;
  std::array<std::uint8_t, 16> nodeId{};
  // #369: how the Signal enters instances with groups or particles of their own (Impl::deliverSignal); null: directly.
  Result (*deliver)(const SignalInputCallbackContext &context, double effectTime, std::uint64_t ownerTag) noexcept = nullptr;
  void *host = nullptr;  // SpawnableHost::Impl
  void *state = nullptr; // its TemplateState
};

struct CpuSignalCallbackContext final {
  CpuParticleWorld **activeWorld = nullptr;
  std::array<std::uint8_t, 16> nodeId{};
};

auto bytecodeNodeCount(const std::vector<std::uint8_t> &bytes,
                       std::size_t &count) noexcept -> Result;
auto loadProgram(const std::vector<std::uint8_t> &bytes,
                 const CustomNodeDescriptor *registry,
                 std::size_t registryCount,
                 std::vector<CustomNodeBinding> &bindings, Program &out)
    -> Result;
auto findSignalType(const std::vector<std::uint8_t> &bytes,
                    const std::uint8_t nodeId[16],
                    std::array<std::uint8_t, 16> &typeId) noexcept -> Result;
// Custom Signal nodes with this id: how many, and the type id and input count of the last one.
auto findSignalNodes(const std::vector<std::uint8_t> &bytes, const std::uint8_t nodeId[16],
                     std::array<std::uint8_t, 16> &typeId, std::uint8_t &inputCount,
                     std::size_t &matches) noexcept -> Result;
auto enqueueSpawn(CustomNodeInvocation &call) noexcept -> Result;
auto dispatchTemplateSignal(CustomNodeInvocation &call) noexcept -> Result;
// By node of a scope's program: whether a Signal that leaves the node can start a group or reach an instance of one.
// outputs: the nodes that send a Signal out of the scope, which may start a group there.
auto groupStarters(const Program &program, const std::vector<std::array<std::uint8_t, 16>> &outputs = {})
    -> std::vector<std::uint8_t>;
auto dispatchCpuParticleSignal(CustomNodeInvocation &call) noexcept -> Result;
auto passthroughDescriptor(CustomNodeDescriptor &out) noexcept -> void;
} // namespace liberafx::spawnable_host_detail

namespace liberafx {
struct SpawnableHost::Impl final {
  // #251: measured effect-world advance time (scheduling only): the last sample and its EWMA, negative until measured.
  double lastAdvanceSeconds = -1, measuredAdvanceSeconds = -1;
  // #271: the editor's cost measurement (LbCostTiming.h); null while off.
  std::unique_ptr<cost_timing::Totals> costTiming;
  enum class ExecutionReservation : std::uint8_t { None, DirectAdvance, EffectWorld };
  // Who runs the host now: its own advance, Stop, ForceTerminate and pool reset, or an EffectWorld.
  std::atomic<ExecutionReservation> executionReservation{ExecutionReservation::None};
  struct DirectReservation final {
    std::atomic<ExecutionReservation> &reservation;
    bool acquired = false;
    explicit DirectReservation(std::atomic<ExecutionReservation> &value) noexcept : reservation(value) {
      auto expected = ExecutionReservation::None;
      acquired = reservation.compare_exchange_strong(expected, ExecutionReservation::DirectAdvance,
          std::memory_order_acq_rel, std::memory_order_acquire);
    }
    DirectReservation(const DirectReservation &) = delete;
    DirectReservation &operator=(const DirectReservation &) = delete;
    ~DirectReservation() {
      if (acquired) {
        reservation.store(ExecutionReservation::None, std::memory_order_release);
      }
    }
  };
  // #264: a Spawnable instance's CPU Particle world. Its advance may be pending (recorded in the instance loop and run
  // with the template's other instances, Impl::runCpuGroup): touching the world then is a missed flush. Builds with
  // LIBERAFX_PENDING_CPU_GUARD (tests, Debug) stop there; the host flushes the instance first (flushCpuStep).
  class GuardedCpuWorld final {
  public:
    GuardedCpuWorld() = default;
    GuardedCpuWorld(std::unique_ptr<CpuParticleWorld> world) noexcept : world_(std::move(world)) {}
    GuardedCpuWorld(GuardedCpuWorld &&other) noexcept
        : world_(std::move(other.world_)), pending_(other.pending_) { other.pending_ = false; }
    GuardedCpuWorld &operator=(GuardedCpuWorld &&other) noexcept {
      check();
      world_ = std::move(other.world_);
      pending_ = other.pending_;
      other.pending_ = false;
      return *this;
    }
    GuardedCpuWorld &operator=(std::unique_ptr<CpuParticleWorld> world) noexcept {
      check();
      world_ = std::move(world);
      return *this;
    }
    explicit operator bool() const noexcept { return static_cast<bool>(world_); }
    auto operator->() const noexcept -> CpuParticleWorld * { check(); return world_.get(); }
    auto operator*() const noexcept -> CpuParticleWorld & { check(); return *world_; }
    auto get() const noexcept -> CpuParticleWorld * { check(); return world_.get(); }
    void reset() noexcept { check(); world_.reset(); }
    auto release() noexcept -> std::unique_ptr<CpuParticleWorld> { check(); return std::move(world_); }
    // The pending machinery only.
    auto raw() const noexcept -> CpuParticleWorld * { return world_.get(); }
    auto pending() const noexcept -> bool { return pending_; }
    void setPending(bool value) noexcept { pending_ = value; }

  private:
    void check() const noexcept {
#if defined(LIBERAFX_PENDING_CPU_GUARD)
      if (pending_) spawnable_host_detail::pendingCpuWorldTouched();
#endif
    }
    std::unique_ptr<CpuParticleWorld> world_;
    bool pending_ = false;
  };
  // #437 (docs/design/spread-births.md): a GPU particle system whose births are spread, of a scope's render configuration
  // ("gpuBirthSpread"), and what an instance of the scope keeps for it.
  struct GpuBirthSystem final {
    std::array<std::uint8_t, 16> node{};
    std::array<std::array<std::uint8_t, 16>, 4> rows{};
    std::vector<std::array<std::uint8_t, 16>> rates;
    birth_spread::Rates found; // the rates in the scope's program, the same for all its instances
  };
  // The rows of one system for one step of the last advance; none when its births are not spread.
  struct GpuBirthRows final {
    std::array<std::uint8_t, 16> node{};
    std::uint64_t instance = 0; // 0: the effect
    std::uint32_t step = 0;
    birth_spread::GpuRows rows{};
  };
  std::vector<GpuBirthSystem> rootGpuBirths;
  std::unique_ptr<draw::RadialBlurCards> rootBlurs; // #556: null without a Radial Blur Renderer at the Feature Level
  bool radialBlurs = false; // some scope has one
  std::vector<birth_spread::Track> rootGpuBirthTracks;
  std::vector<GpuBirthRows> gpuBirthRows;
  bool spreadsGpuBirths = false; // some scope has such a system
  static auto loadGpuBirths(const blocks::Block &draws, std::vector<GpuBirthSystem> &systems) -> void;
  void recordGpuBirths(std::uint32_t step) noexcept;
  // The effect stood still in this frame: where its owner went meanwhile is no way for births.
  void noteStillOwner() noexcept { if (started && readsOwner() && ownerMatrix != (packageData.fixedStepRate ? frameOwner : passedOwner)) ownerJumped = true; }
  // The owner's way in an advance that is cut into several boundaries (fixed steps, Delays, ends of lives): each reads the
  // owner at its own time of the way since the last boundary, one that ends with the frame the owner itself.
  struct OwnerWay final {
    Impl &host;
    std::array<double, 16> owner;         // what the game gave
    std::array<double, 16> begin, before; // where the last boundary read it, and what the game gave in the frame before
    birth_spread::Way ways[2];            // from begin to before, and from there to owner
    double from = 0, to = 0;              // effect seconds
    // When the owner was there, counted from the last step: begin, before, owner, and the end of the last step. The steps lie behind the
    // frames by the time that waits for the next step (#632). Without a fixed step the last boundary is the frame before.
    double beginTime = 0, beforeTime = 0, ownerTime = 1, endTime = 1;
    bool moved = false, made[2]{};
    explicit OwnerWay(Impl &value);
    ~OwnerWay();
    OwnerWay(const OwnerWay &) = delete;
    OwnerWay &operator=(const OwnerWay &) = delete;
    void put(const std::array<double, 16> &matrix) noexcept;
    // Before the boundary at `at`.
    void place(double at) noexcept;
  };
  OwnerWay *ownerWay = nullptr; // of the running advance
  std::array<double, 16> passedOwner{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // the owner at the last boundary
  std::array<double, 16> frameOwner{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};  // the owner of the last advance
  std::uint64_t passedOwnerAhead = 0; // ticks: after a jump passedOwner is the owner of the frame, and the last step lies so far behind it
  void attachWorld(CpuParticleWorld &world, const std::uint8_t *group = nullptr) noexcept {
    world.tellsValuesTo(packageData, &pointSetMessages, group);
    world.usePointSetMeshes(&pointSetMeshes, &pointSetMessages);
    world.useEmitterJump(&ownerJumped, &wayShare, &stepNumber);
    world.rehearse(options.rehearsal);
  }
  struct InstanceInfo final : spawnable_host_detail::ScopeRecord {
    GeneratorInstanceId id = 0;
    GuardedCpuWorld cpuParticles;
    std::uint64_t retirementSeed = 0;
    double realStart = 0;
    // #264: the advance pass that last evaluated this instance (Impl::evaluationPass), so each pass evaluates an
    // instance once without searching the ones already done.
    std::uint32_t evaluatedPass = 0;
    bool executionDebugAttached = false;
    // Its Life Time is over: its graph no longer runs. An Effect node that ends when idle runs on until it is over.
    bool frozen = false;
    bool runsOn = false; // #369: over, but a late Signal started its graph again (runInstanceSignal)
    bool onDestroySent = false;
    bool ownerNoticed = false;  // its Owner Destroy has run
    bool sent = false;          // #352: the game got a Signal with its number, and is told when it is gone
    std::uint32_t children = 0; // #376: running instances this one owns
    // #377: whose Fields this instance reads: the scope tag of the placed effect it is in (its root has its own), or 0 for
    // the effect that the host plays. With it, from the start of that root: when it started (effect time) and where its
    // Fields stand (the world, not relative to O). An instance has it from its owner, so nothing is searched in a step.
    std::uint64_t fieldEffect = 0;
    double fieldStart = 0;
    std::array<double, 3> fieldPlace{};
    // #416: its seed, and the one that reaches the instances it spawns: that of the play, or of the nearest group with a
    // typed seed.
    std::uint32_t seed = 0;
    std::uint32_t seedBelow = 0;
    std::vector<birth_spread::Track> gpuBirths; // #437
    std::uint64_t gpuFrame = 0; // the last gpuFrames with this scope, and its index there
    std::uint32_t gpuFrameScope = 0;
  };
  struct TemplateState final {
    const SpawnablePackageTemplate *data = nullptr;
    std::uint8_t depth = 1;
    Program program;
    std::vector<NameId> portNames; // #593: of the program's Game I/O ports
    ValueNotePlace notePlace; // #581
    std::vector<CustomNodeBinding> bindings;
    spawnable_host_detail::SpawnCallbackContext spawnContext;
    std::vector<std::array<std::uint8_t, 16>> outputIds;
    std::vector<CustomNodeDescriptor> descriptors;
    std::vector<spawnable_host_detail::SpawnCallbackContext> spawnCallbacks;
    std::vector<spawnable_host_detail::SignalInputCallbackContext> signalCallbacks;
    std::vector<std::array<std::uint8_t, 16>> signalTypes;
    std::vector<spawnable_host_detail::CpuSignalCallbackContext> cpuCallbacks;
    std::unique_ptr<CpuParticleWorld> cpuDescriptorWorld;
    std::unique_ptr<GeneratorPool> pool;
    spawnable_host_detail::RunningList<InstanceInfo> instances;
    std::vector<std::unique_ptr<CpuParticleWorld>> idleCpuWorlds;
    // #153: CPU worlds this prepared host made for the template (idle or in use). Preparation makes a few; a spawn
    // that finds none idle makes kLbIdleWorldGrowth more, up to maxActivePerTemplate.
    std::size_t preparedCpuWorlds = 0;
    std::size_t madeCpuWorlds = 0; // #257: worlds made by spawns of a host that is not prepared (the bank holds them all)
    using ParameterOverride = ProgramInputValue;
    std::vector<ParameterOverride> parameterOverrides;
    spawnable_host_detail::CurveStore curveOverrides;
    // #231 (docs/design/quality-lod.md §8.1): bit t = the Spawnable Group is stopped at quality tier t; qualityStopped:
    // stopped since the last advance boundary (its instances were ended, spawns are dropped and counted).
    std::uint8_t stoppedTiers = 0;
    bool qualityStopped = false;
    bool rehearsed = false; // #579: rehearseGroups has started it
    std::uint64_t qualitySkippedSpawns = 0;
    std::vector<std::uint64_t> sentSignals; // #352: per Game I/O port, by all instances since the effect started; empty without one
    // #290: a Destroy or a Signal of its instances is wired in the owner's graph, so they can start something there.
    bool leadsOn = false;
    bool ownsTemplates = false; // a Spawnable Group sits in its graph
    std::vector<std::uint8_t> startsGroups; // groupStarters(program), empty without a group
    bool draws = false;         // it has a renderer (see lifetimeless)
    std::vector<GpuBirthSystem> gpuBirths; // #437
    std::unique_ptr<draw::RadialBlurCards> blurs; // #556
    // #369: the live inputs whose source is the value of a Signal, and their values for the delivery that runs.
    std::vector<SpawnablePackageCapture> signalValueInputs;
    std::vector<GeneratorCapture> signalValues;
    // #281: the live inputs as every instance reads them each frame: liveCaptures has the targets of all lanes, a read
    // writes only the values; liveSources says where each input's source lies in the owner's program. Empty when the
    // widths are not valid: readCaptures then reports it.
    std::vector<GeneratorCapture> liveCaptures;
    std::vector<ValueSource> liveSources;
  };
  // #231: a row set to Stop, read from the root render configuration ("simulationStops").
  struct QualityStop final {
    std::uint8_t kind = 0; // 0 Spawnable Group, 1 CPU Particle, 2 GPU Particle
    bool root = true;      // CPU / GPU: a system of the root scope (else of `container`)
    std::array<std::uint8_t, 16> container{};
    std::array<std::uint8_t, 16> system{};
    std::uint8_t tiers = 0; // bit t = stopped at tier t
    std::uint8_t offAt = 0; // #391: bit l - 1 = stopped at Feature Level l
  };
  std::vector<QualityStop> qualityStops;
  // #391 (docs/design/target-renderers.md §12): the Feature Level of each renderer of the package's engine
  // ("featureLevels"), the id the engine reported and its level (0: none).
  std::vector<RendererLevel> rendererLevels;
  std::string renderer;
  std::uint8_t featureLevel = 0;
  static auto readRendererLevels(const blocks::Block &draws, std::vector<RendererLevel> &out) -> Result;
  // The tiers a row is stopped at with the renderer in use: all of them when it is off at the Feature Level.
  auto stoppedTiersOf(const QualityStop &stop) const noexcept -> std::uint8_t;
  // Gives the stops to the templates and to every CPU world there is.
  auto configureStops() noexcept -> Result;
  // Reads "simulationStops" (InvalidBinary when malformed or naming a group that the package has not).
  static auto readQualityStops(const blocks::Block &draws, const SpawnablePackage &package, std::vector<QualityStop> &out) -> Result;
  // The CPU Particle Stops of one scope's world (container null: the root's).
  auto configureCpuStops(CpuParticleWorld &world, const std::uint8_t *container) noexcept -> Result;
  // The tier Stop rows follow: the host's (the game's, else the package default), else High.
  auto qualityStopTier() const noexcept -> std::uint32_t;
  // Whether a GPU system of the group `containerId` (null: the root) is stopped now, by the quality tier, the Feature Level or the budget.
  auto gpuStopped(const std::uint8_t *containerId, const std::uint8_t *systemId) const noexcept -> bool;
  // At each advance boundary: groups whose tier stops them end their instances and drop spawns from now on.
  auto applyQualityStops() -> Result;
  // #233 (quality-lod.md §8.3): the package's "budget" settings, the game's priority override and the world's last
  // decision. budgetStopped: the decision is Stopped (every group and system stops like a Stop row at this boundary).
  BudgetSettings budgetSettings;
  bool budgetPriorityOverridden = false;
  std::int32_t budgetPriorityOverride = 0;
  BudgetReport budgetReport;
  BudgetEpoch budgetEpoch;           // the world's reset counter the report was applied under (null: none)
  std::uint64_t budgetEpochSeen = 0; // its value then
  // The report in force: Run (reason None) once the world removed its budget since it was applied.
  auto currentBudget() const noexcept -> BudgetReport;
  static auto readBudget(const blocks::Block &draws, BudgetSettings &out) -> Result;
  // #289 (instance-tags-and-time.md): the package's game tags, the instance's set (package first, then the creation
  // tags), hidden / frozen by the game, the Stop Signal already sent, and the effect world that advanced the host.
  std::vector<std::string> packageGameTags, gameTags;
  bool gameHidden = false, gameFrozen = false;
  // LbStateSignals.cpp (#352).
  spawnable_host_detail::PlayRecord play;
  GoneReason instanceEnd = GoneReason::Ended; // of the instances that leave now
  struct InstanceEnd final { // another reason for a while
    Impl &host;
    GoneReason before;
    InstanceEnd(Impl &value, GoneReason reason) noexcept : host(value), before(value.instanceEnd) { host.instanceEnd = reason; }
    ~InstanceEnd() { host.instanceEnd = before; }
    InstanceEnd(const InstanceEnd &) = delete;
    InstanceEnd &operator=(const InstanceEnd &) = delete;
  };
  auto endReason() const noexcept -> GoneReason;
  void passSender(TemplateState *owner, std::uint64_t scopeTag) noexcept;
  auto markSender(std::uint64_t scopeTag) noexcept -> Result;
  void tellGone(const InstanceInfo &instance, GoneReason reason) noexcept;
  NameId stopSignalSent;
  EffectWorld *effectWorld = nullptr;
  static auto readGameTags(const blocks::Block &draws, std::vector<std::string> &out) -> Result;
  // #394: what the host reads from the package's render configurations, once for each EffectPlan (LbEffectPlan.cpp).
  struct ScopeFacts final {
    bool draws = false; // the scope has a renderer
    bool radialBlurs = false; // #556: it has a Radial Blur Renderer, at whatever Feature Level
    std::vector<GpuBirthSystem> births;
    std::vector<std::array<std::uint8_t, 16>> gpuInputs; // the nodes that a GPU program reads for each step (fixedStepValue)
  };
  struct RenderFacts final {
    Result result = Result::Ok; // why no host can be made of the package
    std::vector<ScopeFacts> scopes; // as EffectPlan's: the effect, then its templates
    std::vector<std::array<std::array<std::uint8_t, 16>, 4>> ownerDrawRows;
    std::optional<HostQualityTier> defaultTier;
    std::vector<RendererLevel> rendererLevels;
    std::vector<QualityStop> qualityStops;
    BudgetSettings budget;
    std::vector<std::string> gameTags;
  };
  // opened(scope): the render configuration of a scope, null when it has none that can be read.
  static auto readFacts(const SpawnablePackage &package, const std::function<const blocks::Block *(std::size_t)> &opened)
      -> std::shared_ptr<const RenderFacts>;
  auto useFacts(const RenderFacts &facts) -> Result;
  void readRadialBlurs(); // rootBlurs and each template's blurs, for the Feature Level of now
  void resetGameState() noexcept;
  struct SignalInputContext final {
    std::array<std::uint8_t, 16> typeId{};
    spawnable_host_detail::SignalInputCallbackContext callback;
  };
  struct SpawnContextEntry final {
    std::array<std::uint8_t, 16> typeId{};
    spawnable_host_detail::SpawnCallbackContext callback;
  };
  struct CapturedRoute final {
    const SpawnablePackageDestroyRoute *route = nullptr;
    std::vector<GeneratorCapture> captures;
    std::uint64_t ownerTag = 0;
  };
  struct ScheduledRoute final {
    std::uint64_t token = 0;
    CapturedRoute continuation;
    GeneratorInstanceId sourceInstanceId = 0;
    std::uint64_t ownerTag = 0;
  };
  struct OwnerNotice final {
    std::array<std::uint8_t, 16> containerId{};
    GeneratorInstanceId instanceId = 0;
  };

  spawnable_host_detail::CurveStore rootCurveOverrides;
  // #153: one immutable package shared by every host of a prepared pool (a copy per host cost its full size).
  std::shared_ptr<const host::EffectPlan> plan;
  const SpawnablePackage &packageData;
  host::FrameInputPorts frameInputPorts; // #394
  std::vector<PointSetCurveSlot> pointSetCurveSlots; // #394: of every scope of the package
  void findPointSetCurveSlots();
  SpawnableHostOptions options;
  std::vector<CustomNodeDescriptor> projectDescriptors;
  bool executionDebugAttached = false;
  bool instanceDebugAttached = false; // an instance had a debugger once: only then supportsSharedExecution looks at each
  bool callbackReuseSafe = true, callbackWorkerSafe = true, callbackPreparationSafe = true;
  void configureExecutionSafety() noexcept;
  Result recycleCpuWorld(TemplateState &state, InstanceInfo &instance) noexcept;
  // #153 (LbSpawnableHostReuse.cpp): idle CPU worlds made up front per template, and per growth step after that.
  static constexpr std::size_t kLbPreparedWorldsPerTemplate = 2;
  static constexpr std::size_t kLbIdleWorldGrowth = 4;
  Result prepareIdleCpuWorlds(TemplateState &state, std::size_t target) noexcept;
  std::vector<std::unique_ptr<TemplateState>> templates;
  std::vector<GeneratorCapture> captureScratch; // applyCaptures, every live instance every frame: no allocation
  CpuParticleWorld::Drops retiredDrops{}; // #109: drops of instances that already ended
  // #128 statistics (LbSpawnableHostStatistics.cpp): counts of ended scopes, the engine's report, advance timing.
  std::vector<SystemStatistics> retiredSystems;
  // Local Fields (#120): captureWorldFields' scratch, reserved by preparePoolStorage so a frame does not allocate.
  // Owners are (scopeTag, instance) sorted by tag; scope times hold one scope's age chain.
  static constexpr std::size_t kLbMaxScopeDepth = 64;
  // #196 / #257: valued signal firings (root and instance) accepted between two advances, the limit
  // (options.valuedSignalFiringsPerFrame, until somebody sets another for this play) and the firings it rejected since the host started (statistics).
  std::uint32_t valuedSignalFirings = 0, signalValueLimit = options.valuedSignalFiringsPerFrame;
  std::uint64_t valuedSignalRejects = 0;
  mutable std::vector<std::pair<std::uint64_t, const InstanceInfo *>> captureOwners;
  void gatherFieldOwners() const; // fills captureOwners
  void readFieldNumbers() const; // after gatherFieldOwners: those that nodes give, from the scopes that own them to the others
  auto findFieldOwner(std::uint64_t tag) const noexcept -> const InstanceInfo *; // null: none, or the root
  mutable std::vector<double> captureScopeTimes;
  mutable std::vector<std::uint64_t> bindScopes;
  CpuParticleWorld::FieldTruncations retiredTruncations{};
  EngineStatistics engineStatistics{};
  bool statisticsDue = true; // takeStatisticsTurn: the first frame, or a group started or ended
  double statisticsAt = 0;   // realElapsed of the last turn
  // Up to the last counter that an engine adds to: a counter of Core's own costs a host nothing here.
  static constexpr std::size_t kLbEngineCounts = [] {
    auto count = std::size_t{};
    for (auto index = std::size_t{}; index < limits::kLbCounterCount; ++index)
      if (limits::kLbCounters[index].engine) count = index + 1;
    return count;
  }();
  std::array<std::uint64_t, kLbEngineCounts> engineCounts{};
  std::uint64_t advanceCount = 0, advanceLastNs = 0, advanceMaxNs = 0, advanceTotalNs = 0;
  void resetStatistics() noexcept;
  // The sources outlive the host or its life: nobody reads them any more, so the lists leave them out (LbSpawnableHostParticleFields.cpp).
  void disconnectGpuSources() noexcept;
  // #145: drops what the last user handed the host (LbSpawnableHostPool.cpp).
  Result resetUserInputsForPoolReuse() noexcept;
  std::vector<SpawnContextEntry> spawnContexts;
  std::vector<SignalInputContext> signalInputs;
  std::vector<CustomNodeDescriptor> parentDescriptors;
  std::vector<CustomNodeBinding> parentBindings;
  Program parentProgram;
  std::vector<std::uint8_t> startsGroups; // groupStarters(parentProgram), empty without a group
  spawnable_host_detail::AlignedBuffer rootWork;
  spawnable_host_detail::AlignedBuffer rootDefaults;
  std::optional<Instance> rootInstance;
  std::unique_ptr<CpuParticleWorld> cpuParticles;
  CpuParticleWorld *activeCpuParticles = nullptr;
  SpawnableHost *startsAlone = nullptr; // in its first step alone: startRoot captures its Fields, once its graph has values
  // #103 Engine Mesh Point Sets: every CPU world of this host reads this slot (usePointSetMeshes).
  std::shared_ptr<const PointSetMeshes> pointSetMeshes = std::make_shared<PointSetMeshes>();
  std::vector<bone_points::Slot> boneSlots; // #165: External Points slots that bones fill (setPointSetBones)
  std::array<double, 16> boneOwner{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // #165: the owner in the world, metres
  bool boneOwnerJumped = false;
  bool ownerJumped = false; // #437: until a step has run; read by every CPU world (useEmitterJump)
  // #632: the time of a step by the time in which the owner went its way, for the Emitter Delta of Spawn: 1, less when an advance drops time,
  // more in the first step after a jump, 0 in the steps of a jump (also of one while the effect stood still, noteStillOwner).
  double wayShare = 1;
  bool resumed = false;     // after a pause, until the next advance
  std::uint64_t stepNumber = 0; // #624: of the step that runs, from 1 (useEmitterJump)
  std::vector<shared_points::Read> sharedPointReads; // #201: what the package reads, gathered once by initialize
  PointSetMessages pointSetMessages; // #192
  bool toldFluidLeftOut = false;
  ValueNotePlace rootNotePlace{&packageData, &pointSetMessages, nullptr, nullptr}; // #581
  std::unique_ptr<NamedIo> gameIo;
  EffectLifecycleStorage lifecycleStorage; // stays with a pooled host, so that playing again allocates nothing
  std::optional<EffectLifecycle> lifecycle;
  std::vector<NamedIoPort> gameIoPorts;
  std::vector<SpawnableHostEvent> events;
  std::size_t eventHead = 0;
  std::size_t eventCount = 0;
  std::vector<SpawnableHostEvent> pendingForceEvents;
  std::size_t pendingForceEventHead = 0;
  named_io_detail::NamedIoEventRing childGameEvents;
  // #153: per-frame scratch of evaluateFrame and notifyOwnerDestroy (ScratchLease).
  spawnable_host_detail::ScratchVector<OwnerNotice> scratchPending;
  bool endsIdleInstances = false; // #180: a template is an Effect node's with End when idle
  std::uint32_t evaluationPass = 0; // #264: InstanceInfo::evaluatedPass
  spawnable_host_detail::ScratchVector<std::uint64_t> scratchOwnerTags;
  spawnable_host_detail::ScratchVector<GeneratorInstanceId> scratchInstanceIds;
  // #264 (LbSpawnableHostCpuGroups.cpp): the CPU advances recorded in the instance loop, run together per template.
  struct PendingCpuStep final {
    GeneratorInstanceId id = 0;
    CpuParticleWorld *world = nullptr;
    double time = 0, frameDelta = 0;
    bool emitting = false;
    bool done = false;
    HostQualitySnapshot quality{};
    std::uint64_t scopeTag = 0;
    std::size_t particles = 0;
    Result result = Result::Ok;
  };
  TemplateState *pendingCpuTemplate = nullptr;
  std::vector<PendingCpuStep> pendingCpuSteps, cpuGroupSteps; // recorded; the group running now
  std::vector<GeneratorInstanceId> pendingCpuIds;
  std::vector<Instance *> pendingCpuRoots;
  std::vector<std::uint32_t> pendingCpuChunks;
  CpuGroupPath cpuGroupPath{}, cpuGroupFrame{};
  std::vector<ScheduledRoute> scheduledRoutes;
  double time = -1;
  spawnable_host_detail::RootScopeRecord rootScope; // #369: the root's life; InstanceInfo is an instance's
  CoordinateBasis coordinateBasis{};
  // #112: the last Owner Matrix in effect space (identity until the host sets one); its translation is the
  // origin the Post Process falloffs measure from.
  std::array<double, 16> ownerMatrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  // #283 (docs/design/time-determinism.md, "Attached effects"): the Draw Matrix rows that follow the owner (every
  // scope's "ownerDrawRows"; node ids are unique across scopes), the owner the last fixed step used, and the
  // correction C = present owner x last-step owner^-1 (origin-relative) that draw-side reads of those rows apply while
  // render interpolation is on and the owner moved since the last step. Reads inside steps never see it.
  std::vector<std::array<std::array<std::uint8_t, 16>, 4>> ownerDrawRows;
  std::array<double, 16> stepOwnerMatrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  std::array<double, 16> ownerCorrection{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  static auto readScopeFacts(const blocks::Block &draws, RenderFacts &facts, ScopeFacts &scope) -> Result;
  void updateOwnerCorrection() noexcept;
  // Applies the correction to a value read of nodeId (width 4) when it is an owner-following Draw Matrix row; read
  // gives the uncorrected rows of the same scope.
  template <typename Read>
  auto correctOwnerDrawRow(const std::uint8_t nodeId[16], double out[4], std::uint8_t width, Read &&read) const -> Result {
    if (!ownerCorrectionActive || width != 4) return Result::Ok;
    for (const auto &group : ownerDrawRows)
      for (auto row = 0u; row < 4; ++row) {
        if (std::memcmp(group[row].data(), nodeId, 16) != 0) continue;
        auto rows = std::array<std::array<double, 4>, 4>{};
        for (auto k = 0u; k < 4; ++k) {
          if (k == row) { std::copy_n(out, 4, rows[k].data()); continue; }
          auto kw = std::uint8_t{};
          const auto status = read(group[k].data(), rows[k].data(), kw);
          if (status != Result::Ok || kw != 4) return Result::Ok; // not a whole matrix here: leave the value as read
        }
        for (auto c = 0u; c < 4; ++c) {
          auto sum = 0.0;
          for (auto k = 0u; k < 4; ++k) sum += ownerCorrection[row * 4 + k] * rows[k][c];
          out[c] = sum;
        }
        return Result::Ok;
      }
    return Result::Ok;
  }
  // #144 stage 5: the instance origin O (effect coordinates, double). It is fixed by setOrigin, the first Owner Matrix
  // or the start, whichever comes first, and never rebased; child Spawnables share it. Every value inside the effect
  // is relative to O.
  std::array<double, 3> origin{};
  // What the rounding below took from O. The effect's Fields stand at O + this, where the owner was at the start: a particle
  // born there is at the centre of its Field, not a few micrometres beside it.
  std::array<double, 3> originRest{};
  // O is rounded to binary32, so the world identity T(-O) an unconnected placement reads is exact in float and
  // an engine adding O back in double lands on the world origin bit for bit.
  auto fixOrigin() noexcept -> Result {
    if (originFixed) return Result::Ok;
    originFixed = true;
    for (auto axis = 0u; axis < 3; ++axis) {
      const auto rounded = static_cast<double>(static_cast<float>(origin[axis]));
      originRest[axis] = origin[axis] - rounded;
      origin[axis] = rounded;
    }
    return publishOrigin();
  }
  auto publishOrigin() noexcept -> Result {
    if (!gameIo) return Result::Ok;
    const auto status = gameIo->setOrigin(origin.data());
    if (status != Result::Ok) return status;
    // The reserved World property is the identity in world space: the World port shift stores T(-O).
    static constexpr double identity[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const auto written = gameIo->setProperty(kLbWorldOriginProperty, identity, 16);
    return written == Result::NodeNotFound ? Result::Ok : written;
  }
  // Only an effect that reads Owner Matrix takes its owner as O (WorldOriginLowering wires its unconnected
  // placements to the world identity); every other effect keeps O at the world origin.
  auto readsOwner() const noexcept -> bool {
    for (const auto &port : packageData.gameIoPorts)
      if (port.kind == static_cast<std::uint8_t>(NamedIoKind::OwnerMatrix)) return true;
    return false;
  }
  // The offset O - F from this effect's space to a World Field frame's (double).
  auto fieldOffset(const world_field::Frame &frame) const noexcept -> world_field::Matrix {
    const auto &field = frame.origin();
    return {1, 0, 0, origin[0] - field[0], 0, 1, 0, origin[1] - field[1], 0, 0, 1, origin[2] - field[2], 0, 0, 0, 1};
  }
  // The same for the Fields of the effect itself (originRest).
  auto fieldPlaceIn(const world_field::Frame &frame) const noexcept -> world_field::Matrix {
    auto place = fieldOffset(frame);
    for (auto axis = 0u; axis < 3; ++axis) place[axis * 4 + 3] += originRest[axis];
    return place;
  }
  // #377: the same for the Fields of the placed effect that an instance is in: where that one started.
  static auto fieldPlaceIn(const world_field::Frame &frame, const InstanceInfo &instance) noexcept -> world_field::Matrix {
    const auto &at = instance.fieldPlace;
    const auto &field = frame.origin();
    return {1, 0, 0, at[0] - field[0], 0, 1, 0, at[1] - field[1], 0, 0, 1, at[2] - field[2], 0, 0, 0, 1};
  }
  // World Field frame for a host advanced on its own (only itself in it).
  std::unique_ptr<world_field::Frame> selfFieldFrame;
  // Its own lingering wind (§4.6), so Linger also works in the preview.
  std::unique_ptr<world_field::LingerGrid> selfLinger;
  // #377: whose a source is (setFieldSourceScope). It goes with its source, so an id that is used again starts without one. A
  // source that outlives its instance stays its effect's: no other instance gets the same tag before the host is reused, and
  // that removes every source.
  struct FieldSourceScope {
    std::uint64_t effect = 0; // InstanceInfo::fieldEffect; 0 = the effect that the host plays
    std::uint64_t instance = 0; // InstanceInfo::scopeTag; 0 = the root scope
    bool known = false;
  };
  // Says once a process that an engine registers sources without a scope although a placed effect has Fields of its own.
  void checkFieldSourceScope(const FieldSourceScope &scope) const noexcept;
  // W6-3: GPU particle systems as Field sources. The engine reduces each system on the
  // GPU and hands the representative points (effect space) back a few frames late.
  struct GpuFieldSource {
    std::uint32_t source = 0;
    world_field::TagList tags;
    std::vector<double> points;
    std::vector<std::uint64_t> ids;
    std::array<double, 16> drawMatrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // simulation -> effect world
    bool collected = false; // a Collect Libera Particles definition took it in the last bind
    FieldSourceScope scope;
  };
  std::vector<std::unique_ptr<GpuFieldSource>> gpuFieldSources;
  // Fluid Field (field-kinds.md §7.1): a tagged engine fluid's coarse grid, already in effect world, and the one that
  // stays on the GPU (setFluidGrid).
  struct FluidFieldSource {
    std::uint32_t source = 0;
    std::shared_ptr<world_field::Fluid> fluid;
    // #144 stage 5: the grid as the engine gave it (effect space) and the Field offset `fluid` was shifted by.
    world_field::Matrix effectToGrid = world_field::kLbIdentity;
    std::array<double, 3> shiftedBy{};
    std::uint32_t readers = 0; // gpu::kLbFluidReadBy...: who took it in the last bind
    std::uint32_t grid = 0;
    std::array<std::uint32_t, 3> gridDims{};
    FieldSourceScope scope;
  };
  std::vector<std::unique_ptr<FluidFieldSource>> fluidFieldSources;
  // Particle Field (field-kinds.md §10.6): a GPU particle system's gathered grid for one Field table row.
  struct ParticleFieldSource {
    std::uint32_t source = 0;
    std::shared_ptr<world_field::ParticleGrid> grid;
    bool collected = false; // a Particle Field definition took it in the last bind
    FieldSourceScope scope;
  };
  std::vector<std::unique_ptr<ParticleFieldSource>> particleFieldSources;
  // The sources that Core works itself (addGpuSource). id: their number in the lists above.
  struct GpuSourceEntry {
    std::weak_ptr<gpu::GpuSource> source;
    SpawnableScope scope{};
    std::array<std::uint8_t, 16> node{};
    std::array<double, 3> origin{}; // fieldOrigin, which stays while the instance lives
    std::uint32_t id = 0, kind = 0, lastSystem = 0; // its place in gpuSystems, when it was found
    bool registered = false, filled = false, stopped = false;
  };
  std::vector<GpuSourceEntry> gpuSources;
  std::uint32_t lastGpuSource = 0x80000000u; // above the numbers that an engine counts
  // Foundation 2, rows 1 and 2 (LbSpawnableHostGraphics.cpp): fluids by their step order, then the particle systems as they came.
  struct GpuSystemEntry {
    std::weak_ptr<gpu::GpuSystem> system;
    SpawnableScope scope{};
    std::uint64_t bytes = 0;
    std::uint32_t order = 0;
    // Of the frame that is being made.
    std::shared_ptr<gpu::GpuSystem> held;
    gpu::GpuSystem *eventsOf = nullptr; // publishes the events that it is born of
    std::uint32_t index = 0;            // in the frame's systems
    GpuStep ran{};      // runs: the step is one of this system
    bool runs = false;  // its particles step
    const std::uint32_t *words = nullptr;    // the World Fields of the host that were copied last,
    std::array<std::uint32_t, 4> wordsAt{};  // and where: first, words, upload, block
    std::uint32_t lastEvents = 0;            // where eventsOf was found
  };
  struct GpuFrameMaker;
  std::vector<GpuSystemEntry> gpuSystems;
  std::shared_ptr<EffectMemory> graphicsMemory = std::make_shared<EffectMemory>(); // of gpuSystems, and the shares that the engine holds
  std::uint64_t gpuFrames = 0;         // so far; InstanceInfo::gpuFrame
  bool gpuRested = false;              // wayShare was 0 in an advance that no frame has seen yet
  void sweepGpuSystems(bool hold) noexcept;
  double frameDelta = 0;
  double realElapsed = 0, effectElapsed = 0, realFrameDelta = 0, timeScale = 1;
  // #144 stage 5: the clocks accumulate in exact ticks (Core/Source/Host/LbTicks.h); realElapsed and effectElapsed are their
  // grid doubles.
  std::uint64_t realTicks = 0, effectTicks = 0;
  // #290: with a time scale, the real ticks since the scale last changed and the effect ticks given out for them. Taking
  // differences of the rounded total, not rounding each frame, makes the effect time independent of the frames.
  double tickScale = 1;
  std::uint64_t scaledRealTicks = 0, scaledEffectTicks = 0;
  // #419: how much of the package's warm-up has run. The engine's times do not know of it: they are this much later here.
  std::uint64_t warmedTicks = 0;
  bool warmingUp = false; // the first advance of an effect with a warm-up: nothing goes to the game
  bool warmSteps = false; // the steps of the last advance are those of a warm-up
  bool warmWind = false;  // selfLinger holds the wind of a warm-up that the effect world has not taken yet
  // Nothing goes to the game, and the World Fields are the effect's own.
  auto quiet() const noexcept -> bool { return warmingUp || options.rehearsal; }
  // #630: a heavy warm-up goes on in the next advances. Until it ends, the engine's time does not count (heldTicks).
  std::uint64_t warmupStepWork = 0, heldTicks = 0;
  std::array<double, 16> warmOwner{}; // the owner of the start
  bool warmupGoesOn = false, warmupOver = false, warmupHides = false, keepSteps = false;
  auto warmupLeft() const noexcept -> bool { return !options.rehearsal && packageData.warmupTime > 0 && !warmupOver && warmedTicks < warmupTicks(); }
  auto engineTicks(std::uint64_t own) const noexcept -> std::uint64_t { return own - warmedTicks + heldTicks; }
  void readWarmupWork();
  // What the game sends while it goes on comes at its end, as with a warm-up in one advance.
  struct WaitingSignal final {
    NameId name{};
    std::array<double, 16> values{};
    std::size_t width = 0, port = 0;
  };
  std::vector<WaitingSignal> warmupSignals;
  auto warmupTicks() const noexcept -> std::uint64_t;
  // What `real` more ticks give. Counts nothing: an advance that is refused after this may be tried again.
  auto effectTicksFor(std::uint64_t real) const noexcept -> std::uint64_t {
    if (timeScale == 1) return real;
    if (timeScale == 0) return 0; // also a freeze: the total goes on after it
    const auto goesOn = tickScale == timeScale;
    const auto total = ticks::ticksFromSeconds(
        ticks::secondsFromTicks((goesOn ? scaledRealTicks : 0) + real) * timeScale);
    return total - (goesOn ? scaledEffectTicks : 0);
  }
  auto takeEffectTicks(std::uint64_t real) noexcept -> std::uint64_t {
    const auto taken = effectTicksFor(real);
    if (timeScale == 1 || timeScale == 0) return taken;
    if (tickScale != timeScale) {
      tickScale = timeScale;
      scaledRealTicks = scaledEffectTicks = 0;
    }
    scaledRealTicks += real;
    scaledEffectTicks += taken;
    return taken;
  }
  // #147: fixed-step clock (packageData.fixedStepRate != 0). The engine's time arrives in fixedInputTicks; the
  // simulation runs whole steps of effect time on its own clock (realTicks/effectTicks above), and fixedPendingTicks
  // holds the effect time not yet stepped (always less than one step after an advance, except when a step failed).
  std::uint64_t fixedInputTicks = 0, fixedPendingTicks = 0, fixedDroppedTicks = 0;
  double fixedInputDelta = 0;
  std::uint32_t fixedStepsLast = 0;
  bool fixedStarted = false;
  bool renderInterpolation = kLbRenderInterpolationDefault; // #250, see renderBlend below
  // #147: values an engine reads for its GPU programs, recorded after every fixed step of the last advance, so the
  // engine can dispatch each step with that step's inputs (burst triggers, spawn rate, Emitter Matrix).
  struct FixedStepValue final {
    std::array<std::uint8_t, 16> node{}, container{}; // container all zero: the root
    GeneratorInstanceId instance = 0;
    std::uint32_t step = 0;
    std::array<double, 4> values{};
    std::uint8_t width = 0;
  };
  std::vector<std::array<std::uint8_t, 16>> fixedStepWatches;
  std::vector<FixedStepValue> fixedStepValues;
  struct FixedStep final {
    double time = 0, delta = 0; // effect time at its end
    double wayShare = 1;
    std::size_t firstValue = 0; // of fixedStepValues, which has the steps in order
  };
  std::vector<FixedStep> fixedSteps;
  void recordFixedStep(double delta);
  // The World Fields and Point Sets that GPU programs of a scope read in a step (worldFieldGpuData). The last step reads those of now.
  // The lists keep their memory: stepFieldCount and stepFieldWords say what of them is used.
  struct StepFields final {
    std::array<std::uint8_t, 16> container{};
    GeneratorInstanceId instance = 0; // 0: the effect
    std::uint32_t step = 0;           // up to the next one of the scope
    std::vector<std::uint32_t> words;
  };
  static constexpr std::size_t kLbStepFieldWords = 16u << 20; // 64 MB; a step after them reads the ones before it
  std::vector<StepFields> stepFields;
  std::size_t stepFieldCount = 0, stepFieldWords = 0;
  void recordStepFields(std::uint32_t step);
  void clearFixedSteps() noexcept;
  // #250 render interpolation (LbSpawnableHostFixedStep.cpp): on by kLbRenderInterpolationDefault; renderBlend is the
  // alpha the render readers mix by (1 = read the current step), captureRenderPrevious runs before the last step.
  double renderBlend() const noexcept;
  void captureRenderPrevious() noexcept;
  void dropRenderPrevious() noexcept;
  // #213, #416 (docs/design/game-seed.md): gives a new instance its seed: the one typed on its group, else its own number
  // changed by the seed of the play it belongs to.
  void seedInstance(const TemplateState &state, InstanceInfo &instance, std::uint64_t spawnSeed);
  // #416: of the play: the root instance's seed and the truly random number; and what the particles of an instance get of them.
  void setSeeds(std::uint32_t seed, std::uint32_t trulyRandom) noexcept;
  void seedParticles(CpuParticleWorld &world, std::uint32_t instanceSeed) const noexcept {
    world.setInstanceSeed(instanceSeed, packageData.systemSeeds, trulyRandomSeed);
  }
  auto realTimeAt(double effectAt) const noexcept -> double {
    if (effectAt == effectElapsed) {
      return realElapsed; // the end of the frame: nearly every call
    }
    if (timeScale == 1) {
      // Taken in ticks, so the real time of an effect grid time is a grid time too.
      const auto behind = ticks::ticksFromGridSeconds(effectElapsed) - std::min(ticks::ticksFromGridSeconds(effectAt),
          ticks::ticksFromGridSeconds(effectElapsed));
      return ticks::secondsFromTicks(realTicks - std::min(behind, realTicks));
    }
    return timeScale > 0 ? std::max(0.0, realElapsed - (effectElapsed - effectAt) / timeScale) : realElapsed;
  }
  HostQualitySnapshot quality{};
  bool qualityPublished = false; // the root and every instance have it (setHostQuality)
  // #146: the project's default tier baked into the root render configuration ("defaultQualityTier"); used while the
  // game provides no tier (else High, compareHostQuality / Scalability).
  std::optional<HostQualityTier> packageDefaultTier;
  std::uint32_t trulyRandomSeed = 0; // #416: of this play, for the systems set to Truly Random
  std::uint32_t rootSeed = 0; // #213: the root instance's seed: the effect's own until the game sets one
  std::uint64_t nextToken = 1;
  std::uint64_t nextScopeTag = 1;
  std::uint64_t currentOwnerTag = 0;
  std::uint64_t debugGeneration = 0;
  // Flags stay together: one alone between 8-byte fields costs 8 bytes per host (#153).
  bool ownerCorrectionActive = false; // #283, see ownerCorrection
  bool originFixed = false;           // #144, see origin
  bool started = false;
  bool pendingPump = false;
  bool operationActive = false;
  bool retainForPool = false;
  Result failure = Result::Ok;
  // #290: the end of a signal or a Finish between advances. A full event queue leaves the work pending, as during
  // an advance: the game drains the events and the next advance finishes it. Any other error ends the effect.
  auto recordOperationResult(Result result) -> Result {
    if (result == Result::QueueRejected) {
      pendingPump = true;
    } else if (result != Result::Ok) {
      failure = result;
    }
    return result;
  }

  // #153: a package without child templates only ever queues the root's ForceTerminated, so its host event ring
  // stays small; the child game event ring is sized in initialize, only when a template has an output signal.
  static constexpr std::size_t kLbRootOnlyEventCapacity = 4;
  // #376: the queues and the lists of instances start with this many places and double. eventCapacity only says from how
  // many unread events on an advance asks the game to read.
  static constexpr std::size_t kLbQueueStart = 8;
  // #581: an endless chain was found in the running call, so nothing more starts in it: no group, no Signal, no Delay that is
  // due now. What already plays goes on.
  bool dropping = false;
  // False once `round` reached the most for a second time in a call, which only an error in Core can do.
  template <typename Round> auto goesOn(Round &round) noexcept -> bool {
    if (round < kLbMaxScheduledRounds) return true;
    if (dropping) return false;
    dropping = true;
    round = 0;
    return true;
  }
  void tellDropped(const TemplateState *state, const std::uint8_t node[16]) const noexcept;
  static constexpr std::size_t kLbMaxScheduledRounds = 65536; // #376, #290: far above what follows from each other at one time; an endless chain stops there
  Impl(std::shared_ptr<const host::EffectPlan> value, const SpawnableHostOptions &configuration)
      : plan(std::move(value)), packageData(plan->package()), options(configuration),
        events(packageData.templates.empty()
                   ? std::min(configuration.eventCapacity, kLbRootOnlyEventCapacity)
                   : std::min(configuration.eventCapacity, kLbQueueStart)) {}

  auto findTemplate(const std::uint8_t id[16]) noexcept -> TemplateState * {
    for (auto &state : templates) {
      if (spawnable_host_detail::sameId(state->data->containerId.data(), id)) {
        return state.get();
      }
    }
    return nullptr;
  }

  auto findInstance(TemplateState &state, GeneratorInstanceId id) noexcept
      -> InstanceInfo * {
    // #257: instances are appended as their pool hands out growing ids and removed in order, so the list is sorted:
    // a binary search keeps per-instance loops of a launcher with hundreds of live instances linear. The scan stays
    // as the fallback for an id the search does not find.
    const auto at = std::lower_bound(state.instances.begin(), state.instances.end(), id,
        [](const InstanceInfo &item, GeneratorInstanceId key) { return item.id < key; });
    if (at != state.instances.end() && at->id == id) return at;
    for (auto &instance : state.instances) {
      if (instance.id == id) {
        return &instance;
      }
    }
    return nullptr;
  }

  auto findScope(std::uint64_t tag, TemplateState *&state,
                 InstanceInfo *&instance) noexcept -> bool {
    if (!tag) {
      state = nullptr;
      instance = nullptr;
      return true;
    }
    // #376: tags only grow, as ids do, so each list is sorted by them too.
    for (auto &candidate : templates) {
      auto *at = candidate->instances.begin();
      auto *const end = candidate->instances.end();
      if (end - at > 8) {
        at = std::lower_bound(at, end, tag, [](const InstanceInfo &item, std::uint64_t key) { return item.scopeTag < key; });
      }
      while (at != end && at->scopeTag < tag) {
        ++at;
      }
      if (at != end && at->scopeTag == tag) {
        state = candidate.get();
        instance = at;
        return true;
      }
    }
    return false;
  }

  // SpawnableHost::instanceMatrix: where a running instance stands (LbSpawnableHostInputs.cpp).
  auto instanceMatrix(const std::uint8_t containerId[16], GeneratorInstanceId instanceId, double effectOut[16]) -> Result;

  // An instance leaves the list of its group.
  void removeInstance(TemplateState &state, GeneratorInstanceId id) noexcept {
    auto *const leaving = findInstance(state, id);
    if (!leaving) {
      return;
    }
    auto ownerState = static_cast<TemplateState *>(nullptr);
    auto owner = static_cast<InstanceInfo *>(nullptr);
    if (leaving->ownerTag && findScope(leaving->ownerTag, ownerState, owner)) {
      --owner->children;
    }
    tellGone(*leaving, instanceEnd);
    state.instances.erase(leaving);
  }

  // A game-facing port (signal values excluded). With value, a signal's value port, if any (#196).
  auto findPort(TemplateState &state, NameId name, NamedIoKind kind,
                ProgramGameIoPort &out, ProgramGameIoPort *value = nullptr) const noexcept -> bool {
    for (auto index = std::size_t{}; name && index < state.portNames.size(); ++index) {
      if (state.portNames[index] != name) continue;
      auto port = ProgramGameIoPort{};
      if (state.program.gameIoPort(index, port) && !port.signalValue &&
          port.kind == static_cast<std::uint8_t>(kind)) {
        out = port;
        if (value) {
          auto next = ProgramGameIoPort{};
          *value = state.program.gameIoPort(index + 1, next) && next.signalValue
                       ? next : ProgramGameIoPort{};
        }
        return true;
      }
    }
    return false;
  }

  // #196: the value of a child output signal (absolute for a World value); left empty when the instance is gone.
  void readChildSignalValue(TemplateState &state, GeneratorInstanceId instanceId, const ProgramGameIoPort &value,
                            NamedIoEvent &event) noexcept;
  // The value of an instance's port, absolute for a World value. False: the instance is gone.
  auto readChildPort(TemplateState &state, GeneratorInstanceId instanceId, const ProgramGameIoPort &port,
                     std::array<double, 16> &out) noexcept -> bool;

  // LbSpawnableHostSignalProperties.cpp (docs/design/game-api.md §8): null for a package without an Output Property or
  // without an Output Signal. The ring keeps it, so that no other host pays for it.
  auto signalProperties() const noexcept -> signal_properties::Store * { return childGameEvents.properties(); }
  void prepareSignalProperties();
  auto openInstanceProperties(TemplateState &state, GeneratorInstanceId instanceId) -> std::uint32_t;
  auto readSnapshot(std::uint32_t number) -> Result;
  auto closeSignalStep() -> Result;           // the end of a step: the values of its snapshots
  void releaseSignalProperties() noexcept;    // an advance begins: those of events that the game took

  void discardChildGameEvents(const SpawnableScope &scope) noexcept {
    childGameEvents.retain([&](const NamedIoEvent &event) {
      return scope.kind != SpawnableScopeKind::Effect &&
             !(event.identity.instanceId == scope.instanceId &&
               spawnable_host_detail::sameId(event.identity.containerId, scope.containerId));
    });
  }

  auto activeCount() const noexcept -> std::size_t {
    auto count = cpuParticles ? cpuParticles->activeCount() : std::size_t{};
    for (const auto &state : templates) {
      count += state->pool->activeCount();
    }
    return count;
  }
  // What an ending root waits for: activeCount without Direct Draw items, which end with their scope.
  auto drainCount() const noexcept -> std::size_t {
    auto count = cpuParticles ? cpuParticles->drainCount() : std::size_t{};
    for (const auto &state : templates) {
      count += state->pool->activeCount();
    }
    return count;
  }

  auto appendEvent(SpawnableHostEventKind kind,
                   const std::uint8_t container[16],
                   GeneratorInstanceId instance, double eventTime,
                   std::uint64_t seed,
                   const std::uint8_t *nodeId = nullptr,
                   GeneratorInstanceId parentInstance = 0) noexcept -> Result {
    if (!growing_ring::makeRoom(events, eventHead, eventCount)) { // #376: the game is asked to read at the next advance
      return Result::InsufficientWork;
    }

    statisticsDue = statisticsDue || kind != SpawnableHostEventKind::Signal;
    auto &event = events[(eventHead + eventCount) % events.size()];
    event = {};
    event.kind = kind;
    if (container) {
      std::memcpy(event.containerId, container, 16);
    }
    event.instanceId = instance;
    event.time = eventTime;
    event.seed = seed;
    if (nodeId) {
      std::memcpy(event.signalNodeId, nodeId, 16);
    }
    event.parentInstanceId = parentInstance;
    ++eventCount;
    return Result::Ok;
  }

  // #376: the game has not read eventCapacity events or more: it reads them before the next advance does anything. It is
  // asked once: a game that read, and whose answers caused as many again, goes on (else its effect would stand still).
  auto gameMustRead() noexcept -> bool {
    const auto many = eventCount >= options.eventCapacity || childGameEvents.count() >= options.eventCapacity ||
                      (gameIo && gameIo->queuedEvents() >= options.eventCapacity);
    const auto ask = many && !(askedToRead && readSinceAsked);
    askedToRead = ask;
    readSinceAsked = false;
    return ask;
  }
  bool askedToRead = false;
  bool readSinceAsked = false;
  double refusedSeconds = 0; // #647: what advanceBy was asked for when the game had to read first; the next one plays it too

  // The end of an instance is told also when the queue is full: the event then waits behind it.
  void appendLastEvent(SpawnableHostEventKind kind, const std::uint8_t container[16], GeneratorInstanceId instance,
                       double eventTime, std::uint64_t seed) noexcept {
    if (appendEvent(kind, container, instance, eventTime, seed) == Result::Ok) {
      return;
    }
    auto event = SpawnableHostEvent{};
    event.kind = kind;
    std::memcpy(event.containerId, container, 16);
    event.instanceId = instance;
    event.time = eventTime;
    event.seed = seed;
    try {
      pendingForceEvents.push_back(event);
    } catch (...) { // out of memory: the instance ends all the same
    }
  }

  auto appendForceEvent(const std::uint8_t container[16],
                        GeneratorInstanceId instance,
                        double eventTime) -> Result {
    auto event = SpawnableHostEvent{};
    event.kind = SpawnableHostEventKind::ForceTerminated;
    if (container) {
      std::memcpy(event.containerId, container, 16);
    }
    event.instanceId = instance;
    event.time = eventTime;
    if (eventCount < events.size()) {
      events[(eventHead + eventCount++) % events.size()] = event;
      return Result::Ok;
    }
    pendingForceEvents.push_back(event);
    return Result::Ok;
  }

  // port: the node's output port. #144 gives every output of a multi-output node (Break Vector lanes) its own
  // value, so a capture of a Break lane reads that port; a capture's sourceComponent is the port.
  auto readRoot(const std::uint8_t nodeId[16], double out[4],
                std::uint8_t &width, std::uint8_t port = 0) -> Result {
    return rootInstance->valueComponents(nodeId, out, width, port);
  }

  auto readChild(TemplateState &state, GeneratorInstanceId instance,
                 const std::uint8_t nodeId[16], double out[4],
                 std::uint8_t &width, std::uint8_t port = 0) -> Result {
    return state.pool->value(instance, nodeId, out, width, port);
  }

  auto readOwner(std::uint64_t ownerTag,
                 const std::uint8_t *requiredContainer,
                 const std::uint8_t nodeId[16], double out[4],
                 std::uint8_t &width, std::uint8_t port = 0) -> Result {
    auto state = static_cast<TemplateState *>(nullptr);
    auto instance = static_cast<InstanceInfo *>(nullptr);
    if (!findScope(ownerTag, state, instance)) {
      return Result::InvalidHandle;
    }
    if (!state) {
      if (requiredContainer) {
        return Result::InvalidBinary;
      }
      return readRoot(nodeId, out, width, port);
    }
    if (requiredContainer &&
        !spawnable_host_detail::sameId(requiredContainer,
                                       state->data->containerId.data())) {
      return Result::InvalidBinary;
    }
    return readChild(*state, instance->id, nodeId, out, width, port);
  }

  static auto sourcePort(const SpawnablePackageCapture &binding) -> std::uint8_t {
    return static_cast<std::uint8_t>(binding.sourceComponent);
  }

  auto appendCapture(std::vector<GeneratorCapture> &captures,
                     const SpawnablePackageCapture &binding,
                     const double value[4], std::uint8_t valueWidth) -> Result {
    // value: the source port binding.sourceComponent, already read (readOwner / readChild with that port).
    if (binding.width < 1 || binding.width > 4 || binding.width > valueWidth) {
      return Result::InvalidBinary;
    }
    if (captures.size() > 256 - binding.width) {
      return Result::InvalidBinary;
    }
    for (auto lane = 0u; lane < binding.width; ++lane) {
      auto capture = GeneratorCapture{};
      std::memcpy(capture.nodeId, binding.targetNodeId.data(), 16);
      capture.component = static_cast<std::uint8_t>(lane);
      capture.value = value[lane];
      captures.push_back(capture);
    }
    return Result::Ok;
  }

  auto appendParentCapture(std::vector<GeneratorCapture> &captures,
                           const SpawnablePackageCapture &binding,
                           std::uint64_t ownerTag) -> Result {
    auto values = std::array<double, 4>{};
    auto width = std::uint8_t{};
    auto result = readOwner(ownerTag,
                            binding.sourceContainerId
                                ? binding.sourceContainerId->data()
                                : nullptr,
                            binding.sourceNodeId.data(), values.data(), width,
                            sourcePort(binding));
    if (result != Result::Ok) {
      return result;
    }
    return appendCapture(captures, binding, values.data(), width);
  }

  auto initialize() -> Result;
  // A world of a scope's CPU particles (EffectPlan::scopes), with the program that all effects of the package share.
  auto createWorld(std::size_t scope, std::unique_ptr<CpuParticleWorld> &out) noexcept -> Result;
  void gatherSharedPointReads();
  static auto giveInputs(TemplateState &state) -> Result; // #384
  auto startRoot(double initialFrameDelta) -> Result;
  auto evaluateParent(double at) -> Result;
  auto enterRoot(double at, double delta) -> Result;
  // #369: one scope as a frame sees it: the effect's root (no template) or an instance. LbSpawnableHostScope.cpp.
  struct ScopeRef final {
    spawnable_host_detail::ScopeRecord &record;
    CpuParticleWorld *world;
    TemplateState *state = nullptr;
    InstanceInfo *instance = nullptr;
  };
  auto rootRef() noexcept -> ScopeRef { return {rootScope, cpuParticles.get()}; }
  static auto instanceRef(TemplateState &state, InstanceInfo &instance) noexcept -> ScopeRef {
    return {instance, instance.cpuParticles.get(), &state, &instance};
  }
  auto advanceScope(const ScopeRef &scope, double at) -> Result;
  auto cpuStep(const ScopeRef &scope, double at, double delta) noexcept -> spawnable_host_detail::CpuStep;
  auto stepWorld(const ScopeRef &scope, spawnable_host_detail::CpuStep &step) noexcept -> Result;
  auto enterInstance(const ScopeRef &scope, double at, spawnable_host_detail::CpuStep &step) -> Result;
  // The one automatic end: a scope with End when idle begins to end once nothing in it can still emit or signal.
  auto endScopeIfDone(const ScopeRef &scope, double at, bool &began) -> Result;
  auto endScope(const ScopeRef &scope, double at, bool &began) -> Result;
  static auto readLife(double seconds, std::uint8_t width, double start, const ValueNotePlace &place, const std::uint8_t *node,
                       double &life) -> Result;
  // #581: seconds that are below 0 or no number become 0, and `note` tells it about the node.
  static auto notBelowZero(double seconds, const ValueNotePlace &place, const std::uint8_t *node, const ValueNoteText &note) noexcept
      -> double;
  auto endIdleInstances(double at, bool &began) -> Result;
  auto pump(double at) -> Result;
  // #369: the package's value routes (LbSpawnableHostValueRoutes.cpp); null without any.
  struct ValueRoutes;
  struct ValueRoutesDelete final { void operator()(ValueRoutes *value) const noexcept; };
  std::unique_ptr<ValueRoutes, ValueRoutesDelete> valueRoutes;
  auto prepareValueRoutes() -> Result;
  auto signalValueLanes() noexcept -> double *; // where popSignalEvent writes
  auto passSignalValues(TemplateState &state, const GeneratorSignalEvent &signal, std::uint64_t ownerTag) -> Result;
  auto endSignalValues() noexcept -> void;
  auto passYoungestValues() -> Result;
  // For signalProperties(): which instance's Signal made another one, and what it gives its owner (ValueRoutes::Origin).
  void prepareOrigins(ValueRoutes &routes);
  auto hearsOrigin(const ValueRoutes &routes, const TemplateState &state) const noexcept -> bool;
  auto indexOf(const TemplateState &state) const noexcept -> std::size_t {
    auto index = std::size_t{};
    while (templates[index].get() != &state) ++index;
    return index;
  }
  auto readOrigin(std::uint32_t number) -> Result;
  auto incomingOrigin(const TemplateState &state) const noexcept -> std::uint32_t; // of the Signal the pump handles
  auto passOrigin(TemplateState &state, const GeneratorSignalEvent &signal, std::uint64_t ownerTag) -> Result;
  auto refreshOrigins() -> Result;
  void clearOrigins() noexcept;
  // Runs read while owner's graph (null: the root's) has what this instance gives, instead of the youngest one's values.
  using OriginRead = Result (*)(void *context);
  auto withOrigin(std::uint32_t origin, TemplateState *owner, GeneratorInstanceId id, OriginRead read, void *context) -> Result;
  auto writeScope(TemplateState *owner, InstanceInfo *instance, const std::uint8_t node[16], const double *value,
                  std::uint32_t width) -> Result;
  auto processPoolEvent(TemplateState &state, const GeneratorEvent &event,
                        double at) -> Result;
  auto publishNaturalDestroy(TemplateState &state, const InstanceInfo &instance,
                             double at, std::uint64_t seed) -> Result;
  auto dispatchOwnerSignal(std::uint64_t ownerTag,
                           const std::uint8_t nodeId[16], double at) -> Result;
  auto runInstanceSignal(TemplateState &state, InstanceInfo &instance, const std::uint8_t nodeId[16], double at) -> Result;
  auto spawnRoute(const CapturedRoute &captured, double at) -> Result;
  auto rehearseGroups(const std::uint8_t *owner, std::uint64_t ownerTag, double at) -> Result;
  auto dispatchScheduled(double at) -> Result;
  auto dispatchDelaysAtFrameEnd(const ScopeRef &scope, double at) -> Result;
  double frameEnd = -1; // of the frame that advanceFrames runs
  auto postponeLateWork(double at) -> Result;
  auto nextDeferredTime(double &out) -> Result;
  auto nextChildDeferredTime(double &out) -> Result;
  auto nextScheduledTime(double &out) -> Result;
  auto advanceFrameBoundary(double at) -> Result;
  auto endBoundary(double at) -> Result;
  auto advanceFrames(double at) -> Result;
  auto notifyOwnerDestroy(double at) -> Result;
  void pendingOfManyOwners(const std::vector<std::uint64_t> &owners, std::vector<OwnerNotice> &pending) const;
  // #290 (LbSpawnableHostFinish.cpp)
  auto beginFinish(double at, double seconds, bool requested) -> Result;
  void updateFinishState(double at) noexcept;
  auto publishFinishState(double at) -> Result;
  using GpuLifetime = std::optional<SpawnablePackageGpuLifetime>;
  auto rootGpuLifetime() const noexcept -> GpuLifetime;
  auto gpuEnd(const SpawnablePackageGpuLifetime &life, double emissionEnd) const noexcept -> double;
  auto waitsForGpu(const GpuLifetime &life, double emissionEnd) const noexcept -> bool;
  auto dropRemainingWork() -> Result;
  void dropInstances(double at) noexcept;
  auto isWithin(std::uint64_t scopeTag, const spawnable_host_detail::ScopeRecord &scope) noexcept -> bool;
  static auto deliverSignal(const spawnable_host_detail::SignalInputCallbackContext &context, double effectTime,
                            std::uint64_t ownerTag) noexcept -> Result;
  static auto enterSignal(void *context, GeneratorInstanceId id) noexcept -> Result;
  auto findSignalValueInputs() -> Result;
  auto readSignalValues(TemplateState &state, std::uint64_t ownerTag) -> Result;
  auto connectSignal(spawnable_host_detail::SignalInputCallbackContext &callback, TemplateState &target) noexcept -> void;
  struct SignalTarget final { // what enterSignal needs of one delivery
    Impl &host;
    TemplateState &state;
  };
  auto childrenKeep(const spawnable_host_detail::ScopeRecord &scope) noexcept -> bool;
  auto beginAutoEnd(double at) -> Result;
  // #264: record the instance's CPU advance (run later with its template's others), run one now, run them all.
  auto deferCpuStep(TemplateState &state, InstanceInfo &instance, double at, double frameDelta, bool emitting,
                    const HostQualitySnapshot &stepQuality) -> Result;
  auto flushCpuStep(InstanceInfo &instance) noexcept -> Result;
  auto runCpuStepNow(TemplateState &state, PendingCpuStep &step) noexcept -> Result;
  auto runCpuGroup() -> Result;
  auto advanceInstances(double at) -> Result;
  auto advanceInstanceLoop(double at) -> Result;
  void beginCpuGroupFrame() noexcept;
  void endCpuGroupFrame() noexcept;
  // #194: the one definition of a lifetime-less scope. A scope (the root: container null; or a template's instance)
  // whose particle programs are all Direct Draw items (or that has none, like Direct Ribbons of a Point Set topology)
  // and which has no Spawnable or Effect node template of its own has nothing that ends by itself: End automatically
  // when idle never ends it, it stays until stopped. GPU particles have lifetimes, so a scope with GPU containers
  // is never lifetime-less. Waiting Signals and Field publishing are checked as before.
  // A scope that draws nothing (only Signals and values, #369) is not lifetime-less: it is over once it is idle.
  auto lifetimeless(const ScopeRef &scope) const -> bool;
  bool rootDraws = false; // the root has a renderer (its render configuration lists it) or gives post process values
  using RetirementCursor = spawnable_host_detail::RetirementCursor;
  using FinishCursor = spawnable_host_detail::FinishCursor;
  auto finishIfQuiescent() -> Result;
  auto finishIfQuiescent(FinishCursor &cursor, bool &nestedFinish) -> Result;
  auto finishRetiredInstances(RetirementCursor &cursor) -> Result;
  auto timesOf(const InstanceInfo &instance, double at) const noexcept -> GeneratorPool::InstanceFrame;
  auto finishRetiredInstance(TemplateState &state, const InstanceInfo &instance,
                             RetirementCursor &cursor) -> Result;
  auto applyCaptures(
      TemplateState &state, GeneratorInstanceId id,
      const std::optional<std::vector<SpawnablePackageCapture>> &inputs,
      bool live, std::uint64_t ownerTag) -> Result;
  auto pumpNeeded() -> bool;
  auto readCaptures(const std::vector<SpawnablePackageCapture> &inputs, std::uint64_t ownerTag) -> Result;
  static void prepareLiveInputs(TemplateState &state);
  auto readLiveInputs(TemplateState &state, std::uint64_t ownerTag) -> Result;
  auto forceTerminate(const SpawnableScope &scope) -> Result;
  auto applyAuthoredForce() -> Result;
};
} // namespace liberafx
