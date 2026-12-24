// #437 (docs/design/spread-births.md): the births of GPU particle systems along the way of their emitter, worked out after
// every step for the kernels, and the owner's way in an advance of several fixed steps.
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Package/LbJson.h"

#include <algorithm>

namespace liberafx::spawnable_host_detail {
auto readNodeId(const json::Value &value, std::array<std::uint8_t, 16> &out) -> bool {
  out = {};
  auto digit = 0u;
  for (const auto ch : value.string()) {
    if (ch == '-') continue;
    auto nibble = 0u;
    if (ch >= '0' && ch <= '9') nibble = static_cast<unsigned>(ch - '0');
    else if (ch >= 'a' && ch <= 'f') nibble = static_cast<unsigned>(ch - 'a' + 10);
    else if (ch >= 'A' && ch <= 'F') nibble = static_cast<unsigned>(ch - 'A' + 10);
    else return false;
    if (digit >= 32) return false;
    out[digit / 2] |= static_cast<std::uint8_t>(nibble << (digit % 2 == 0 ? 4 : 0));
    ++digit;
  }
  return digit == 32;
}
} // namespace liberafx::spawnable_host_detail

namespace liberafx {
using namespace spawnable_host_detail;

auto SpawnableHost::Impl::loadGpuBirths(const json::Value &render, std::vector<GpuBirthSystem> &systems) -> Result {
  if (!render.has("gpuBirthSpread")) return Result::Ok;
  const auto &list = render["gpuBirthSpread"];
  if (!list.isArray()) return Result::InvalidBinary;
  for (auto index = std::size_t{}; index < list.size(); ++index) {
    const auto &entry = list.at(index);
    if (!entry.isObject() || !entry["rows"].isArray() || entry["rows"].size() != 4 || !entry["rates"].isArray()) return Result::InvalidBinary;
    auto system = GpuBirthSystem{};
    if (!readNodeId(entry["node"], system.node)) return Result::InvalidBinary;
    for (auto row = 0u; row < 4; ++row)
      if (!readNodeId(entry["rows"].at(row), system.rows[row])) return Result::InvalidBinary;
    system.rates.resize(entry["rates"].size());
    for (auto rate = std::size_t{}; rate < system.rates.size(); ++rate)
      if (!readNodeId(entry["rates"].at(rate), system.rates[rate])) return Result::InvalidBinary;
    system.found.indices.reserve(system.rates.size());
    systems.push_back(std::move(system));
  }
  return Result::Ok;
}

void SpawnableHost::Impl::recordGpuBirths(std::uint32_t step) noexcept {
  if (!spreadsGpuBirths) return;
  struct Scope final {
    Impl *host;
    std::vector<GpuBirthSystem> *systems;
    std::vector<birth_spread::Track> *tracks;
    std::uint64_t instance;
    std::uint32_t step;
  };
  const auto record = [](void *pointer, Instance &instance) noexcept -> Result {
    auto &scope = *static_cast<Scope *>(pointer);
    try {
      scope.tracks->resize(scope.systems->size());
      for (auto index = std::size_t{}; index < scope.systems->size(); ++index) {
        auto &system = (*scope.systems)[index];
        auto &track = (*scope.tracks)[index];
        auto current = birth_spread::Matrix{};
        auto total = 0.0, whole = 0.0;
        auto known = system.found.read(instance, system.rates, total, whole);
        for (auto row = 0u; row < 4 && known; ++row) {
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
        if (track.advance(current, total, whole, scope.host->ownerJumped, births, previous))
          scope.host->gpuBirthRows.push_back({system.node, scope.instance, scope.step,
              birth_spread::pack(birth_spread::makeWay(previous, current), births)});
      }
    } catch (const std::bad_alloc &) {
      scope.tracks->clear(); // this step's births stay where the emitter is
    }
    return Result::Ok;
  };
  if (rootInstance && !rootGpuBirths.empty() && !rootScope.forced) {
    auto scope = Scope{this, &rootGpuBirths, &rootGpuBirthTracks, 0, step};
    (void)record(&scope, *rootInstance);
  }
  for (auto &state : templates) {
    if (state->gpuBirths.empty()) continue;
    for (auto &instance : state->instances) {
      auto scope = Scope{this, &state->gpuBirths, &instance.gpuBirths, instance.id, step};
      (void)state->pool->withInstance(instance.id, record, &scope);
    }
  }
}

SpawnableHost::Impl::OwnerWay::OwnerWay(Impl &value) : host(value), owner(value.ownerMatrix) {
  if (!host.started || host.ownerJumped) host.passedOwner = owner;
  moved = host.gameIo && host.readsOwner() && owner != host.passedOwner;
  host.ownerWay = this;
}

SpawnableHost::Impl::OwnerWay::~OwnerWay() {
  if (host.ownerMatrix != owner) put(owner);
  host.ownerWay = nullptr;
}

void SpawnableHost::Impl::OwnerWay::put(const std::array<double, 16> &matrix) noexcept {
  host.ownerMatrix = matrix;
  (void)host.gameIo->setOwnerMatrix(matrix.data(), 16);
}

void SpawnableHost::Impl::OwnerWay::place(double at) noexcept {
  if (!moved) return;
  constexpr auto kLbEnd = 1 - 1e-9; // times are sums
  const auto part = to > from ? (at - from) / (to - from) : 1.0;
  if (part >= kLbEnd) {
    if (host.ownerMatrix != owner) put(owner);
  } else {
    if (!made) way = birth_spread::makeWay(host.passedOwner, owner);
    made = true;
    auto matrix = owner;
    const auto rows = way.at(std::max(part, 0.0));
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
