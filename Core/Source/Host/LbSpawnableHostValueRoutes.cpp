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
  struct Given final { // what the instances of a template give to targets that an Output Property reads
    std::size_t target = 0;
    Id node{};
    std::uint32_t lane = 0;
  };
  struct Origin final { // an instance whose Signal is being passed on, with what it gives
    std::size_t state = 0;
    GeneratorInstanceId id = 0;
    std::uint32_t parent = 0; // the origin of that Signal in turn
    std::size_t offset = 0;   // of its values in originLanes
  };
  std::vector<std::vector<Given>> given; // by template
  std::vector<std::uint32_t> givenLanes; // by template; 0: its Signals need no origin
  // Of this step, or older while a Signal that has one waits in a pool. Numbers count up from firstOrigin.
  std::vector<Origin> origins;
  std::vector<double> originLanes;
  signal_properties::SenderTable originTable;
  std::uint32_t firstOrigin = 1;
  TemplateState *passedTo = nullptr;
  std::vector<double> before; // withOrigin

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
  struct Queued final { // what the queued Signals of a template carry
    std::vector<GeneratorSignalValue> values;
    std::uint32_t lanes = 0;
  };
  auto queued = std::vector<Queued>(templates.size());
  for (auto at = std::size_t{}; at < templates.size(); ++at) {
    const auto &state = templates[at];
    auto &[values, lanes] = queued[at];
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
  }
  std::stable_sort(routes->targets.begin(), routes->targets.end(), [](const auto &a, const auto &b) {
    return (a.owner ? a.owner->depth : 0) > (b.owner ? b.owner->depth : 0);
  });
  if (signalProperties()) prepareOrigins(*routes);
  auto most = std::size_t{};
  for (auto at = std::size_t{}; at < templates.size(); ++at) {
    // Its Signals may have come from an instance inside it.
    const auto origins = signalProperties() && hearsOrigin(*routes, *templates[at]);
    const auto &item = queued[at];
    if (item.values.empty() && !origins) {
      continue;
    }
    const auto set = templates[at]->pool->setSignalValues(item.values.data(), item.values.size(), item.lanes, origins);
    if (set != Result::Ok) {
      return set;
    }
    most = std::max(most, item.lanes + std::size_t{origins});
  }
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
  auto &routes = *valueRoutes;
  routes.travelling.clear();
  if (auto *properties = signalProperties()) {
    properties->origin = 0;
    if (routes.passedTo) routes.passedTo->pool->setSignalOrigin(0);
    routes.passedTo = nullptr;
  }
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

// ---- Whose Signal it was (docs/design/game-api.md §8) ----
//
// The parent's graph has the youngest instance's values. An Output Property that goes with a Signal has those of the
// instance that sent it, so a Signal that an instance passes to its owner takes the instance's number along.

// Which templates give something that an Output Property with a Signal reads, outer scopes first.
void SpawnableHost::Impl::prepareOrigins(ValueRoutes &routes) {
  const auto &layouts = signalProperties()->layouts;
  routes.given.resize(templates.size());
  routes.givenLanes.resize(templates.size());
  const auto wanted = [&](const ValueRoutes::Target &target) {
    if (target.owner) {
      const auto owner = indexOf(*target.owner);
      return layouts[owner + 1] != nullptr || routes.givenLanes[owner] != 0;
    }
    if (!layouts[0]) return false;
    const auto readsIt = [&](const std::uint8_t node[16]) {
      auto follows = false;
      return std::memcmp(node, target.node.data(), 16) == 0 ||
          parentProgram.followsInCall(reinterpret_cast<const std::uint8_t(*)[16]>(target.node.data()), 1, node, follows) != Result::Ok ||
          follows;
    };
    return std::any_of(layouts[0]->fields.begin(), layouts[0]->fields.end(), [&](const auto &field) {
      auto port = ProgramGameIoPort{};
      if (!parentProgram.gameIoPort(field.port, port)) return false;
      auto found = readsIt(port.nodeId);
      for (auto row = 1u; row < port.nodeCount && !found; ++row) found = readsIt(port.additionalNodeIds[row - 1]);
      return found;
    });
  };
  for (auto at = routes.targets.size(); at-- != 0;) {
    const auto &target = routes.targets[at];
    if (!wanted(target)) continue;
    for (const auto &source : target.sources) {
      const auto state = indexOf(*source.state);
      routes.given[state].push_back({at, source.node, routes.givenLanes[state]});
      routes.givenLanes[state] += target.width;
    }
  }
}

auto SpawnableHost::Impl::hearsOrigin(const ValueRoutes &routes, const TemplateState &state) const noexcept -> bool {
  return std::any_of(routes.given.begin(), routes.given.end(), [&](const auto &list) {
    return !list.empty() && routes.targets[list.front().target].owner == &state;
  });
}

auto SpawnableHost::Impl::incomingOrigin(const TemplateState &state) const noexcept -> std::uint32_t {
  return valueRoutes && hearsOrigin(*valueRoutes, state) ? static_cast<std::uint32_t>(valueRoutes->lanes.back()) : 0u;
}

auto SpawnableHost::Impl::withOrigin(std::uint32_t number, TemplateState *owner, GeneratorInstanceId id, OriginRead read,
                                     void *context) -> Result {
  if (!number) {
    return read(context);
  }
  auto &routes = *valueRoutes;
  const auto &sent = routes.origins[number - routes.firstOrigin];
  const auto &given = routes.given[sent.state];
  const auto write = [&](const ValueRoutes::Given &item, const double *value) {
    const auto &target = routes.targets[item.target];
    auto *instance = owner ? findInstance(*owner, id) : nullptr;
    return owner && !instance ? Result::Ok : writeScope(owner, instance, target.node.data(), value, target.width);
  };
  routes.before.assign(std::size_t{routes.givenLanes[sent.state]}, 0.0);
  auto result = Result::Ok;
  auto done = std::size_t{};
  for (; done < given.size() && result == Result::Ok; ++done) {
    const auto &item = given[done];
    const auto width = routes.targets[item.target].width;
    double now[4]{};
    auto nowWidth = std::uint8_t{};
    const auto *node = routes.targets[item.target].node.data();
    const auto had = owner ? readChild(*owner, id, node, now, nowWidth) : readRoot(node, now, nowWidth);
    const auto *value = routes.originLanes.data() + sent.offset + item.lane;
    std::copy_n(had == Result::Ok ? now : value, width, routes.before.data() + item.lane);
    if (had != Result::Ok || std::memcmp(now, value, width * sizeof(double)) == 0) continue;
    result = write(item, value);
  }
  if (result == Result::Ok) result = read(context);
  while (done-- != 0) {
    const auto &item = given[done];
    const auto width = routes.targets[item.target].width;
    const auto *had = routes.before.data() + item.lane;
    if (std::memcmp(had, routes.originLanes.data() + sent.offset + item.lane, width * sizeof(double)) == 0) continue;
    const auto restored = write(item, had);
    if (result == Result::Ok) result = restored;
  }
  return result;
}

// The values an origin gives now. An instance that is gone keeps its last ones.
auto SpawnableHost::Impl::readOrigin(std::uint32_t number) -> Result {
  const auto &sent = valueRoutes->origins[number - valueRoutes->firstOrigin];
  struct Read final {
    Impl &host;
    const ValueRoutes::Origin &from;
  } read{*this, sent};
  return withOrigin(sent.parent, templates[sent.state].get(), sent.id, [](void *context) -> Result {
    auto &[host, from] = *static_cast<Read *>(context);
    auto &routes = *host.valueRoutes;
    for (const auto &item : routes.given[from.state]) {
      double value[4]{};
      auto width = std::uint8_t{};
      const auto wanted = routes.targets[item.target].width;
      if (host.readChild(*host.templates[from.state], from.id, item.node.data(), value, width) != Result::Ok || width < wanted) {
        break;
      }
      std::copy_n(value, wanted, routes.originLanes.data() + from.offset + item.lane);
    }
    return Result::Ok;
  }, &read);
}

// Before a Signal of an instance reaches its owner's graph; endSignalValues ends it.
auto SpawnableHost::Impl::passOrigin(TemplateState &state, const GeneratorSignalEvent &signal, std::uint64_t ownerTag)
    -> Result {
  auto &routes = *valueRoutes;
  const auto index = indexOf(state);
  if (!routes.givenLanes[index]) {
    return Result::Ok;
  }
  auto *owner = static_cast<TemplateState *>(nullptr);
  auto *instance = static_cast<InstanceInfo *>(nullptr);
  if (!findScope(ownerTag, owner, instance)) {
    return Result::Ok; // nobody hears the Signal
  }
  const auto sender = signal_properties::Sender{signal.instanceId, static_cast<std::uint32_t>(index), incomingOrigin(state)};
  auto number = routes.originTable.find(sender.hash(), [&](std::uint32_t other) {
    const auto &sent = routes.origins[other - routes.firstOrigin];
    return sent.id == sender.instance && sent.state == index && sent.parent == sender.origin;
  });
  if (!number) {
    number = routes.firstOrigin + static_cast<std::uint32_t>(routes.origins.size());
    const auto offset = routes.originLanes.size();
    routes.originLanes.resize(offset + routes.givenLanes[index]);
    routes.origins.push_back({index, signal.instanceId, sender.origin, offset});
    routes.originTable.put(sender.hash(), number);
    if (const auto result = readOrigin(number); result != Result::Ok) {
      return result;
    }
  }
  if (owner) {
    owner->pool->setSignalOrigin(number);
    routes.passedTo = owner;
  } else {
    signalProperties()->origin = number;
  }
  return Result::Ok;
}

// At the end of a step, the inner origins of a Signal before the outer ones.
auto SpawnableHost::Impl::refreshOrigins() -> Result {
  auto result = Result::Ok;
  for (auto index = std::size_t{}; index < valueRoutes->origins.size() && result == Result::Ok; ++index) {
    result = readOrigin(valueRoutes->firstOrigin + static_cast<std::uint32_t>(index));
  }
  return result;
}

void SpawnableHost::Impl::clearOrigins() noexcept {
  // A Signal that waits for room in the event queue still needs its origin.
  if (!valueRoutes || valueRoutes->origins.empty() ||
      std::any_of(templates.begin(), templates.end(), [](const auto &state) { return state->pool->pendingSignalEventCount() != 0; })) {
    return;
  }
  auto &routes = *valueRoutes;
  // Numbers travel through a pool as a double and need to be new only while an old one waits.
  routes.firstOrigin += static_cast<std::uint32_t>(routes.origins.size());
  if (routes.firstOrigin > 0x7FFFFFFFu) routes.firstOrigin = 1;
  routes.origins.clear();
  routes.originLanes.clear();
  routes.originTable.clear();
}
} // namespace liberafx
