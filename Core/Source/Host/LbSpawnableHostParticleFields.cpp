#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Fields/LbParticleField.h"
#include "liberafx/engine/Gpu/LbGpuSource.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <new>

// Particle Field (#120, docs/design/field-kinds.md §10.6): grids GPU particle systems gathered on the GPU (shader SDK
// module GpuFieldGather) and the engine read back asynchronously, 2-3 frames late. The next advance hands them to the
// Particle Field rows they belong to; the fixed-point sums of several instances simply add.
namespace liberafx {
using namespace spawnable_host_detail;

auto SpawnableHost::setParticleFieldSource(std::uint32_t source, std::uint32_t field, const std::uint32_t *dims,
                                           const std::uint32_t *cells) -> Result {
  auto &host = *impl_;
  if (host.operationActive) return Result::Busy;
  auto found = std::find_if(host.particleFieldSources.begin(), host.particleFieldSources.end(),
                            [&](const auto &item) { return item->source == source; });
  if (!dims || !cells) {
    if (found != host.particleFieldSources.end()) host.particleFieldSources.erase(found);
    return Result::Ok;
  }
  auto total = std::size_t{1};
  for (auto axis = 0; axis < 3; ++axis) {
    if (dims[axis] < 1 || dims[axis] > particle_field::kLbMaxAxisCells) return Result::InvalidArgument;
    total *= dims[axis];
  }
  if (total > particle_field::kLbMaxCells || field >= 256) return Result::InvalidArgument;
  try {
    auto grid = std::make_shared<world_field::ParticleGrid>();
    grid->field = field;
    grid->dims = {dims[0], dims[1], dims[2]};
    grid->cells.assign(cells, cells + total * particle_field::kLbWordsPerCell);
    if (found == host.particleFieldSources.end()) {
      host.particleFieldSources.push_back(std::make_unique<Impl::ParticleFieldSource>());
      found = std::prev(host.particleFieldSources.end());
      (*found)->source = source;
    }
    // A binding of the last frame may still hold the previous grid: replace the pointer, never the data.
    (*found)->grid = std::move(grid);
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
  return Result::Ok;
}

bool SpawnableHost::particleFieldSourceCollected(std::uint32_t source) const noexcept {
  for (const auto &item : impl_->particleFieldSources)
    if (item->source == source) return item->collected;
  return false;
}

auto SpawnableHost::setFieldSourceScope(FieldSourceKind kind, std::uint32_t source, const SpawnableScope &scope) -> Result {
  auto &host = *impl_;
  if (!validScope(scope)) return Result::InvalidArgument;
  if (host.operationActive) return Result::Busy;
  const auto of = [source](auto &sources) -> Impl::FieldSourceScope * {
    for (auto &item : sources)
      if (item->source == source) return &item->scope;
    return nullptr;
  };
  auto *const target = kind == FieldSourceKind::GpuPoints ? of(host.gpuFieldSources)
                       : kind == FieldSourceKind::Fluid   ? of(host.fluidFieldSources)
                                                          : of(host.particleFieldSources);
  if (!target) return Result::NotReady; // not registered yet
  auto effect = std::uint64_t{}, tag = std::uint64_t{};
  if (scope.kind == SpawnableScopeKind::Instance) {
    const auto state = host.findTemplate(scope.containerId);
    const auto instance = state ? host.findInstance(*state, scope.instanceId) : nullptr;
    if (!instance) return Result::InvalidHandle;
    effect = instance->fieldEffect;
    tag = instance->scopeTag;
  }
  *target = {effect, tag, true};
  return Result::Ok;
}

auto SpawnableHost::fieldOrigin(const SpawnableScope &scope, double out[3]) const noexcept -> Result {
  auto &host = *impl_;
  if (!out || !validScope(scope)) return Result::InvalidArgument;
  if (host.operationActive) return Result::Busy;
  std::fill_n(out, 3, 0.0);
  if (scope.kind == SpawnableScopeKind::Effect) return Result::Ok;
  const auto state = host.findTemplate(scope.containerId);
  const auto instance = state ? host.findInstance(*state, scope.instanceId) : nullptr;
  if (!instance) return Result::InvalidHandle;
  if (instance->fieldEffect != 0)
    for (std::size_t axis = 0; axis < 3; ++axis) out[axis] = instance->fieldPlace[axis] - host.origin[axis];
  return Result::Ok;
}

// ---- The sources that Core works itself (LbGpuSource.h) ----

auto SpawnableHost::addGpuSource(const std::shared_ptr<gpu::GpuSource> &source, const SpawnableScope &scope, const std::uint8_t node[16]) -> Result {
  auto &host = *impl_;
  if (!source || !node) return Result::InvalidArgument;
  for (const auto &known : host.gpuSources)
    if (known.source.lock() == source) return Result::InvalidArgument;
  auto entry = Impl::GpuSourceEntry{};
  if (const auto result = fieldOrigin(scope, entry.origin.data()); result != Result::Ok) return result; // checks the scope, too
  entry.source = source;
  entry.scope = scope;
  std::copy_n(node, 16, entry.node.begin());
  entry.kind = static_cast<std::uint32_t>(source->kind());
  entry.id = ++host.lastGpuSource;
  try {
    host.gpuSources.push_back(std::move(entry));
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
  return Result::Ok;
}

void SpawnableHost::Impl::disconnectGpuSources() noexcept {
  for (const auto &entry : gpuSources)
    if (const auto source = entry.source.lock()) source->disconnect();
  gpuSources.clear();
}

// A grid that arrives is handed over in a block of its own (one make_shared in setFluidFieldSource and setParticleFieldSource, as before there were
// sources), because a binding of the last frame may still hold the one before. Points allocate nothing in a steady frame.
// A source is registered empty first, so that the next advance can tell whether somebody takes it; only then the GPU works for it. What it made
// arrives some frames later. When nobody takes it any more, it goes empty once.
auto SpawnableHost::publishGpuSources() noexcept -> Result {
  auto &host = *impl_;
  if (host.operationActive) return Result::Busy;
  auto failure = Result::Ok;
  const auto check = [&](Result result) {
    if (result != Result::Ok && failure == Result::Ok) failure = result;
    return result == Result::Ok;
  };
  auto kept = std::size_t{};
  for (auto index = std::size_t{}; index < host.gpuSources.size(); ++index) {
    auto &entry = host.gpuSources[index];
    const auto held = entry.source.lock();
    if (!held) {
      if (entry.registered) check(retireGpuSource(entry.kind, entry.id));
      continue;
    }
    auto &source = *held;
    auto &readback = *source.readback_;
    const auto stopped = gpuSystemStopped(entry.scope.kind == SpawnableScopeKind::Effect ? nullptr : entry.scope.containerId, entry.node.data());
    const auto begins = stopped && !entry.stopped, again = !stopped && entry.stopped;
    entry.stopped = stopped;
    source.stopped_.store(stopped);
    // Nothing of the run before arrives in the next one, also not what a list asked for while the system was stopping.
    if (begins) source.forget();
    else if (again) readback.forget();
    if (source.kind_ == gpu::GpuSourceKind::PointSet) {
      auto wanted = false;
      const auto asked = gpuPointSetReadBack(entry.scope, source.set_.set, wanted);
      if (asked != Result::InvalidHandle) check(asked); // no CPU particles: nobody reads it there
      source.readers_.store(wanted && !stopped ? gpu::kLbFluidReadByCpu : 0u, std::memory_order_relaxed);
      if (begins) {
        if (wanted) check(emptyGpuPointSet(entry.scope, source.set_));
      } else if (!stopped)
        readback.consume([&](const std::uint8_t *bytes, const gpu::ReadbackStamp &, std::uint32_t) {
          if (wanted)
            check(setGpuPointSet(entry.scope, source.set_.set, reinterpret_cast<const std::uint32_t *>(bytes), source.set_.regionWords));
        });
    } else if (source.kind_ == gpu::GpuSourceKind::Points) {
      const auto collected = entry.registered && !stopped && gpuFieldSourceCollected(entry.id);
      source.readers_.store(collected ? gpu::kLbFluidReadByCpu : 0u, std::memory_order_relaxed);
      const auto fresh = readback.consume([&](const std::uint8_t *bytes, const gpu::ReadbackStamp &, std::uint32_t) {
        if (collected)
          gpu::decodePoints(reinterpret_cast<const std::uint32_t *>(bytes), source.slots_, source.cell_, source.points_, source.ids_);
      });
      if (!entry.registered || (fresh && collected) || (!collected && entry.filled)) {
        const auto count = collected ? source.ids_.size() : std::size_t{};
        if (check(setGpuFieldSource(entry.id, {source.tags_.data(), source.tags_.size()}, source.points_.data(), source.ids_.data(), count))) {
          if (!entry.registered) check(setFieldSourceScope(FieldSourceKind::GpuPoints, entry.id, entry.scope));
          entry.registered = true;
          entry.filled = count != 0;
        }
      }
      if (entry.registered) check(setGpuFieldSourceDrawMatrix(entry.id, source.matrix_.data()));
    } else if (source.kind_ == gpu::GpuSourceKind::FluidGrid) {
      const auto readers = entry.registered && !stopped ? fluidFieldSourceReaders(entry.id) : 0u;
      const auto collected = (readers & gpu::kLbFluidReadByCpu) != 0;
      source.readers_.store(readers, std::memory_order_relaxed);
      const auto set = [&](const double *matrix, const float *cells) {
        return check(setFluidFieldSource(entry.id, {source.tags_.data(), source.tags_.size()}, matrix, source.grid_.boxMin, source.grid_.boxSize,
                                         source.grid_.dims, cells));
      };
      auto flows = false; // the grid lies where the fluid was when it was asked for
      const auto fresh = readback.consume([&](const std::uint8_t *bytes, const gpu::ReadbackStamp &matrix, std::uint32_t) {
        if (collected) flows = set(matrix.data(), reinterpret_cast<const float *>(bytes));
      });
      if (fresh && collected) {
        if (flows) entry.filled = true;
      } else if ((!entry.registered || (!collected && entry.filled)) && set(source.matrix_.data(), nullptr)) {
        if (!entry.registered) {
          check(setFieldSourceScope(FieldSourceKind::Fluid, entry.id, entry.scope));
          auto grid = std::uint32_t{};
          if (check(setFluidGrid(entry.id, source.gpuGrid_.dims, grid))) source.gridId_.store(grid, std::memory_order_relaxed);
        }
        entry.registered = true;
        entry.filled = false;
      }
    } else {
      // The box of the Field is axis-aligned in effect world and counts from where the Fields of the system's effect stand.
      auto placed = source.matrix_;
      for (auto axis = std::size_t{}; axis < 3; ++axis) placed[axis * 4 + 3] -= entry.origin[axis];
      const auto &field = source.field_;
      auto rows = std::array<float, 12>{};
      const auto usable = check(particle_field::gridFromSimulation(placed.data(), field.boxMin.data(), field.cell, rows.data()) ? Result::Ok
                                                                                                                             : Result::InvalidArgument);
      const auto collected = entry.registered && !stopped && particleFieldSourceCollected(entry.id);
      if (usable) {
        const auto guard = std::lock_guard<std::mutex>(source.rowsLock_);
        source.gridRows_ = rows;
      }
      source.readers_.store(collected && usable ? gpu::kLbFluidReadByCpu : 0u, std::memory_order_relaxed);
      auto taken = false;
      const auto fresh = readback.consume([&](const std::uint8_t *bytes, const gpu::ReadbackStamp &, std::uint32_t) {
        if (collected)
          taken = check(setParticleFieldSource(entry.id, field.field, field.dims.data(), reinterpret_cast<const std::uint32_t *>(bytes)));
      });
      if (fresh && collected) {
        if (taken) entry.filled = true;
      } else if ((!entry.registered || (!collected && entry.filled)) && check(emptyParticleGrid(entry.id, field))) {
        if (!entry.registered) check(setFieldSourceScope(FieldSourceKind::ParticleGrid, entry.id, entry.scope));
        entry.registered = true;
        entry.filled = false;
      }
    }
    if (kept != index) host.gpuSources[kept] = std::move(entry);
    ++kept;
  }
  host.gpuSources.resize(kept);
  return failure;
}

auto SpawnableHost::retireGpuSource(std::uint32_t kind, std::uint32_t id) noexcept -> Result {
  switch (static_cast<gpu::GpuSourceKind>(kind)) {
  case gpu::GpuSourceKind::Points: return setGpuFieldSource(id, SharedNames{}, nullptr, nullptr, 0);
  case gpu::GpuSourceKind::FluidGrid: return setFluidFieldSource(id, SharedNames{}, nullptr, nullptr, nullptr, nullptr, nullptr);
  case gpu::GpuSourceKind::ParticleGrid: return setParticleFieldSource(id, 0, nullptr, nullptr);
  default: return Result::Ok;
  }
}

// What the kernels write for a system without particles.
auto SpawnableHost::emptyGpuPointSet(const SpawnableScope &scope, const gpu_payload::PointSetPublish &set) noexcept -> Result {
  try {
    auto region = std::vector<std::uint32_t>{};
    if (set.topology == gpu_payload::kLbNoTopologyDraw) gpu_point_set::publishParticles(nullptr, 0, set.points, region, set.events);
    else gpu_point_set::publishTopology(nullptr, 0, nullptr, 0, set.slots, set.points, set.primitives, region);
    return setGpuPointSet(scope, set.set, region.data(), region.size());
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
}

auto SpawnableHost::emptyParticleGrid(std::uint32_t id, const gpu_payload::ParticleField &field) noexcept -> Result {
  try {
    const auto cells = std::vector<std::uint32_t>(std::size_t{field.dims[0]} * field.dims[1] * field.dims[2] * particle_field::kLbWordsPerCell);
    return setParticleFieldSource(id, field.field, field.dims.data(), cells.data());
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
}

void SpawnableHost::Impl::checkFieldSourceScope(const FieldSourceScope &scope) const noexcept {
  if (scope.known) return;
  static std::atomic<bool> said{false};
  if (said.load(std::memory_order_relaxed)) return;
  const auto placed = std::any_of(templates.begin(), templates.end(), [](const auto &state) { return state->data->ownFields; });
  if (placed && !said.exchange(true))
    std::fputs("LIBERA FX: a placed effect has World Fields of its own, but the engine registers its GPU Field sources without a "
               "scope, so they count for the parent effect. Call libera_spawnable_host_set_field_source_scope once after a "
               "source is registered.\n", stderr);
}
} // namespace liberafx
