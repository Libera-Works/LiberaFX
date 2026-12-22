#include "LbInteropInternal.h"
#include "liberafx/engine/Package/LbFormatVersions.h"

using namespace liberafx::interop_detail;

LiberaResult LIBERA_INTEROP_CALL libera_game_io_configure(LiberaInstance instance, uint32_t eventCapacity,
                                                       const uint8_t containerId[16], uint64_t instanceId) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (native->lifecycle || native->gameIo || native->owner->program.version() != liberafx::formatVersions::kLbVfxProgram)
    {
      return LIBERA_INVALID_VALUE_TYPE;
    }
    auto converted = std::vector<liberafx::NamedIoPort>{};
    auto count = native->owner->program.gameIoPortCount();
    converted.reserve(count);
    for (auto index = std::size_t{}; index < count; ++index)
    {
      auto port = liberafx::ProgramGameIoPort{};
      if (!native->owner->program.gameIoPort(index, port) || port.kind > 5)
      {
        return LIBERA_INVALID_BINARY;
      }
      auto item = liberafx::NamedIoPort{};
      item.name = port.name;
      item.kind = static_cast<liberafx::NamedIoKind>(port.kind);
      std::memcpy(item.nodeId, port.nodeId, 16);
      std::memcpy(item.additionalNodeIds, port.additionalNodeIds, sizeof(item.additionalNodeIds));
      item.width = port.width;
      item.isColor = port.isColor != 0;
      item.isWorld = port.isWorld != 0;
      item.signalValue = port.signalValue != 0;
      item.signalPosition = port.signalPosition;
      item.nodeCount = port.nodeCount;
      converted.push_back(item);
    }
    auto identity = liberafx::NamedIoIdentity{};
    if (containerId)
    {
      std::memcpy(identity.containerId, containerId, 16);
    }
    identity.instanceId = instanceId;
    auto result = liberafx::NamedIo::create(native->instance, converted.data(), converted.size(), eventCapacity,
                                            native->gameIo, identity);
    return toLiberaResult(result);
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_game_io_set_property(LiberaInstance instance, const char *name,
                                                          const double *values, uint32_t width) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (!native->gameIo)
    {
      return LIBERA_NOT_READY;
    }
    return toLiberaResult(native->gameIo->setProperty(name, values, width));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_game_io_set_owner_matrix(LiberaInstance instance, const double values[12]) {
  if (!values)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (!native->gameIo)
    {
      return LIBERA_NOT_READY;
    }
    return toLiberaResult(native->gameIo->setOwnerMatrix(values, 12));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_game_io_start(LiberaInstance instance, double time, const uint8_t onStartNodeId[16],
                                                   uint32_t instructionBudget) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (!native->gameIo)
    {
      return LIBERA_NOT_READY;
    }
    if (native->lifecycle)
    {
      return LIBERA_NOT_READY;
    }
    native->gameIoStarted = true;
    return toLiberaResult(native->gameIo->start(time, onStartNodeId, instructionBudget));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_game_io_update(LiberaInstance instance, double time) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (!native->gameIo)
    {
      return LIBERA_NOT_READY;
    }
    if (native->lifecycle)
    {
      return LIBERA_NOT_READY;
    }
    return toLiberaResult(native->gameIo->update(time));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_game_io_fire_signal(LiberaInstance instance, const char *name, double time,
                                                         uint32_t instructionBudget) {
  return libera_game_io_fire_signal_value(instance, name, nullptr, 0, time, instructionBudget);
}
LiberaResult LIBERA_INTEROP_CALL libera_game_io_fire_signal_value(LiberaInstance instance, const char *name,
                                                               const double *values, uint32_t width, double time,
                                                               uint32_t instructionBudget) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (!native->gameIo)
    {
      return LIBERA_NOT_READY;
    }
    if (native->lifecycle)
    {
      auto status = native->lifecycle->validateSignalTime(time);
      if (status != liberafx::Result::Ok)
      {
        return toLiberaResult(status);
      }
    }
    return toLiberaResult(native->gameIo->fireSignal(name, values, width, time, instructionBudget));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_game_io_publish_properties(LiberaInstance instance) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (!native->gameIo)
    {
      return LIBERA_NOT_READY;
    }
    return toLiberaResult(native->gameIo->publishProperties());
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_game_io_next_event(LiberaInstance instance, LiberaGameIoEvent *outEvent,
                                                        uint32_t *hasEvent) {
  if (!outEvent || !hasEvent)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outEvent = {};
  *hasEvent = 0;
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (!native->gameIo)
    {
      return LIBERA_NOT_READY;
    }
    auto event = liberafx::NamedIoEvent{};
    if (!native->gameIo->popEvent(event))
    {
      return LIBERA_OK;
    }
    std::memcpy(outEvent->containerId, event.identity.containerId, 16);
    outEvent->instanceId = event.identity.instanceId;
    outEvent->portIndex = event.portIndex;
    outEvent->kind = static_cast<uint8_t>(event.kind);
    outEvent->width = event.width;
    outEvent->isColor = event.isColor ? 1 : 0;
    std::copy(std::begin(event.values), std::end(event.values), outEvent->values);
    std::copy(std::begin(event.position), std::end(event.position), outEvent->position);
    *hasEvent = 1;
    return LIBERA_OK;
  });
}
