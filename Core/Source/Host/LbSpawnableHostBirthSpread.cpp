// #437 (docs/design/spread-births.md): the births of GPU particle systems along the way of their emitter, worked out after
// every step for the kernels, and the owner's way in an advance of several fixed steps.
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"

#include <algorithm>

namespace liberafx {
using namespace spawnable_host_detail;

auto SpawnableHost::Impl::loadGpuBirths(const blocks::Block &draws, std::vector<GpuBirthSystem> &systems) -> void {
  for (const auto &entry : draws.rows(draws.table<blocks::DrawScopeRecord>()[0].birthSpread)) {
    auto system = GpuBirthSystem{};
    system.node = entry.node;
    std::copy(entry.rows.begin(), entry.rows.end(), std::begin(system.rows));
    for (const auto &rate : draws.rows(entry.rates)) system.rates.push_back(rate.node);
    system.found.indices.reserve(system.rates.size());
    systems.push_back(std::move(system));
  }
}

void SpawnableHost::Impl::recordGpuBirths(std::uint32_t step) noexcept {
  if (!spreadsGpuBirths) return;
  struct Scope final {
    Impl *host;
    std::vector<GpuBirthSystem> *systems;
    std::vector<birth_spread::Track> *tracks;
    std::uint64_t instance;
    std::uint32_t step;
    const std::uint8_t *container; // null: the root
    bool rested = false;           // #515: it stood still, and its emitters are elsewhere now
  };
  const auto record = [](void *pointer, Instance &instance) noexcept -> Result {
    auto &scope = *static_cast<Scope *>(pointer);
    try {
      scope.tracks->resize(scope.systems->size());
      for (auto index = std::size_t{}; index < scope.systems->size(); ++index) {
        auto &system = (*scope.systems)[index];
        auto &track = (*scope.tracks)[index];
        if (scope.host->gpuStopped(scope.container, system.node.data())) { // the first step after a stop spreads nothing, as on the CPU
          track.started = false;
          continue;
        }
        auto current = birth_spread::Matrix{};
        auto total = 0.0, whole = 0.0;
        auto known = system.found.read(instance, system.rates, total, whole);
        const auto placed = system.rows[0] != std::array<std::uint8_t, 16>{}; // #624: without a matrix the emitter stands still
        for (auto row = 0u; row < 4 && known && placed; ++row) {
          double values[4]{};
          auto width = std::uint8_t{};
          known = instance.valueComponents(system.rows[row].data(), values, width) == Result::Ok && width == 4;
          std::copy(values, values + 4, current.begin() + row * 4);
        }
        if (!known) {
          track.started = false;
          continue;
        }
        auto births = birth_spread::Births{};
        auto previous = birth_spread::Matrix{};
        if (track.advance(current, total, whole, scope.host->ownerJumped || scope.rested, births, previous))
          scope.host->gpuBirthRows.push_back({system.node, scope.instance, scope.step,
              birth_spread::pack(birth_spread::makeWay(previous, current), births)});
      }
    } catch (const std::bad_alloc &) {
      scope.tracks->clear(); // this step's births stay where the emitter is
    }
    return Result::Ok;
  };
  if (rootInstance && !rootGpuBirths.empty() && !rootScope.forced) {
    auto scope = Scope{this, &rootGpuBirths, &rootGpuBirthTracks, 0, step, nullptr};
    (void)record(&scope, *rootInstance);
  }
  for (auto &state : templates) {
    if (state->gpuBirths.empty()) continue;
    for (auto &instance : state->instances) {
      auto scope = Scope{this, &state->gpuBirths, &instance.gpuBirths, instance.id, step, state->data->containerId.data()};
      // While it is held nothing of it moves and nothing is born, so its tracks stay as they are.
      if (auto *const pause = pauses ? pauses->find(instance.scopeTag) : nullptr) scope.rested = std::exchange(pause->birthsJumped, false);
      (void)state->pool->withInstance(instance.id, record, &scope);
    }
  }
}

SpawnableHost::Impl::OwnerWay::OwnerWay(Impl &value) : host(value), owner(value.ownerMatrix) {
  if (!host.started || host.ownerJumped) {
    host.passedOwner = host.frameOwner = owner;
    host.passedOwnerAhead = host.fixedPendingTicks;
  }
  begin = host.passedOwner;
  before = host.packageData.fixedStepRate ? host.frameOwner : begin;
  moved = host.gameIo && host.readsOwner() && (owner != begin || owner != before);
  host.ownerWay = this;
}

SpawnableHost::Impl::OwnerWay::~OwnerWay() {
  if (host.ownerMatrix != owner) put(owner);
  host.frameOwner = owner;
  host.ownerWay = nullptr;
}

void SpawnableHost::Impl::OwnerWay::put(const std::array<double, 16> &matrix) noexcept {
  host.ownerMatrix = matrix;
  (void)host.gameIo->setOwnerMatrix(matrix.data(), 16);
}

void SpawnableHost::Impl::OwnerWay::place(double at) noexcept {
  if (!moved) return;
  constexpr auto kLbEnd = 1 - 1e-9; // times are sums
  const auto now = (to > from ? (at - from) / (to - from) : 1.0) * endTime;
  if (now >= ownerTime * kLbEnd) {
    if (host.ownerMatrix != owner) put(owner);
  } else {
    const auto late = now >= beforeTime;
    const auto start = late ? beforeTime : beginTime, end = late ? ownerTime : beforeTime;
    auto &way = ways[late];
    if (!std::exchange(made[late], true)) way = late ? birth_spread::makeWay(before, owner) : birth_spread::makeWay(begin, before);
    auto matrix = owner;
    const auto rows = way.at(end > start ? std::max((now - start) / (end - start), 0.0) : 0.0);
    std::copy(rows.begin(), rows.end(), matrix.begin());
    put(matrix);
  }
  host.passedOwner = host.ownerMatrix;
}

auto SpawnableHost::gpuBirthSpread(const SpawnableScope &scope, const std::uint8_t system[16], std::uint32_t step,
    float out[32]) const noexcept -> bool {
  if (!out) return false;
  std::fill_n(out, 32, 0.0f);
  if (!system) return false;
  const auto instance = scope.kind == SpawnableScopeKind::Effect ? std::uint64_t{} : scope.instanceId;
  for (const auto &entry : impl_->gpuBirthRows)
    if (entry.step == step && entry.instance == instance && sameId(entry.node.data(), system)) {
      std::copy(entry.rows.begin(), entry.rows.end(), out);
      return true;
    }
  return false;
}
} // namespace liberafx
