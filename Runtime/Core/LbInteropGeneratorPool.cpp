#include "LbInteropInternal.h"

using namespace liberafx::interop_detail;

LiberaResult LIBERA_INTEROP_CALL libera_generator_pool_create(
    LiberaProgram program, const uint8_t containerId[16], uint32_t maxActive,
    uint64_t memoryBudgetBytes, uint32_t eventCapacity,
    LiberaGeneratorPool *outPool) {
  return libera_generator_pool_create_ex(program, containerId, maxActive,
                                        memoryBudgetBytes, eventCapacity, 16,
                                        outPool);
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_pool_create_ex(
    LiberaProgram program, const uint8_t containerId[16], uint32_t maxActive,
    uint64_t memoryBudgetBytes, uint32_t eventCapacity,
    uint32_t maxCaptureLanes, LiberaGeneratorPool *outPool) {
  if (!outPool || !containerId ||
      memoryBudgetBytes > std::numeric_limits<std::size_t>::max())
    return LIBERA_INVALID_ARGUMENT;
  *outPool = 0;
  return guarded([&]() -> LiberaResult {
    auto found = programs.find(program);
    if (found == programs.end())
      return LIBERA_INVALID_HANDLE;
    auto native = std::make_shared<NativeGeneratorPool>();
    native->owner = found->second;
    std::memcpy(native->containerId.data(), containerId, 16);
    auto result = liberafx::GeneratorPool::createWithCaptureLimit(
        native->owner->program, containerId, maxActive,
        static_cast<std::size_t>(memoryBudgetBytes), eventCapacity,
        maxCaptureLanes, native->pool);
    if (result != liberafx::Result::Ok)
      return toLiberaResult(result);
    if (!nextHandle)
      return LIBERA_INSUFFICIENT_WORK;
    auto handle = nextHandle++;
    generatorPools.emplace(handle, std::move(native));
    *outPool = handle;
    return LIBERA_OK;
  });
}
LiberaResult LIBERA_INTEROP_CALL
libera_generator_pool_release(LiberaGeneratorPool pool) {
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    if (found == generatorPools.end())
      return LIBERA_INVALID_HANDLE;
    if (found->second.use_count() != 1)
      return LIBERA_BUSY;
    generatorPools.erase(found);
    return LIBERA_OK;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_spawn(
    LiberaGeneratorPool pool, double time, const LiberaGeneratorCapture *captures,
    uint32_t count, LiberaGeneratorInstance *outInstance) {
  if (!outInstance || count > 256 || (count && !captures))
    return LIBERA_INVALID_ARGUMENT;
  *outInstance = 0;
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    if (found == generatorPools.end())
      return LIBERA_INVALID_HANDLE;
    auto converted = std::array<liberafx::GeneratorCapture, 256>{};
    for (auto i = 0u; i < count; ++i) {
      if (captures[i].inputSlot > 3 || captures[i].component > 3)
        return LIBERA_INVALID_ARGUMENT;
      std::memcpy(converted[i].nodeId, captures[i].nodeId, 16);
      converted[i].inputSlot = static_cast<std::uint8_t>(captures[i].inputSlot);
      converted[i].component = static_cast<std::uint8_t>(captures[i].component);
      converted[i].value = captures[i].value;
    }
    return toLiberaResult(found->second->pool->spawn(time, converted.data(),
                                                    count, *outInstance));
  });
}
LiberaResult LIBERA_INTEROP_CALL
libera_generator_stop(LiberaGeneratorPool pool, LiberaGeneratorInstance instance) {
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    return found == generatorPools.end()
               ? LIBERA_INVALID_HANDLE
               : toLiberaResult(found->second->pool->stop(instance));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_enqueue_spawn(
    LiberaGeneratorPool pool, double time, const LiberaGeneratorCapture *captures,
    uint32_t count) {
  if (count > 16 || (count && !captures))
    return LIBERA_INVALID_ARGUMENT;
  return libera_generator_enqueue_spawn_ex(pool, time, captures, count);
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_enqueue_spawn_ex(
    LiberaGeneratorPool pool, double time, const LiberaGeneratorCapture *captures,
    uint32_t count) {
  if (count > 256 || (count && !captures))
    return LIBERA_INVALID_ARGUMENT;
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    if (found == generatorPools.end())
      return LIBERA_INVALID_HANDLE;
    auto converted = std::array<liberafx::GeneratorCapture, 256>{};
    for (auto i = 0u; i < count; ++i) {
      if (captures[i].inputSlot > 3 || captures[i].component > 3)
        return LIBERA_INVALID_ARGUMENT;
      std::memcpy(converted[i].nodeId, captures[i].nodeId, 16);
      converted[i].inputSlot = static_cast<std::uint8_t>(captures[i].inputSlot);
      converted[i].component = static_cast<std::uint8_t>(captures[i].component);
      converted[i].value = captures[i].value;
    }
    return toLiberaResult(
        found->second->pool->enqueueSpawn(time, converted.data(), count));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_configure_lifecycle(
    LiberaGeneratorPool pool, const LiberaGeneratorLifecycle *lifecycle) {
  if (!lifecycle ||
      (lifecycle->flags & ~(LIBERA_LIFECYCLE_ON_START | LIBERA_LIFECYCLE_LIFE |
                            LIBERA_LIFECYCLE_DEFERRED_SIGNALS)))
    return LIBERA_INVALID_ARGUMENT;
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    if (found == generatorPools.end())
      return LIBERA_INVALID_HANDLE;
    auto config = liberafx::GeneratorLifecycle{};
    std::memcpy(config.onStartNodeId, lifecycle->onStartNodeId, 16);
    std::memcpy(config.lifeNodeId, lifecycle->lifeNodeId, 16);
    config.hasOnStart = (lifecycle->flags & LIBERA_LIFECYCLE_ON_START) != 0;
    config.hasLife = (lifecycle->flags & LIBERA_LIFECYCLE_LIFE) != 0;
    config.enableDeferredSignals =
        (lifecycle->flags & LIBERA_LIFECYCLE_DEFERRED_SIGNALS) != 0;
    config.instructionBudget = lifecycle->instructionBudget;
    return toLiberaResult(found->second->pool->configureLifecycle(config));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_start(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance) {
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    return found == generatorPools.end()
               ? LIBERA_INVALID_HANDLE
               : toLiberaResult(found->second->pool->start(instance));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_finalize(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance) {
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    return found == generatorPools.end()
               ? LIBERA_INVALID_HANDLE
               : toLiberaResult(found->second->pool->finalize(instance));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_process_spawns(
    LiberaGeneratorPool pool, uint32_t maxCommands, uint32_t *processed) {
  if (!processed)
    return LIBERA_INVALID_ARGUMENT;
  *processed = 0;
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    if (found == generatorPools.end())
      return LIBERA_INVALID_HANDLE;
    auto completed = std::size_t{};
    auto result = found->second->pool->processSpawns(maxCommands, completed);
    *processed = static_cast<uint32_t>(completed);
    return toLiberaResult(result);
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_reset(LiberaGeneratorPool pool) {
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    return found == generatorPools.end()
               ? LIBERA_INVALID_HANDLE
               : toLiberaResult(found->second->pool->reset());
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_set_live(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance,
    const LiberaGeneratorCapture *values, uint32_t count) {
  if (count > 256 || (count && !values))
    return LIBERA_INVALID_ARGUMENT;
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    if (found == generatorPools.end())
      return LIBERA_INVALID_HANDLE;
    auto converted = std::array<liberafx::GeneratorCapture, 256>{};
    for (auto i = 0u; i < count; ++i) {
      if (values[i].inputSlot > 3 || values[i].component > 3)
        return LIBERA_INVALID_ARGUMENT;
      std::memcpy(converted[i].nodeId, values[i].nodeId, 16);
      converted[i].inputSlot = static_cast<std::uint8_t>(values[i].inputSlot);
      converted[i].component = static_cast<std::uint8_t>(values[i].component);
      converted[i].value = values[i].value;
    }
    return toLiberaResult(
        found->second->pool->setLive(instance, converted.data(), count));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_set_captured(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance,
    const LiberaGeneratorCapture *values, uint32_t count) {
  if (count > 256 || (count && !values))
    return LIBERA_INVALID_ARGUMENT;
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    if (found == generatorPools.end())
      return LIBERA_INVALID_HANDLE;
    auto converted = std::array<liberafx::GeneratorCapture, 256>{};
    for (auto i = 0u; i < count; ++i) {
      if (values[i].inputSlot > 3 || values[i].component > 3)
        return LIBERA_INVALID_ARGUMENT;
      std::memcpy(converted[i].nodeId, values[i].nodeId, 16);
      converted[i].inputSlot = static_cast<std::uint8_t>(values[i].inputSlot);
      converted[i].component = static_cast<std::uint8_t>(values[i].component);
      converted[i].value = values[i].value;
    }
    return toLiberaResult(
        found->second->pool->setCaptured(instance, converted.data(), count));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_set_signal_outputs(
    LiberaGeneratorPool pool, const uint8_t *nodeIds, uint32_t count) {
  if (count && !nodeIds)
    return LIBERA_INVALID_ARGUMENT;
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    return found == generatorPools.end()
               ? LIBERA_INVALID_HANDLE
               : toLiberaResult(
                     found->second->pool->setSignalOutputs(nodeIds, count));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_dispatch_signal(
    LiberaGeneratorPool pool, const uint8_t nodeId[16], double time,
    uint32_t instructionBudget) {
  if (!nodeId)
    return LIBERA_INVALID_ARGUMENT;
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    return found == generatorPools.end()
               ? LIBERA_INVALID_HANDLE
               : toLiberaResult(found->second->pool->dispatchSignal(
                     nodeId, time, instructionBudget));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_next_signal_event(
    LiberaGeneratorPool pool, LiberaGeneratorSignalEvent *outEvent,
    uint32_t *hasEvent) {
  if (!outEvent || !hasEvent)
    return LIBERA_INVALID_ARGUMENT;
  *outEvent = {};
  *hasEvent = 0;
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    if (found == generatorPools.end())
      return LIBERA_INVALID_HANDLE;
    auto event = liberafx::GeneratorSignalEvent{};
    if (!found->second->pool->popSignalEvent(event))
      return LIBERA_OK;
    std::memcpy(outEvent->containerId, event.containerId, 16);
    outEvent->instanceId = event.instanceId;
    std::memcpy(outEvent->nodeId, event.nodeId, 16);
    outEvent->time = event.time;
    outEvent->seed = event.seed;
    *hasEvent = 1;
    return LIBERA_OK;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_set_time_context(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double effectTime,
    double frameDelta) {
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    return found == generatorPools.end()
               ? LIBERA_INVALID_HANDLE
               : toLiberaResult(found->second->pool->setTimeContext(
                     instance, effectTime, frameDelta));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_evaluate(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double time) {
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    return found == generatorPools.end()
               ? LIBERA_INVALID_HANDLE
               : toLiberaResult(found->second->pool->evaluate(instance, time));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_next_deferred_signal(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double *outTime,
    uint32_t *hasSignal) {
  if (!outTime || !hasSignal) {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outTime = 0;
  *hasSignal = 0;
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    if (found == generatorPools.end()) {
      return LIBERA_INVALID_HANDLE;
    }
    auto has = false;
    auto result =
        found->second->pool->nextDeferredSignal(instance, *outTime, has);
    if (result == liberafx::Result::Ok) {
      *hasSignal = has ? 1u : 0u;
    }
    return toLiberaResult(result);
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_dispatch_deferred_signal(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance, double time,
    uint32_t instructionBudget) {
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    return found == generatorPools.end()
               ? LIBERA_INVALID_HANDLE
               : toLiberaResult(found->second->pool->dispatchDeferredSignal(
                     instance, time, instructionBudget));
  });
}
LiberaResult LIBERA_INTEROP_CALL
libera_generator_elapsed(LiberaGeneratorPool pool,
                        LiberaGeneratorInstance instance, double *outElapsed) {
  if (!outElapsed) {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outElapsed = 0;
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    return found == generatorPools.end()
               ? LIBERA_INVALID_HANDLE
               : toLiberaResult(
                     found->second->pool->elapsed(instance, *outElapsed));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_owner_destroy(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance,
    const uint8_t nodeId[16], double time, uint32_t instructionBudget) {
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    return found == generatorPools.end()
               ? LIBERA_INVALID_HANDLE
               : toLiberaResult(found->second->pool->ownerDestroy(
                     instance, nodeId, time, instructionBudget));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_generator_lifetime(
    LiberaGeneratorPool pool, LiberaGeneratorInstance instance,
    LiberaLifetimeSample *outSample) {
  if (!outSample)
    return LIBERA_INVALID_ARGUMENT;
  *outSample = {};
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    if (found == generatorPools.end())
      return LIBERA_INVALID_HANDLE;
    auto sample = liberafx::LifetimeSample{};
    auto result = found->second->pool->lifetime(instance, sample);
    if (result == liberafx::Result::Ok)
      *outSample = {sample.age, sample.remaining, sample.normalizedAge,
                    sample.expired ? 1u : 0u,
                    std::isinf(sample.remaining) ? 1u : 0u};
    return toLiberaResult(result);
  });
}
LiberaResult LIBERA_INTEROP_CALL
libera_generator_value(LiberaGeneratorPool pool, LiberaGeneratorInstance instance,
                      const uint8_t nodeId[16], LiberaValue *outValue) {
  if (!nodeId || !outValue)
    return LIBERA_INVALID_ARGUMENT;
  *outValue = {};
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    if (found == generatorPools.end())
      return LIBERA_INVALID_HANDLE;
    auto lanes = std::array<double, 4>{};
    auto width = std::uint8_t{};
    auto result =
        found->second->pool->value(instance, nodeId, lanes.data(), width);
    if (result == liberafx::Result::Ok)
      *outValue = {lanes[0], lanes[1], lanes[2], lanes[3], width, 0};
    return toLiberaResult(result);
  });
}
LiberaResult LIBERA_INTEROP_CALL
libera_generator_next_event(LiberaGeneratorPool pool,
                           LiberaGeneratorEvent *outEvent, uint32_t *hasEvent) {
  if (!outEvent || !hasEvent)
    return LIBERA_INVALID_ARGUMENT;
  *outEvent = {};
  *hasEvent = 0;
  return guarded([&]() -> LiberaResult {
    auto found = generatorPools.find(pool);
    if (found == generatorPools.end())
      return LIBERA_INVALID_HANDLE;
    auto event = liberafx::GeneratorEvent{};
    if (found->second->pool->popEvent(event)) {
      outEvent->kind = static_cast<uint32_t>(event.kind);
      std::memcpy(outEvent->containerId, event.containerId, 16);
      outEvent->instanceId = event.instanceId;
      outEvent->startTime = event.startTime;
      outEvent->seed = event.seed;
      *hasEvent = 1;
    }
    return LIBERA_OK;
  });
}
