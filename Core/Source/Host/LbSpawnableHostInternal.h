#pragma once

#include "LbCostTiming.h"
#include "../Topology/LbCpuTopologyContinuationInternal.h"
#include "../Fields/LbWorldField.h"
#include "liberafx/engine/Host/LbBuiltinSignals.h"
#include "liberafx/engine/Host/LbEffectLifecycle.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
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
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace liberafx {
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
  // EffectWorld and private CPU playback admission, plus the explicitly
  // guarded strict input methods. Not a general Host or renderer lock.
  std::atomic<ExecutionReservation> executionReservation{ExecutionReservation::None};
  struct DirectReservation final {
    std::atomic<ExecutionReservation> &reservation;
    bool acquired = false;
    bool ownsReservation = false;
    explicit DirectReservation(std::atomic<ExecutionReservation> &value, bool enabled = true) noexcept : reservation(value) {
      if (!enabled) {
        acquired = true;
        return;
      }
      auto expected = ExecutionReservation::None;
      acquired = reservation.compare_exchange_strong(expected, ExecutionReservation::DirectAdvance,
          std::memory_order_acq_rel, std::memory_order_acquire);
      ownsReservation = acquired;
    }
    DirectReservation(const DirectReservation &) = delete;
    DirectReservation &operator=(const DirectReservation &) = delete;
    ~DirectReservation() {
      if (ownsReservation) {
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
  struct InstanceInfo final : spawnable_host_detail::ScopeRecord {
    GeneratorInstanceId id = 0;
    GuardedCpuWorld cpuParticles;
    std::uint64_t retirementSeed = 0;
    bool executionDebugAttached = false;
    double realStart = 0;
    // #264: the advance pass that last evaluated this instance (Impl::evaluationPass), so each pass evaluates an
    // instance once without searching the ones already done.
    std::uint64_t evaluatedPass = 0;
  };
  struct TemplateState final {
    const SpawnablePackageTemplate *data = nullptr;
    std::uint8_t depth = 1;
    Program program;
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
    std::vector<InstanceInfo> instances;
    std::vector<std::unique_ptr<CpuParticleWorld>> idleCpuWorlds;
    // #153: CPU worlds this prepared host made for the template (idle or in use). Preparation makes a few; a spawn
    // that finds none idle makes kLbIdleWorldGrowth more, up to maxActivePerTemplate.
    std::size_t preparedCpuWorlds = 0;
    std::size_t madeCpuWorlds = 0; // #257: worlds made by spawns of a host that is not prepared (the bank holds them all)
    struct ParameterOverride final {
      std::array<std::uint8_t, 16> nodeId{};
      std::uint32_t inputSlot = 0;
      std::uint32_t component = 0;
      bool isInt32 = false;
      std::int32_t intValue = 0;
      double floatValue = 0;
    };
    std::vector<ParameterOverride> parameterOverrides;
    spawnable_host_detail::CurveStore curveOverrides;
    // #231 (docs/design/quality-lod.md §8.1): bit t = the Spawnable Group is stopped at quality tier t; qualityStopped:
    // stopped since the last advance boundary (its instances were ended, spawns are dropped and counted).
    std::uint8_t stoppedTiers = 0;
    bool qualityStopped = false;
    std::uint64_t qualitySkippedSpawns = 0;
    // #290: a Destroy or a Signal of its instances is wired in the owner's graph, so they can start something there.
    bool leadsOn = false;
  };
  // #231: a row set to Stop, read from the root render configuration ("simulationStops").
  struct QualityStop final {
    std::uint8_t kind = 0; // 0 Spawnable Group, 1 CPU Particle, 2 GPU Particle
    bool root = true;      // CPU / GPU: a system of the root scope (else of `container`)
    std::array<std::uint8_t, 16> container{};
    std::array<std::uint8_t, 16> system{};
    std::uint8_t tiers = 0; // bit t = stopped at tier t
  };
  std::vector<QualityStop> qualityStops;
  // Reads "simulationStops" (InvalidBinary when malformed or naming an unknown group) and configures the templates
  // and the CPU worlds that exist (LbSpawnableHostQualityStops.cpp).
  auto loadQualityStops(const json::Value &root) -> Result;
  // The CPU Particle Stops of one scope's world (container null: the root's).
  auto configureCpuStops(CpuParticleWorld &world, const std::uint8_t *container) noexcept -> Result;
  // The tier Stop rows follow: the host's (the game's, else the package default), else High.
  auto qualityStopTier() const noexcept -> std::uint32_t;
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
  auto loadBudget(const json::Value &root) -> Result;
  // #289 (instance-tags-and-time.md): the package's game tags, the instance's set (package first, then the creation
  // tags), hidden / frozen by the game, the Stop Signal already sent, and the effect world that advanced the host.
  std::vector<std::string> packageGameTags, gameTags;
  bool gameHidden = false, gameFrozen = false;
  std::string stopSignalSent;
  EffectWorld *effectWorld = nullptr;
  auto loadGameTags(const json::Value &root) -> Result;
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
  struct RetiredCpuEvent final {
    std::array<std::uint8_t, 16> containerId{};
    GeneratorInstanceId instanceId = 0;
    CpuParticleEvent event{};
  };
  struct TopologyStream final {
    SpawnableDebugTarget target{};
    std::array<std::uint8_t, 16> system{};
  };
  struct TopologyCoordinatorEntry final {
    SpawnableDebugTarget target{};
    std::array<std::uint8_t, 16> system{};
    std::uint64_t serial = 0;
    bool captureStarted = false;
    bool releaseRequested = false;
  };

  spawnable_host_detail::CurveStore rootCurveOverrides;
  // #153: one immutable package shared by every host of a prepared pool (a copy per host cost its full size).
  std::shared_ptr<const SpawnablePackage> sharedPackage;
  const SpawnablePackage &packageData;
  SpawnableHostOptions options;
  std::vector<CustomNodeDescriptor> projectDescriptors;
  bool executionDebugAttached = false;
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
  // (options.valuedSignalFiringsPerFrame) and the firings it rejected since the host started (statistics).
  std::uint32_t valuedSignalFirings = 0;
  std::uint64_t valuedSignalRejects = 0;
  mutable std::vector<std::pair<std::uint64_t, const InstanceInfo *>> captureOwners;
  mutable std::vector<double> captureScopeTimes;
  CpuParticleWorld::FieldTruncations retiredTruncations{};
  EngineStatistics engineStatistics{};
  std::array<std::uint64_t, static_cast<std::size_t>(StatisticsCounter::Count)> engineCounts{};
  std::uint64_t advanceCount = 0, advanceLastNs = 0, advanceMaxNs = 0, advanceTotalNs = 0;
  void resetStatistics() noexcept;
  // #145: drops what the last user handed the host (LbSpawnableHostPool.cpp).
  Result resetUserInputsForPoolReuse() noexcept;
  std::vector<SpawnContextEntry> spawnContexts;
  std::vector<SignalInputContext> signalInputs;
  std::vector<CustomNodeDescriptor> parentDescriptors;
  std::vector<CustomNodeBinding> parentBindings;
  Program parentProgram;
  spawnable_host_detail::AlignedBuffer rootWork;
  spawnable_host_detail::AlignedBuffer rootDefaults;
  std::optional<Instance> rootInstance;
  std::unique_ptr<CpuParticleWorld> cpuParticles;
  CpuParticleWorld *activeCpuParticles = nullptr;
  // #103 Engine Mesh Point Sets: every CPU world of this host reads this slot (usePointSetMeshes).
  std::shared_ptr<const PointSetMeshes> pointSetMeshes = std::make_shared<PointSetMeshes>();
  std::unique_ptr<NamedIo> gameIo;
  std::optional<EffectLifecycle> lifecycle;
  std::vector<NamedIoPort> gameIoPorts;
  std::vector<SpawnableHostEvent> events;
  std::size_t eventHead = 0;
  std::size_t eventCount = 0;
  std::vector<SpawnableHostEvent> pendingForceEvents;
  std::size_t pendingForceEventHead = 0;
  std::vector<NamedIoEvent> childGameEvents;
  std::size_t childGameHead = 0;
  std::size_t childGameCount = 0;
  std::vector<OwnerNotice> ownerNotices;
  // #153: per-frame scratch of evaluateFrame and notifyOwnerDestroy (ScratchLease).
  spawnable_host_detail::ScratchVector<OwnerNotice> scratchPending;
  std::uint64_t evaluationPass = 0; // #264: InstanceInfo::evaluatedPass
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
  std::vector<RetiredCpuEvent> retiredCpuEvents;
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
  auto loadOwnerDrawRows(const std::vector<std::uint8_t> &renderConfiguration) -> Result;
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
  // O is rounded to binary32, so the world identity T(-O) an unconnected placement reads is exact in float and
  // an engine adding O back in double lands on the world origin bit for bit.
  auto fixOrigin() noexcept -> Result {
    if (originFixed) return Result::Ok;
    originFixed = true;
    for (auto &axis : origin) axis = static_cast<double>(static_cast<float>(axis));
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
  // World Field frame for a host advanced on its own (only itself in it).
  std::unique_ptr<world_field::Frame> selfFieldFrame;
  // Its own lingering wind (§4.6), so Linger also works in the preview.
  std::unique_ptr<world_field::LingerGrid> selfLinger;
  // W6-3: GPU particle systems as Field sources. The engine reduces each system on the
  // GPU and hands the representative points (effect space) back a few frames late.
  struct GpuFieldSource {
    std::uint32_t source = 0;
    std::vector<std::string> tags;
    std::vector<double> points;
    std::vector<std::uint64_t> ids;
    std::array<double, 16> drawMatrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // simulation -> effect world
    bool collected = false; // a Collect Libera Particles definition took it in the last bind
  };
  std::vector<std::unique_ptr<GpuFieldSource>> gpuFieldSources;
  // Fluid Field (field-kinds.md §7.1): a tagged engine fluid's coarse grid, already in effect world.
  struct FluidFieldSource {
    std::uint32_t source = 0;
    std::shared_ptr<world_field::Fluid> fluid;
    // #144 stage 5: the grid as the engine gave it (effect space) and the Field offset `fluid` was shifted by.
    world_field::Matrix effectToGrid = world_field::kLbIdentity;
    std::array<double, 3> shiftedBy{};
    bool collected = false; // a Collect Libera Fluids definition took it in the last bind
  };
  std::vector<std::unique_ptr<FluidFieldSource>> fluidFieldSources;
  // Particle Field (field-kinds.md §10.6): a GPU particle system's gathered grid for one Field table row.
  struct ParticleFieldSource {
    std::uint32_t source = 0;
    std::shared_ptr<world_field::ParticleGrid> grid;
    bool collected = false; // a Particle Field definition took it in the last bind
  };
  std::vector<std::unique_ptr<ParticleFieldSource>> particleFieldSources;
  double frameDelta = 0;
  double realElapsed = 0, effectElapsed = 0, realFrameDelta = 0, timeScale = 1;
  // #144 stage 5: the clocks accumulate in exact ticks (Core/Source/Host/LbTicks.h); realElapsed and effectElapsed are their
  // grid doubles.
  std::uint64_t realTicks = 0, effectTicks = 0;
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
  std::vector<double> fixedStepTimes; // effect time at the end of each step of the last advance
  void recordFixedStepValues(std::uint32_t step);
  // #250 render interpolation (LbSpawnableHostFixedStep.cpp): on by kLbRenderInterpolationDefault; renderBlend is the
  // alpha the render readers mix by (1 = read the current step), captureRenderPrevious runs before the last step.
  double renderBlend() const noexcept;
  void captureRenderPrevious() noexcept;
  void dropRenderPrevious() noexcept;
  // #213 (docs/design/shared-random.md): the root instance's seed as the game set it (0 until then). The effect's
  // Fixed Seed replaces every instance's seed.
  auto rootInstanceSeed() const noexcept -> std::uint32_t { return packageData.fixedSeed.value_or(rootSeed); }
  auto spawnInstanceSeed(std::uint64_t spawnSeed) const noexcept -> std::uint32_t
  {
    return packageData.fixedSeed.value_or(math::instanceSeedOf(spawnSeed));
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
  // #146: the project's default tier baked into the root render configuration ("defaultQualityTier"); used while the
  // game provides no tier (else High, compareHostQuality / Scalability).
  std::optional<HostQualityTier> packageDefaultTier;
  std::uint32_t rootSeed = 0; // #213, see rootInstanceSeed
  std::uint64_t nextToken = 1;
  std::uint64_t nextScopeTag = 1;
  std::uint64_t currentOwnerTag = 0;
  std::uint64_t debugGeneration = 0;
  std::uint64_t topologyEpoch = 1;
  std::uint64_t topologyCaptureSequence = 0;
  std::uint64_t topologyCaptureToken = 0;
  std::uint64_t topologyCaptureCoordinator = 0;
  std::uint64_t topologyCoordinatorSequence = 0;
  SpawnableDebugTarget topologyCaptureTarget{};
  std::array<std::uint8_t, 16> topologyCaptureSystem{};
  std::vector<TopologyStream> topologyStreams;
  std::vector<TopologyCoordinatorEntry> topologyCoordinators;
  // Strict-mode storage for scheduler value cursors. This alone does not
  // authorize suspension or retry after a phase with partial side effects.
  std::unique_ptr<topology::detail::CpuTopologyContinuation> topologyContinuation;
  std::size_t topologyStreamCount = 0;
  // Flags stay together: one alone between 8-byte fields costs 8 bytes per host (#153).
  bool ownerCorrectionActive = false; // #283, see ownerCorrection
  bool originFixed = false;           // #144, see origin
  bool started = false;
  bool pendingPump = false;
  bool operationActive = false;
  // A coordinator-required topology journal was reset: its output is no longer trusted.
  bool topologyOutputQuarantined = false;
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

  auto topologyOutputStatus() const noexcept -> Result {
    if (topologyOutputQuarantined) {
      return failure == Result::Ok ? Result::NotReady : failure;
    }
    return Result::Ok;
  }

  // Strict capture is a transaction: inputs cannot change between snapshot
  // and commit. This is not a scheduler pause or a synchronization lock.
  auto strictTopologyMutationBlocked() const noexcept -> bool {
    return options.cpuTopologyRequireCoordinator &&
           (operationActive || topologyCaptureToken != 0);
  }

  void invalidateTopologyEpoch() noexcept {
    if (!options.cpuTopologyJournal) {
      return;
    }
    if (topologyEpoch == std::numeric_limits<std::uint64_t>::max()) {
      failure = Result::CounterOverflow;
      return;
    }
    ++topologyEpoch;
    topologyStreamCount = 0;
  }

  auto topologyCaptureBlocksExecution() noexcept -> bool {
    if (!topologyCaptureToken) {
      return false;
    }
    if (failure != Result::Ok) {
      clearTopologyCapture();
      return false;
    }
    return true;
  }

  void clearTopologyCapture() noexcept {
    topologyCaptureToken = 0;
    topologyCaptureCoordinator = 0;
    topologyCaptureTarget = {};
    topologyCaptureSystem = {};
  }

  void clearTopologyCoordinators() noexcept {
    for (auto &entry : topologyCoordinators) {
      entry = {};
    }
  }

  auto hasTopologyStream(const SpawnableDebugTarget &target,
                         const std::uint8_t systemId[16]) const noexcept -> bool {
    for (auto index = std::size_t{}; index < topologyStreamCount; ++index) {
      const auto &stream = topologyStreams[index];
      if (stream.target.hostGeneration == target.hostGeneration &&
          stream.target.scope.kind == target.scope.kind &&
          stream.target.scope.instanceId == target.scope.instanceId &&
          spawnable_host_detail::sameId(stream.target.scope.containerId, target.scope.containerId) &&
          spawnable_host_detail::sameId(stream.system.data(), systemId)) {
        return true;
      }
    }
    return false;
  }

  // #153: a package without child templates only ever queues the root's ForceTerminated, so its host event ring
  // stays small; the child game event ring is sized in initialize, only when a template has an output signal.
  static constexpr std::size_t kLbRootOnlyEventCapacity = 4;
  Impl(std::shared_ptr<const SpawnablePackage> value, const SpawnableHostOptions &configuration)
      : sharedPackage(std::move(value)), packageData(*sharedPackage), options(configuration),
        events(sharedPackage->templates.empty()
                   ? std::min(configuration.eventCapacity, kLbRootOnlyEventCapacity)
                   : configuration.eventCapacity) {}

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
    if (at != state.instances.end() && at->id == id) return &*at;
    for (auto &instance : state.instances) {
      if (instance.id == id) {
        return &instance;
      }
    }
    return nullptr;
  }

  auto findTopologyCoordinator(const SpawnableDebugTarget &target,
      const std::uint8_t systemId[16], CpuTopologyCoordinator coordinator) noexcept
      -> TopologyCoordinatorEntry * {
    if (!coordinator.serial || coordinator.hostGeneration != target.hostGeneration ||
        target.hostGeneration != debugGeneration) {
      return nullptr;
    }
    for (auto &entry : topologyCoordinators) {
      if (!entry.releaseRequested && entry.serial == coordinator.serial &&
          entry.target.hostGeneration == target.hostGeneration &&
          entry.target.scope.kind == target.scope.kind &&
          entry.target.scope.instanceId == target.scope.instanceId &&
          spawnable_host_detail::sameId(entry.target.scope.containerId, target.scope.containerId) &&
          spawnable_host_detail::sameId(entry.system.data(), systemId)) {
        return &entry;
      }
    }
    return nullptr;
  }

  auto topologyCoordinatorMatches(const SpawnableDebugTarget &target,
      const std::uint8_t systemId[16], CpuTopologyCoordinator coordinator) noexcept -> bool {
    if (!options.cpuTopologyRequireCoordinator) {
      return !coordinator.hostGeneration && !coordinator.serial;
    }
    return findTopologyCoordinator(target, systemId, coordinator) != nullptr;
  }

  void reclaimRetiredTopologyCoordinators() noexcept {
    for (auto &entry : topologyCoordinators) {
      if (!entry.serial) {
        continue;
      }
      if (entry.releaseRequested && !entry.captureStarted) {
        entry = {};
        continue;
      }
      auto live = entry.target.hostGeneration == debugGeneration && !rootScope.stopped && !rootScope.forced;
      if (live && entry.target.scope.kind == SpawnableScopeKind::Effect) {
        live = !rootScope.finished && static_cast<bool>(cpuParticles);
      } else if (live) {
        auto state = findTemplate(entry.target.scope.containerId);
        auto instance = state ? findInstance(*state, entry.target.scope.instanceId) : nullptr;
        live = instance && static_cast<bool>(instance->cpuParticles);
      }
      if (!live) {
        entry = {};
      }
    }
  }

  auto findScope(std::uint64_t tag, TemplateState *&state,
                 InstanceInfo *&instance) noexcept -> bool {
    if (!tag) {
      state = nullptr;
      instance = nullptr;
      return true;
    }
    for (auto &candidate : templates) {
      for (auto &item : candidate->instances) {
        if (item.scopeTag == tag) {
          state = candidate.get();
          instance = &item;
          return true;
        }
      }
    }
    return false;
  }

  // A game-facing port (signal values excluded). With value, a signal's value port, if any (#196).
  auto findPort(TemplateState &state, const char *name, NamedIoKind kind,
                ProgramGameIoPort &out, ProgramGameIoPort *value = nullptr) const noexcept -> bool {
    if (!name) {
      return false;
    }
    auto length = std::size_t{};
    while (length <= 128 && name[length]) {
      ++length;
    }
    if (!length || length > 128) {
      return false;
    }
    for (auto index = std::size_t{}; index < state.program.gameIoPortCount();
         ++index) {
      auto port = ProgramGameIoPort{};
      if (state.program.gameIoPort(index, port) && !port.signalValue &&
          port.kind == static_cast<std::uint8_t>(kind) &&
          std::strcmp(port.name, name) == 0) {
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

  void discardChildGameEvents(const SpawnableScope &scope) noexcept {
    auto retained = std::size_t{};
    for (auto index = std::size_t{}; index < childGameCount; ++index) {
      const auto event =
          childGameEvents[(childGameHead + index) % childGameEvents.size()];
      if (scope.kind == SpawnableScopeKind::Effect ||
          (event.identity.instanceId == scope.instanceId &&
           spawnable_host_detail::sameId(event.identity.containerId,
                                         scope.containerId))) {
        continue;
      }
      childGameEvents[(childGameHead + retained++) % childGameEvents.size()] =
          event;
    }
    childGameCount = retained;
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
    if (eventCount == events.size()) {
      return Result::QueueRejected;
    }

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
  auto topologyJournalWorld(const SpawnableDebugTarget &target,
                            const std::uint8_t systemId[16],
                            CpuParticleWorld *&world,
                            std::size_t &pending) noexcept -> Result;
  auto topologyCapturedWorld(const SpawnableDebugTarget &target,
                             const std::uint8_t systemId[16],
                             CpuTopologyCoordinator coordinator, std::uint64_t token,
                             CpuParticleWorld *&world) noexcept -> Result;
  using StartBoundaryPhase = topology::detail::CpuTopologyContinuation::StartBoundaryPhase;
  auto startRootBoundary(StartBoundaryPhase &phase) -> Result;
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
  auto endScopeIfIdle(const ScopeRef &scope, double at, bool &began) -> Result;
  auto pump(double at) -> Result;
  auto processPoolEvent(TemplateState &state, const GeneratorEvent &event,
                        double at) -> Result;
  auto publishNaturalDestroy(TemplateState &state, const InstanceInfo &instance,
                             double at, std::uint64_t seed) -> Result;
  auto dispatchOwnerSignal(std::uint64_t ownerTag,
                           const std::uint8_t nodeId[16], double at) -> Result;
  auto spawnRoute(const CapturedRoute &captured, double at) -> Result;
  auto dispatchScheduled(double at) -> Result;
  auto nextDeferredTime(double &out) -> Result;
  auto nextChildDeferredTime(double &out) -> Result;
  auto nextScheduledTime(double &out) -> Result;
  using AdvanceBoundaryPhase = topology::detail::CpuTopologyContinuation::AdvanceBoundaryPhase;
  using AdvanceFramesCursor = topology::detail::CpuTopologyContinuation::AdvanceFramesCursor;
  using AdvanceParentPhase = topology::detail::CpuTopologyContinuation::AdvanceParentPhase;
  auto advanceFrameBoundary(double at, AdvanceBoundaryPhase &phase) -> Result;
  auto advanceFrames(double at) -> Result;
  auto advanceStrictDriver() -> Result;
  auto notifyOwnerDestroy(double at) -> Result;
  // #290 (LbSpawnableHostFinish.cpp)
  auto beginFinish(double at, double seconds, bool requested) -> Result;
  void updateFinishState(double at) noexcept;
  auto publishFinishState(double at) -> Result;
  auto rootGpuEnd() const noexcept -> double;
  auto waitsForRootGpu() const noexcept -> bool;
  auto dropRemainingWork() -> Result;
  void dropInstances(double at) noexcept;
  auto instanceLeadsOn() const noexcept -> bool;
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
  // (gpuContainersJson, a JSON array) is never lifetime-less. Waiting Signals and Field publishing are checked as before.
  auto lifetimeless(const CpuParticleWorld *cpu, const std::array<std::uint8_t, 16> *container,
                    const std::vector<std::uint8_t> &gpuContainersJson) const -> bool;
  using RetirementCursor = topology::detail::CpuTopologyContinuation::RetirementCursor;
  using FinishCursor = topology::detail::CpuTopologyContinuation::FinishCursor;
  auto finishIfQuiescent() -> Result;
  auto finishIfQuiescent(FinishCursor &cursor, bool &nestedFinish) -> Result;
  auto finishRetiredInstances(RetirementCursor &cursor) -> Result;
  auto finishRetiredInstance(TemplateState &state, const InstanceInfo &instance,
                             bool &finalized) -> Result;
  auto preserveCpuEvents(TemplateState &state,
                         InstanceInfo &instance) -> Result;
  auto applyCaptures(
      TemplateState &state, GeneratorInstanceId id,
      const std::optional<std::vector<SpawnablePackageCapture>> &inputs,
      bool live, std::uint64_t ownerTag) -> Result;
  auto pumpNeeded() -> bool;
  auto readCaptures(const std::vector<SpawnablePackageCapture> &inputs, std::uint64_t ownerTag) -> Result;
  auto forceTerminate(const SpawnableScope &scope) -> Result;
  auto applyAuthoredForce() -> Result;
};
} // namespace liberafx
