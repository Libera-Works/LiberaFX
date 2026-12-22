// #264 (docs/design/cpu-particle-speed.md, "Instance groups"): the CPU particle worlds of one Spawnable template's
// instances advance together. The instance loop (SpawnableHost::Impl::advanceTemplates) records each instance's
// advance where it used to run it, with that moment's time, frame delta, emitting flag and quality, and runs the
// template's recorded advances after its last instance: on the game's threads (#251) when they have enough particles,
// a run of whole worlds per task. A world's advance reads only its own instance, so the order does not change a bit.
// Anything in between that needs one of those worlds (an instance ended or destroyed by a pump, a read) advances that
// one first (flushCpuStep); GuardedCpuWorld stops test builds that miss such a place.
#include "LbSpawnableHostInternal.h"
#include "../Particles/LbCpuParticleParallel.h"
#include "LbPhaseTimers.h"

#include <algorithm>
#include <atomic>
#include <new>
#include <thread>

namespace liberafx {
using namespace spawnable_host_detail;

namespace {
// The frame's most telling reason (cpuGroupFallbackName): a project custom node first, then phase timers, one thread,
// too few particles, the game's threads, nothing run.
auto groupRank(CpuGroupFallback value) noexcept -> int {
  switch (value) {
  case CpuGroupFallback::ProjectCustomNode: return 6;
  case CpuGroupFallback::PhaseTimers: return 5;
  case CpuGroupFallback::OneThread: return 4;
  case CpuGroupFallback::Small: return 3;
  case CpuGroupFallback::None: return 2;
  case CpuGroupFallback::Disabled: return 1;
  default: return 0;
  }
}

// #384: which of the group's working columns a task uses. At most `count` tasks run at once (Threads::lanes), so a task
// finds a free one at once; a parallel-for that runs more makes the others wait their turn.
class WorkerSlots final {
public:
  explicit WorkerSlots(std::uint32_t count) noexcept : free_(count >= 32 ? ~0u : (1u << count) - 1u) {}
  auto take() noexcept -> std::uint32_t {
    for (auto free = free_.load(std::memory_order_relaxed);;) {
      if (free == 0) {
        std::this_thread::yield();
        free = free_.load(std::memory_order_relaxed);
        continue;
      }
      auto index = 0u;
      while ((free >> index & 1u) == 0) ++index;
      if (free_.compare_exchange_weak(free, free & ~(1u << index), std::memory_order_acquire, std::memory_order_relaxed)) return index;
    }
  }
  void give(std::uint32_t index) noexcept { free_.fetch_or(1u << index, std::memory_order_release); }

private:
  std::atomic<std::uint32_t> free_;
};

struct GroupRun final {
  const std::uint32_t *chunks = nullptr; // chunk c runs steps [chunks[c], chunks[c + 1])
  Instance *const *roots = nullptr;
};
} // namespace

void SpawnableHost::Impl::beginCpuGroupFrame() noexcept {
  cpuGroupFrame = {};
  cpuGroupFrame.fallback = options.instanceGroups ? CpuGroupFallback::NotRun : CpuGroupFallback::Disabled;
}

void SpawnableHost::Impl::endCpuGroupFrame() noexcept {
  // An advance that ran no group (no instances, or a fixed step with no step this frame) keeps the last one's.
  if (cpuGroupFrame.fallback == CpuGroupFallback::NotRun && cpuGroupPath.fallback != CpuGroupFallback::Disabled) return;
  cpuGroupPath.fallback = cpuGroupFrame.fallback;
  cpuGroupPath.node = cpuGroupFrame.node;
  cpuGroupPath.worlds = cpuGroupFrame.worlds;
  cpuGroupPath.lanes = cpuGroupFrame.lanes;
}

auto SpawnableHost::Impl::deferCpuStep(TemplateState &state, InstanceInfo &instance, double at, double stepDelta,
                                       bool emitting, const HostQualitySnapshot &stepQuality) -> Result {
  auto *world = instance.cpuParticles.raw();
  if (!world) return Result::Ok;
  if (pendingCpuTemplate && pendingCpuTemplate != &state) {
    // Not expected (each template's loop runs its group), but never mix two templates' worlds.
    if (const auto result = runCpuGroup(); result != Result::Ok) return result;
  }
  auto step = PendingCpuStep{instance.id, world, at, stepDelta, emitting, false, stepQuality, instance.scopeTag,
                             world->activeCount(), Result::Ok};
  auto recorded = options.instanceGroups;
  if (recorded) {
    try {
      if (pendingCpuSteps.capacity() == pendingCpuSteps.size())
        pendingCpuSteps.reserve(std::max<std::size_t>(64, std::max(state.instances.size(), pendingCpuSteps.size() * 2)));
      pendingCpuSteps.push_back(step);
    } catch (const std::bad_alloc &) {
      recorded = false;
    }
  }
  if (!recorded) return runCpuStepNow(state, step); // groups off (comparisons) or no memory: here, as before #264
  pendingCpuTemplate = &state;
  instance.cpuParticles.setPending(true);
  return Result::Ok;
}

auto SpawnableHost::Impl::runCpuStepNow(TemplateState &state, PendingCpuStep &step) noexcept -> Result {
  auto ownerContext = OwnerTagOperation(currentOwnerTag, step.scopeTag);
  auto cpuContext = CpuWorldOperation(activeCpuParticles, step.world);
  const auto result = state.pool->withInstance(step.id, [](void *context, Instance &root) noexcept -> Result {
    auto &pending = *static_cast<PendingCpuStep *>(context);
    return pending.world->advance(root, pending.time, pending.emitting, pending.quality, pending.frameDelta);
  }, &step);
  return result;
}

auto SpawnableHost::Impl::flushCpuStep(InstanceInfo &instance) noexcept -> Result {
  if (!instance.cpuParticles.pending()) return Result::Ok;
  auto *world = instance.cpuParticles.raw();
  instance.cpuParticles.setPending(false);
  auto *state = pendingCpuTemplate;
  for (auto &step : pendingCpuSteps) {
    if (step.done || step.world != world) continue;
    step.done = true;
    if (!state) return Result::InvalidArgument;
    return runCpuStepNow(*state, step);
  }
  return Result::Ok;
}

auto SpawnableHost::Impl::runCpuGroup() -> Result {
  phase_timers::Scope groupPhase{phase_timers::Phase::CpuGroup};
  if (pendingCpuSteps.empty()) {
    pendingCpuTemplate = nullptr;
    return Result::Ok;
  }
  auto &state = *pendingCpuTemplate;
  // Nothing touches these worlds again before they advance below.
  for (const auto &step : pendingCpuSteps)
    if (!step.done)
      if (auto *instance = findInstance(state, step.id)) instance->cpuParticles.setPending(false);
  // Swapped, not moved: both lists keep their storage, so a steady frame allocates nothing (MSVC Debug allocates for
  // every moved-into vector).
  auto &steps = cpuGroupSteps;
  steps.clear();
  steps.swap(pendingCpuSteps);
  pendingCpuTemplate = nullptr;
  steps.erase(std::remove_if(steps.begin(), steps.end(), [](const auto &step) { return step.done; }), steps.end());
  const auto restore = [&] { steps.clear(); };
  if (steps.empty()) {
    restore();
    return Result::Ok;
  }
  // How this group runs: on the game's threads, or one world after another and why.
  auto reason = CpuGroupFallback::None;
  auto node = std::array<std::uint8_t, 16>{};
  const auto lanes = cpu_particle_parallel::currentLanes(); // a copy: the tasks below set their own on this thread
  auto particles = std::size_t{};
  for (const auto &step : steps) particles += step.particles;
  const auto perTask = std::max<std::size_t>(1, options.instanceGroupParticlesPerTask);
#if defined(LIBERAFX_PHASE_TIMERS)
  reason = CpuGroupFallback::PhaseTimers;
#endif
  // A project custom node runs on several threads only when every one the host uses is declared worker-safe
  // (CustomNodePolicy::workerSafe, the same rule as a shared parallel advance).
  if (reason == CpuGroupFallback::None && !callbackWorkerSafe) {
    for (const auto &step : steps)
      if (step.world->usesProjectNode(node.data())) {
        reason = CpuGroupFallback::ProjectCustomNode;
        break;
      }
  }
  if (reason == CpuGroupFallback::None && lanes.count() <= 1) reason = CpuGroupFallback::OneThread;
  if (reason == CpuGroupFallback::None && particles < 2 * perTask) reason = CpuGroupFallback::Small;
  auto taskCount = std::uint32_t{1};
  if (reason == CpuGroupFallback::None)
    taskCount = static_cast<std::uint32_t>(std::min<std::size_t>({steps.size(), particles / perTask,
                                                                   std::size_t{lanes.count()} * 4}));
  if (taskCount < 2 && reason == CpuGroupFallback::None) reason = CpuGroupFallback::Small;
  // #384: working columns for the threads that may run at once, not for every task and every world.
  const auto workers = std::min(taskCount, lanes.count());
  if (reason == CpuGroupFallback::None && steps.front().world->prepareWorkers(workers) != Result::Ok)
    reason = CpuGroupFallback::Small;
  if (steps.size() >= 2) {
    ++cpuGroupPath.groups;
    if (reason != CpuGroupFallback::None) ++cpuGroupPath.serialGroups;
    if (groupRank(reason) > groupRank(cpuGroupFrame.fallback)) {
      cpuGroupFrame.fallback = reason;
      cpuGroupFrame.node = reason == CpuGroupFallback::ProjectCustomNode ? node : std::array<std::uint8_t, 16>{};
    }
    if (steps.size() > cpuGroupFrame.worlds) {
      cpuGroupFrame.worlds = static_cast<std::uint32_t>(steps.size());
      cpuGroupFrame.lanes = reason == CpuGroupFallback::None ? std::min(taskCount, lanes.count()) : 1u;
    }
  }
  auto result = Result::Ok;
  if (reason != CpuGroupFallback::None) {
    // One after another, in instance order, as the instance loop did; the first failure ends the group.
    for (auto &step : steps) {
      result = runCpuStepNow(state, step);
      if (result != Result::Ok) break;
    }
  } else {
    // Whole worlds per task, cut where the particles split evenly (instance order is kept within and across tasks).
    try {
      pendingCpuIds.resize(steps.size());
      pendingCpuRoots.resize(steps.size());
      pendingCpuChunks.resize(taskCount + 1);
    } catch (const std::bad_alloc &) {
      restore();
      return Result::InsufficientWork;
    }
    for (auto index = std::size_t{}; index < steps.size(); ++index) pendingCpuIds[index] = steps[index].id;
    auto chunk = std::uint32_t{};
    auto running = std::size_t{};
    pendingCpuChunks[0] = 0;
    for (auto index = std::size_t{}; index < steps.size() && chunk + 1 < taskCount; ++index) {
      running += steps[index].particles;
      if (running * taskCount >= particles * (chunk + 1)) pendingCpuChunks[++chunk] = static_cast<std::uint32_t>(index + 1);
    }
    while (chunk + 1 < taskCount) pendingCpuChunks[++chunk] = static_cast<std::uint32_t>(steps.size());
    pendingCpuChunks[taskCount] = static_cast<std::uint32_t>(steps.size());
    auto job = GroupRun{pendingCpuChunks.data(), nullptr};
    struct Access final {
      GroupRun *job;
      std::vector<PendingCpuStep> *steps;
      std::uint32_t tasks;
      Threads threads;
      WorkerSlots workers;
    } access{&job, &steps, taskCount, lanes.threads, WorkerSlots(workers)};
    result = state.pool->withInstances(pendingCpuIds.data(), steps.size(), pendingCpuRoots.data(),
        [](void *context, Instance *const *roots, std::size_t) noexcept -> Result {
          auto &access = *static_cast<Access *>(context);
          access.job->roots = roots;
          struct Task final {
            Access *access;
          } task{&access};
          parallelFor(access.threads, access.tasks, [](void *context, std::uint32_t index) noexcept {
            auto &access = *static_cast<Task *>(context)->access;
            // A world per thread: its systems run on one lane here (never nested).
            const auto worker = access.workers.take();
            auto own = cpu_particle_parallel::Lanes{};
            own.worker = worker;
            const auto single = cpu_particle_parallel::LaneScope(own);
            auto &steps = *access.steps;
            for (auto step = access.job->chunks[index]; step < access.job->chunks[index + 1]; ++step) {
              auto &pending = steps[step];
              pending.result = pending.world->advance(*access.job->roots[step], pending.time, pending.emitting,
                                                      pending.quality, pending.frameDelta);
            }
            access.workers.give(worker);
          }, &task);
          return Result::Ok;
        }, &access);
    if (result == Result::Ok)
      for (const auto &step : steps)
        if (step.result != Result::Ok) {
          result = step.result;
          break;
        }
  }
  restore();
  return result;
}
} // namespace liberafx
