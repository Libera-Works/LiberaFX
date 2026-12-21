#include "LbInteropInternal.h"

using namespace liberafx::interop_detail;

LiberaResult LIBERA_INTEROP_CALL libera_instance_create(LiberaProgram program, LiberaInstance *outInstance) {
  if (!outInstance)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outInstance = 0;
  return guarded([&]() -> LiberaResult {
    auto found = programs.find(program);
    if (found == programs.end())
    {
      return LIBERA_INVALID_HANDLE;
    }
    auto native = std::make_unique<NativeInstance>();
    native->owner = found->second;
    const auto &core = native->owner->program;
    native->work = decltype(native->work){AlignedAllocator<double>{core.workAlignment()}};
    native->defaults = decltype(native->defaults){AlignedAllocator<double>{core.defaultsAlignment()}};
    native->work.resize((core.workBytes() + sizeof(double) - 1) / sizeof(double));
    native->defaults.resize(core.parameterValueCount());
    if ((!native->work.empty() &&
         reinterpret_cast<std::uintptr_t>(native->work.data()) % native->work.get_allocator().alignment != 0) ||
        (!native->defaults.empty() &&
         reinterpret_cast<std::uintptr_t>(native->defaults.data()) % native->defaults.get_allocator().alignment != 0))
    {
      return LIBERA_INTERNAL_ERROR;
    }
    native->values.resize(core.nodeCount());
    native->parameters.resize(core.parameterValueCount());
    auto result = native->instance.initialize(core, native->work.data(), native->work.size(), native->defaults.data(),
                                              native->defaults.size());
    if (result != liberafx::Result::Ok)
    {
      return toLiberaResult(result);
    }
    if (!nextHandle)
    {
      return LIBERA_INSUFFICIENT_WORK;
    }
    auto handle = nextHandle++;
    instances.emplace(handle, std::move(native));
    *outInstance = handle;
    return LIBERA_OK;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_instance_release(LiberaInstance instance) {
  return guarded([&]() -> LiberaResult { return instances.erase(instance) ? LIBERA_OK : LIBERA_INVALID_HANDLE; });
}
LiberaResult LIBERA_INTEROP_CALL libera_instance_set_time_context(LiberaInstance instance, double effectTime,
                                                               double frameDelta) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    return native ? toLiberaResult(native->instance.setTimeContext(effectTime, frameDelta)) : LIBERA_INVALID_HANDLE;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_instance_set_quality(LiberaInstance instance, uint8_t availability, uint8_t tier,
                                                          uint8_t source, uint64_t frameSerial) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    auto snapshot = liberafx::HostQualitySnapshot{static_cast<liberafx::HostQualityAvailability>(availability),
                                                  static_cast<liberafx::HostQualityTier>(tier),
                                                  static_cast<liberafx::HostQualitySource>(source), frameSerial};
    return native ? toLiberaResult(native->instance.setHostQuality(snapshot)) : LIBERA_INVALID_HANDLE;
  });
}

LiberaResult LIBERA_INTEROP_CALL libera_bind_value(LiberaInstance instance, const uint8_t nodeId[16],
                                                LiberaBinding *outBinding) {
  if (!nodeId || !outBinding)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outBinding = 0;
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    auto handle = liberafx::ValueHandle{};
    auto result = native->instance.bindValue(nodeId, handle);
    if (result != liberafx::Result::Ok)
    {
      return toLiberaResult(result);
    }
    for (auto i = std::size_t{}; i < native->valueCount; ++i)
    {
      if (native->values[i].nodeIndex == handle.nodeIndex)
      {
        *outBinding = static_cast<LiberaBinding>(i + 1);
        return LIBERA_OK;
      }
    }
    if (native->valueCount == native->values.size())
    {
      return LIBERA_INSUFFICIENT_WORK;
    }
    native->values[native->valueCount++] = handle;
    *outBinding = static_cast<LiberaBinding>(native->valueCount);
    return LIBERA_OK;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_bind_parameter(LiberaInstance instance, const uint8_t nodeId[16],
                                                    uint32_t inputSlot, uint32_t component, LiberaBinding *outBinding) {
  if (!nodeId || !outBinding || inputSlot > 3 || component > 3)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outBinding = 0;
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    auto handle = liberafx::ParameterHandle{};
    auto result = native->instance.bindParameter(nodeId, static_cast<uint8_t>(inputSlot),
                                                 static_cast<uint8_t>(component), handle);
    if (result != liberafx::Result::Ok)
    {
      return toLiberaResult(result);
    }
    for (auto i = std::size_t{}; i < native->parameterCount; ++i)
    {
      const auto &other = native->parameters[i];
      if (other.nodeIndex == handle.nodeIndex && other.inputSlot == inputSlot && other.component == component)
      {
        *outBinding = static_cast<LiberaBinding>(i + 1);
        return LIBERA_OK;
      }
    }
    if (native->parameterCount == native->parameters.size())
    {
      return LIBERA_INSUFFICIENT_WORK;
    }
    native->parameters[native->parameterCount++] = handle;
    *outBinding = static_cast<LiberaBinding>(native->parameterCount);
    return LIBERA_OK;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_value_type(LiberaInstance instance, LiberaBinding binding, LiberaValueType *outType) {
  if (!outType)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outType = LIBERA_VALUE_TYPE_UNKNOWN;
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native || !binding || binding > native->valueCount)
    {
      return LIBERA_INVALID_HANDLE;
    }
    auto type = liberafx::ValueType::None;
    auto result = native->owner->program.valueType(native->values[binding - 1].nodeIndex, type);
    if (result != liberafx::Result::Ok)
    {
      return toLiberaResult(result);
    }
    *outType = static_cast<LiberaValueType>(type);
    return LIBERA_OK;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_parameter_type(LiberaInstance instance, LiberaBinding binding,
                                                    LiberaValueType *outType) {
  if (!outType)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outType = LIBERA_VALUE_TYPE_UNKNOWN;
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native || !binding || binding > native->parameterCount)
    {
      return LIBERA_INVALID_HANDLE;
    }
    return parameterValueType(*native, native->parameters[binding - 1], *outType);
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_value_read_int32(LiberaInstance instance, LiberaBinding binding, int32_t *outValue) {
  if (!outValue)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outValue = 0;
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native || !binding || binding > native->valueCount)
    {
      return LIBERA_INVALID_HANDLE;
    }
    auto value = std::int32_t{};
    auto result = native->instance.valueInt32(native->values[binding - 1], value);
    if (result == liberafx::Result::Ok)
    {
      *outValue = value;
    }
    return toLiberaResult(result);
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_parameter_get_int32(LiberaInstance instance, LiberaBinding binding,
                                                         int32_t *outValue) {
  if (!outValue)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  *outValue = 0;
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native || !binding || binding > native->parameterCount)
    {
      return LIBERA_INVALID_HANDLE;
    }
    auto type = LIBERA_VALUE_TYPE_UNKNOWN;
    auto result = parameterValueType(*native, native->parameters[binding - 1], type);
    if (result != LIBERA_OK)
    {
      return result;
    }
    if (type != LIBERA_VALUE_TYPE_INT32)
    {
      return LIBERA_INVALID_VALUE_TYPE;
    }
    auto value = 0.0;
    result = toLiberaResult(native->instance.parameter(native->parameters[binding - 1], value));
    if (result != LIBERA_OK)
    {
      return result;
    }
    if (!std::isfinite(value))
    {
      return LIBERA_NON_FINITE;
    }
    if (std::trunc(value) != value || value < std::numeric_limits<std::int32_t>::min() ||
        value > std::numeric_limits<std::int32_t>::max())
    {
      return LIBERA_INVALID_VALUE_TYPE;
    }
    *outValue = static_cast<std::int32_t>(value);
    return LIBERA_OK;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_parameter_set_int32(LiberaInstance instance, LiberaBinding binding, int32_t value) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native || !binding || binding > native->parameterCount)
    {
      return LIBERA_INVALID_HANDLE;
    }
    return toLiberaResult(native->instance.setParameterInt32(native->parameters[binding - 1], value));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_parameter_get(LiberaInstance instance, LiberaBinding binding, double *outValue) {
  if (!outValue)
  {
    return LIBERA_INVALID_ARGUMENT;
  }
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native || !binding || binding > native->parameterCount)
    {
      return LIBERA_INVALID_HANDLE;
    }
    return toLiberaResult(native->instance.parameter(native->parameters[binding - 1], *outValue));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_parameter_set(LiberaInstance instance, LiberaBinding binding, double value) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native || !binding || binding > native->parameterCount)
    {
      return LIBERA_INVALID_HANDLE;
    }
    return toLiberaResult(native->instance.setParameter(native->parameters[binding - 1], value));
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_values_read(LiberaInstance instance, const LiberaBinding *bindings, uint32_t count,
                                                 LiberaValue *outValues) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    auto result = checkValues(*native, bindings, count, outValues);
    return result == LIBERA_OK ? readValues(*native, bindings, count, outValues) : result;
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_evaluate(LiberaInstance instance, double time, const LiberaBinding *bindings,
                                              uint32_t count, LiberaValue *outValues) {
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
#if defined(_WIN32)
    if (native->executionDebug)
    {
      return LIBERA_BUSY;
    }
#endif
    if (native->lifecycle)
    {
      return LIBERA_NOT_READY;
    }
    auto result = checkValues(*native, bindings, count, outValues);
    if (result != LIBERA_OK)
    {
      return result;
    }
    auto update = native->instance.updateAsync(time, inlineEnqueue, nullptr);
    if (update != liberafx::Result::Ok)
    {
      return toLiberaResult(update);
    }
    native->rawStarted = true;
    update = native->instance.result();
    if (update == liberafx::Result::Ok)
    {
      update = native->instance.dispatchGeneratedSignals(10000);
    }
    return update == liberafx::Result::Ok ? readValues(*native, bindings, count, outValues) : toLiberaResult(update);
  });
}
LiberaResult LIBERA_INTEROP_CALL libera_debug_attach(LiberaInstance instance, const char *invitation) {
#if defined(_WIN32)
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (!invitation)
    {
      return LIBERA_INVALID_ARGUMENT;
    }
    if (native->lifecycle || native->gameIo)
    {
      return LIBERA_NOT_READY;
    }
    if (native->executionDebug)
    {
      return LIBERA_BUSY;
    }
    auto &bytes = native->owner->bytes;
    auto candidate = std::make_unique<liberafx::host::WindowsExecutionDebugWorker>(
        native->instance, liberafx::host::ExecutionDebugProtocol::programIdentity(bytes.data(), bytes.size()));
    auto result = candidate->start(invitation);
    if (result == liberafx::Result::Ok)
    {
      native->executionDebug = std::move(candidate);
    }
    return toLiberaResult(result);
  });
#else
  (void)instance;
  (void)invitation;
  return LIBERA_UNSUPPORTED_BINARY;
#endif
}
LiberaResult LIBERA_INTEROP_CALL libera_debug_schedule(LiberaInstance instance, double time) {
#if defined(_WIN32)
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (!native->executionDebug || native->lifecycle || native->gameIo)
    {
      return LIBERA_NOT_READY;
    }
    auto result = native->executionDebug->schedule(time);
    if (result == liberafx::Result::Ok)
    {
      native->rawStarted = true;
    }
    return toLiberaResult(result);
  });
#else
  (void)instance;
  (void)time;
  return LIBERA_UNSUPPORTED_BINARY;
#endif
}
LiberaResult LIBERA_INTEROP_CALL libera_debug_finish(LiberaInstance instance, const LiberaBinding *bindings, uint32_t count,
                                                  LiberaValue *outValues) {
#if defined(_WIN32)
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    if (!native->executionDebug)
    {
      return LIBERA_NOT_READY;
    }
    auto validated = checkValues(*native, bindings, count, outValues);
    if (validated != LIBERA_OK)
    {
      return validated;
    }
    auto result = native->executionDebug->finish();
    return result == liberafx::Result::Ok ? readValues(*native, bindings, count, outValues) : toLiberaResult(result);
  });
#else
  (void)instance;
  (void)bindings;
  (void)count;
  (void)outValues;
  return LIBERA_UNSUPPORTED_BINARY;
#endif
}
LiberaResult LIBERA_INTEROP_CALL libera_debug_detach(LiberaInstance instance) {
#if defined(_WIN32)
  return guarded([&]() -> LiberaResult {
    auto native = findInstance(instance);
    if (!native)
    {
      return LIBERA_INVALID_HANDLE;
    }
    native->executionDebug.reset();
    return LIBERA_OK;
  });
#else
  (void)instance;
  return LIBERA_UNSUPPORTED_BINARY;
#endif
}
