// The Output Properties that go with an Output Signal (docs/design/game-api.md §8).
#include "LbSpawnableHostInternal.h"
#include "LbGlobalGameIoInternal.h"

#include <algorithm>
#include <array>
#include <new>

namespace liberafx {
using namespace signal_properties;

// After the ring of the instances' events and the root's named I/O exist.
void SpawnableHost::Impl::prepareSignalProperties() {
  const auto layoutOf = [](const Program &program) {
    auto layout = std::make_shared<Layout>();
    auto signals = false;
    for (auto index = std::size_t{}; index < program.gameIoPortCount(); ++index) {
      auto port = ProgramGameIoPort{};
      if (!program.gameIoPort(index, port) || port.signalValue || port.signalPosition) continue;
      signals |= port.kind == static_cast<std::uint8_t>(NamedIoKind::OutputSignal);
      if (port.kind == static_cast<std::uint8_t>(NamedIoKind::OutputProperty)) {
        layout->add(port.name, index, port.width, {port.isColor != 0, port.isWorld != 0});
      }
    }
    return signals && layout->lanes ? std::shared_ptr<const Layout>(std::move(layout)) : nullptr;
  };
  auto layouts = std::vector<std::shared_ptr<const Layout>>{};
  layouts.reserve(templates.size() + 1);
  layouts.push_back(gameIo ? layoutOf(parentProgram) : nullptr);
  for (const auto &state : templates) layouts.push_back(layoutOf(state->program));
  if (std::none_of(layouts.begin(), layouts.end(), [](const auto &layout) { return layout != nullptr; })) return;
  const auto store = std::make_shared<Store>();
  store->layouts = std::move(layouts);
  childGameEvents.share(store);
  if (gameIo) gameIo->impl_->events.share(store);
}

auto SpawnableHost::Impl::openInstanceProperties(TemplateState &state, GeneratorInstanceId instanceId) -> std::uint32_t {
  auto fresh = false;
  const auto sender = Sender{instanceId, static_cast<std::uint32_t>(indexOf(state)) + 1, incomingOrigin(state)};
  const auto number = signalProperties()->open(sender, fresh);
  if (fresh) (void)readSnapshot(number); // the instance may be gone at the end of the step
  return number;
}

auto SpawnableHost::Impl::readSnapshot(std::uint32_t number) -> Result {
  struct Read final {
    Impl &host;
    std::uint32_t number;
  } read{*this, number};
  const auto sender = signalProperties()->find(number)->sender;
  auto *owner = sender.layout ? templates[sender.layout - 1].get() : nullptr;
  return withOrigin(sender.origin, owner, sender.instance, [](void *context) -> Result {
    auto &[host, snapshotNumber] = *static_cast<Read *>(context);
    auto &store = *host.signalProperties();
    const auto &snapshot = *store.find(snapshotNumber);
    const auto &from = snapshot.sender;
    for (const auto &field : store.layouts[from.layout]->fields) {
      auto values = std::array<double, 16>{};
      if (!from.layout) {
        auto &ports = *host.gameIo->impl_;
        const auto &port = ports.ports[field.port];
        if (const auto result = ports.readOutputValues(port, values); result != Result::Ok) return result;
        if (port.isWorld) named_io_detail::shiftWorld(values.data(), port.width, ports.origin.data(), 1.0);
      } else {
        auto &state = *host.templates[from.layout - 1];
        auto port = ProgramGameIoPort{};
        if (!state.program.gameIoPort(field.port, port) || !host.readChildPort(state, from.instance, port, values)) {
          return Result::Ok; // it is gone: its last values stay
        }
      }
      std::copy_n(values.data(), field.width, store.lanes(snapshot) + field.lane);
    }
    return Result::Ok;
  }, &read);
}

auto SpawnableHost::Impl::closeSignalStep() -> Result {
  auto &store = *signalProperties();
  auto result = Result::Ok;
  try {
    if (store.isOpen()) {
      if (valueRoutes) result = refreshOrigins();
      for (auto number = store.stepBegin(); number != store.next() && result == Result::Ok; ++number) {
        result = readSnapshot(number);
      }
    }
  } catch (const std::bad_alloc &) {
    result = Result::InsufficientWork;
  }
  store.closeStep();
  clearOrigins();
  return result;
}

void SpawnableHost::Impl::releaseSignalProperties() noexcept {
  auto &store = *signalProperties();
  if (store.first() == store.next()) return;
  auto oldest = childGameEvents.firstProperties();
  const auto also = [&](std::uint32_t number) {
    if (number != kLbNone && number != kLbOver && (oldest == kLbNone || number < oldest)) oldest = number;
  };
  if (gameIo) {
    also(gameIo->impl_->events.firstProperties());
    if (gameIo->impl_->global) {
      for (const auto &event : static_cast<const NamedIo::GlobalImpl &>(*gameIo->impl_).waiting) also(event.properties);
    }
  }
  store.keepFrom(oldest);
}

auto SpawnableHost::eventProperty(const NamedIoEvent &event, const char *name, double values[16],
                                  std::uint8_t &width, EventPropertyPort *port) const noexcept -> Result {
  width = 0;
  if (!name || !values || event.kind != NamedIoKind::OutputSignal) return Result::InvalidArgument;
  if (event.properties == kLbNone) return Result::NodeNotFound;
  if (event.properties == kLbOver) return Result::QueueRejected;
  if (impl_->operationActive) return Result::Busy;
  const auto *store = impl_->signalProperties();
  const auto *snapshot = store ? store->find(event.properties) : nullptr;
  if (!snapshot) return Result::NotReady;
  return store->layouts[snapshot->sender.layout]->read(name, store->lanes(*snapshot), values, width, port);
}

auto SpawnableHost::outputSignalNames() const -> std::string {
  auto names = std::vector<std::string>{};
  const auto add = [&](std::string name) {
    if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(std::move(name));
  };
  const auto &ports = impl_->packageData.gameIoPorts;
  for (auto index = std::size_t{}; index < ports.size(); ++index) {
    const auto global = std::any_of(impl_->packageData.globals.begin(), impl_->packageData.globals.end(),
                                    [&](const auto &item) { return item.port == index; });
    if (!global && ports[index].kind == static_cast<std::uint8_t>(NamedIoKind::OutputSignal)) add(ports[index].name);
  }
  for (const auto &state : impl_->templates) {
    auto port = ProgramGameIoPort{};
    for (auto index = std::size_t{}; state->program.gameIoPort(index, port); ++index)
      if (port.kind == static_cast<std::uint8_t>(NamedIoKind::OutputSignal)) add(port.name);
  }
  auto out = std::string{};
  for (const auto &name : names) out += (out.empty() ? "" : "\n") + name;
  return out;
}

} // namespace liberafx
