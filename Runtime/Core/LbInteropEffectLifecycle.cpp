#include "LbInteropInternal.h"

using namespace liberafx::interop_detail;

LiberaResult LIBERA_INTEROP_CALL libera_effect_start(LiberaInstance instance, double duration, uint32_t infinite,
                                                  const uint8_t onStartNodeId[16], uint32_t instructionBudget,
                                                  LiberaLifetimeSample *outSample) {
  if (!outSample || infinite > 1 || (onStartNodeId && !instructionBudget))
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  auto lifetime = liberafx::Lifetime::infinite();
  if (!infinite && liberafx::Lifetime::finite(duration, lifetime) != liberafx::Result::Ok)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outSample = {};
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (native->rawStarted || native->gameIoStarted)
    {
      return LIBERA_NOT_READY;
    }
    if (!native->lifecycle)
    {
      if (native->gameIo)
      {
        native->lifecycle.emplace(native->instance, *native->gameIo);
      } else
      {
        native->lifecycle.emplace(native->instance);
      }
    }
    auto sample = liberafx::LifetimeSample{};
    auto result = native->lifecycle->start(lifetime, onStartNodeId, instructionBudget, sample);
    if (result == liberafx::Result::Ok)
    {
      *outSample = {sample.age, sample.remaining, sample.normalizedAge, sample.expired ? 1u : 0u,
                    std::isinf(sample.remaining) ? 1u : 0u};
    }
    return toLiberaResult(result);
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_effect_start_captured(LiberaInstance instance, const uint8_t lifeNodeId[16],
                                                           const uint8_t onStartNodeId[16], uint32_t instructionBudget,
                                                           LiberaLifetimeSample *outSample) {
  if (!outSample || !lifeNodeId || (onStartNodeId && !instructionBudget))
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outSample = {};
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (native->rawStarted || native->gameIoStarted)
    {
      return LIBERA_NOT_READY;
    }
    if (!native->lifecycle)
    {
      if (native->gameIo)
      {
        native->lifecycle.emplace(native->instance, *native->gameIo);
      } else
      {
        native->lifecycle.emplace(native->instance);
      }
    }
    auto sample = liberafx::LifetimeSample{};
    auto result = native->lifecycle->startCaptured(lifeNodeId, onStartNodeId, instructionBudget, sample);
    if (result == liberafx::Result::Ok)
    {
      *outSample = {sample.age, sample.remaining, sample.normalizedAge, sample.expired ? 1u : 0u,
                    std::isinf(sample.remaining) ? 1u : 0u};
    }
    return toLiberaResult(result);
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_effect_advance(LiberaInstance instance, double elapsed,
                                                    LiberaLifetimeSample *outSample) {
  if (!outSample)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outSample = {};
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (!native->lifecycle)
    {
      return LIBERA_NOT_READY;
    }
    auto sample = liberafx::LifetimeSample{};
    auto result = native->lifecycle->advance(elapsed, sample);
    if (result == liberafx::Result::Ok)
    {
      *outSample = {sample.age, sample.remaining, sample.normalizedAge, sample.expired ? 1u : 0u,
                    std::isinf(sample.remaining) ? 1u : 0u};
    }
    return toLiberaResult(result);
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_effect_drain(LiberaInstance instance, double elapsed) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    return native->lifecycle ? toLiberaResult(native->lifecycle->drain(elapsed)) : LIBERA_NOT_READY;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_effect_schedule(LiberaInstance instance, double time, uint64_t token) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    return native->lifecycle ? toLiberaResult(native->lifecycle->schedule(time, token)) : LIBERA_NOT_READY;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_effect_next_scheduled(LiberaInstance instance, LiberaScheduledEvent *outEvent,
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
    if (!native->lifecycle)
    {
      return LIBERA_NOT_READY;
    }
    auto event = liberafx::ScheduledEvent{};
    auto has = false;
    auto result = native->lifecycle->nextScheduled(event, has);
    if (result == liberafx::Result::Ok && has)
    {
      *outEvent = {event.time, event.token};
      *hasEvent = 1;
    }
    return toLiberaResult(result);
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_effect_take_scheduled(LiberaInstance instance, LiberaScheduledEvent *outEvent,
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
    if (!native->lifecycle)
    {
      return LIBERA_NOT_READY;
    }
    auto event = liberafx::ScheduledEvent{};
    auto has = false;
    auto result = native->lifecycle->takeScheduled(event, has);
    if (result == liberafx::Result::Ok && has)
    {
      *outEvent = {event.time, event.token};
      *hasEvent = 1;
    }
    return toLiberaResult(result);
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_effect_next_deferred_signal(LiberaInstance instance, double *outTime,
                                                                 uint32_t *hasSignal) {
  if (!outTime || !hasSignal)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outTime = 0;
  *hasSignal = 0;
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (!native->lifecycle)
    {
      return LIBERA_NOT_READY;
    }
    auto time = double{};
    auto has = false;
    auto result = native->lifecycle->nextDeferredSignal(time, has);
    if (result == liberafx::Result::Ok && has)
    {
      *outTime = time;
      *hasSignal = 1;
    }
    return toLiberaResult(result);
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_effect_dispatch_deferred_signal(LiberaInstance instance, double time,
                                                                     uint32_t instructionBudget) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    return native->lifecycle ? toLiberaResult(native->lifecycle->dispatchDeferredSignal(time, instructionBudget))
                             : LIBERA_NOT_READY;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_effect_request_natural_end(LiberaInstance instance) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    return native->lifecycle ? toLiberaResult(native->lifecycle->requestNaturalEnd()) : LIBERA_NOT_READY;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_effect_destroy(LiberaInstance instance, const uint8_t nodeId[16],
                                                    uint32_t instructionBudget) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    return native->lifecycle ? toLiberaResult(native->lifecycle->destroy(nodeId, instructionBudget)) : LIBERA_NOT_READY;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_effect_finish(LiberaInstance instance) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    return native->lifecycle ? toLiberaResult(native->lifecycle->finish()) : LIBERA_NOT_READY;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_effect_stop(LiberaInstance instance) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    return native->lifecycle ? toLiberaResult(native->lifecycle->stop()) : LIBERA_NOT_READY;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_dispatch_signal(LiberaInstance instance, const uint8_t nodeId[16], double time,
                                                     uint32_t instructionBudget) {
  if (!nodeId || !instructionBudget)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (native && native->lifecycle)
    {
      return LIBERA_NOT_READY;
    }
    return native ? toLiberaResult(native->instance.dispatchSignal(nodeId, time, instructionBudget))
                  : LIBERA_INVALID_HANDLE;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_effect_dispatch_signal(LiberaInstance instance, const uint8_t nodeId[16],
                                                            double time, uint32_t instructionBudget) {
  if (!nodeId || !instructionBudget || instructionBudget > 10000)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (!native->lifecycle)
    {
      return LIBERA_NOT_READY;
    }
    auto result = native->lifecycle->validateSignalTime(time);
    return result == liberafx::Result::Ok
               ? toLiberaResult(native->instance.dispatchSignal(nodeId, time, instructionBudget))
               : toLiberaResult(result);
  });
}
