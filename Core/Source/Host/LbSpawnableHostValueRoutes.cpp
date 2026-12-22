// Values that go from a group's instances up into their parent scope (#369, docs/design/root-as-spawnable.md): with a
// Signal, or after each step from the youngest running instance. A package without value routes has none of this.
#include "LbGeneratorPoolInternal.h"
#include "LbSpawnableHostInternal.h"

#include <algorithm>
#include <cstring>

namespace liberafx {
using namespace spawnable_host_detail;

struct SpawnableHost::Impl::ValueRoutes final {
  using Id = std::array<std::uint8_t, 16>;
  struct Source final {
    TemplateState *state = nullptr;
    Id node{};
  };
  struct Target final { // one node of an owner's graph, written after each step
    TemplateState *owner = nullptr; // null: the root
    Id node{};
    std::uint32_t width = 0;
    std::vector<Source> sources;
  };
  struct Carried final { // written when `signal` of `state` reaches the owner
    TemplateState *state = nullptr;
    TemplateState *owner = nullptr;
    Id signal{}, target{};
    std::uint32_t width = 0, lane = 0;
    bool wired = false; // a root output with a wire of its own: the value only travels with the Signal
  };
  std::vector<Target> targets; // inner scopes first
  std::vector<Carried> carried;
  std::vector<double> lanes; // of the Signal the pump handles
  std::vector<NamedIoTravel> travelling;
};

void SpawnableHost::Impl::ValueRoutesDelete::operator()(ValueRoutes *value) const noexcept { delete value; }

auto SpawnableHost::Impl::signalValueLanes() noexcept -> double * { return valueRoutes->lanes.data(); }

auto SpawnableHost::Impl::prepareValueRoutes() -> Result {
  auto routes = std::unique_ptr<ValueRoutes, ValueRoutesDelete>(new ValueRoutes);
  const auto has = [](const Program &program, const ValueRoutes::Id &node) {
    auto unused = false;
    return program.followsInCall(nullptr, 0, node.data(), unused) == Result::Ok;
  };
  auto most = std::uint32_t{};
  for (const auto &state : templates) {
    auto values = std::vector<GeneratorSignalValue>{};
    auto lanes = std::uint32_t{};
    for (const auto &route : packageData.valueRoutes) {
      if (route.sourceContainerId != state->data->containerId) {
        continue;
      }
      const auto &parent = state->data->parentContainerId;
      auto *owner = parent ? findTemplate(parent->data()) : nullptr;
      if (!has(state->program, route.sourceNodeId) || !has(owner ? owner->program : parentProgram, route.targetNodeId)) {
        return Result::InvalidBinary;
      }
      if (!route.signalNodeId) {
        auto target = std::find_if(routes->targets.begin(), routes->targets.end(),
            [&](const auto &item) { return item.owner == owner && item.node == route.targetNodeId; });
        if (target == routes->targets.end()) {
          target = routes->targets.insert(target, ValueRoutes::Target{owner, route.targetNodeId, route.width, {}});
        } else if (target->width != route.width) {
          return Result::InvalidBinary;
        }
        target->sources.push_back({state.get(), route.sourceNodeId});
        continue;
      }
      if (std::find(state->outputIds.begin(), state->outputIds.end(), *route.signalNodeId) == state->outputIds.end()) {
        return Result::InvalidBinary; // a Signal that never leaves the group
      }
      auto parameter = ParameterHandle{};
      const auto wired = !owner &&
          rootInstance->bindUnconnectedParameter(route.targetNodeId.data(), 0, 0, parameter) != Result::Ok;
      routes->carried.push_back({state.get(), owner, *route.signalNodeId, route.targetNodeId, route.width, lanes, wired});
      auto value = GeneratorSignalValue{};
      std::memcpy(value.signalNodeId, route.signalNodeId->data(), 16);
      std::memcpy(value.sourceNodeId, route.sourceNodeId.data(), 16);
      value.width = route.width;
      value.lane = lanes;
      values.push_back(value);
      lanes += route.width;
    }
    if (!values.empty()) {
      if (const auto set = state->pool->setSignalValues(values.data(), values.size(), lanes); set != Result::Ok) {
        return set;
      }
      most = std::max(most, lanes);
    }
  }
  std::stable_sort(routes->targets.begin(), routes->targets.end(), [](const auto &a, const auto &b) {
    return (a.owner ? a.owner->depth : 0) > (b.owner ? b.owner->depth : 0);
  });
  routes->lanes.resize(most);
  routes->travelling.reserve(routes->carried.size());
  valueRoutes = std::move(routes);
  return Result::Ok;
}

// owner null: the root.
auto SpawnableHost::Impl::writeScope(TemplateState *owner, InstanceInfo *instance, const std::uint8_t node[16],
                                     const double *value, std::uint32_t width) -> Result {
  auto captures = std::array<GeneratorCapture, 4>{};
  for (auto lane = 0u; lane < width; ++lane) {
    std::memcpy(captures[lane].nodeId, node, 16);
    captures[lane].component = static_cast<std::uint8_t>(lane);
    captures[lane].value = value[lane];
  }
  if (!owner) {
    return generator_pool_detail::applyNow(*rootInstance, captures.data(), width);
  }
  if (const auto flushed = flushCpuStep(*instance); flushed != Result::Ok) { // #264: its particles read the old value
    return flushed;
  }
  return owner->pool->writeNow(instance->id, captures.data(), width);
}

// The values a Signal carries, just before it reaches the owner's graph. endSignalValues ends it.
auto SpawnableHost::Impl::passSignalValues(TemplateState &state, const GeneratorSignalEvent &signal,
                                           std::uint64_t ownerTag) -> Result {
  auto &routes = *valueRoutes;
  for (const auto &item : routes.carried) {
    if (item.state != &state || !sameId(item.signal.data(), signal.nodeId)) {
      continue;
    }
    const auto *value = routes.lanes.data() + item.lane;
    auto owner = static_cast<TemplateState *>(nullptr);
    auto instance = static_cast<InstanceInfo *>(nullptr);
    if (!findScope(ownerTag, owner, instance)) {
      return Result::Ok; // nobody hears the Signal (dispatchOwnerSignal)
    }
    if (owner != item.owner) {
      return Result::InvalidHandle;
    }
    if (!owner) {
      auto &travel = routes.travelling.emplace_back();
      std::memcpy(travel.nodeId, item.target.data(), 16);
      std::copy_n(value, item.width, travel.values);
    }
    if (!item.wired) {
      if (const auto written = writeScope(owner, instance, item.target.data(), value, item.width); written != Result::Ok) {
        return written;
      }
    }
  }
  if (gameIo && !routes.travelling.empty()) {
    gameIo->setTravelling(routes.travelling.data(), routes.travelling.size());
  }
  return Result::Ok;
}

auto SpawnableHost::Impl::endSignalValues() noexcept -> void {
  valueRoutes->travelling.clear();
  if (gameIo) {
    gameIo->setTravelling(nullptr, 0);
  }
}

// After the instances' step: each target takes the value of the youngest running instance in its scope. An instance runs
// until it is destroyed, so also while only its particles live. None runs: the target keeps what it has.
auto SpawnableHost::Impl::passYoungestValues() -> Result {
  const auto youngest = [](const ValueRoutes::Target &target, std::uint64_t ownerTag, const ValueRoutes::Source *&source) {
    // Scope tags count up with every spawn of the host, whatever its group.
    auto found = static_cast<const InstanceInfo *>(nullptr);
    for (const auto &candidate : target.sources) {
      for (const auto &instance : candidate.state->instances) {
        if (instance.ownerTag == ownerTag && (!found || instance.scopeTag > found->scopeTag)) {
          found = &instance;
          source = &candidate;
        }
      }
    }
    return found;
  };
  const auto pass = [&](const ValueRoutes::Target &target, InstanceInfo *owner) -> Result {
    auto source = static_cast<const ValueRoutes::Source *>(nullptr);
    const auto *instance = youngest(target, owner ? owner->scopeTag : 0, source);
    if (!instance) {
      return Result::Ok;
    }
    double value[4]{}, now[4]{};
    auto width = std::uint8_t{};
    auto result = readChild(*source->state, instance->id, source->node.data(), value, width);
    if (result != Result::Ok || width < target.width) {
      return result != Result::Ok ? result : Result::InvalidValueType;
    }
    result = owner ? readChild(*target.owner, owner->id, target.node.data(), now, width)
                   : readRoot(target.node.data(), now, width);
    if (result == Result::Ok && std::memcmp(value, now, target.width * sizeof(double)) == 0) {
      return Result::Ok;
    }
    return result == Result::Ok ? writeScope(target.owner, owner, target.node.data(), value, target.width) : result;
  };
  for (const auto &target : valueRoutes->targets) {
    if (!target.owner) {
      if (const auto result = pass(target, nullptr); result != Result::Ok) {
        return result;
      }
      continue;
    }
    for (auto &owner : target.owner->instances) {
      if (const auto result = pass(target, &owner); result != Result::Ok) {
        return result;
      }
    }
  }
  return gameIo && !valueRoutes->targets.empty() ? gameIo->publishProperties() : Result::Ok;
}
} // namespace liberafx
