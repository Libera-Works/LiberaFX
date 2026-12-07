// Instance values and parameters: binding, validation, reads and writes.
#include "LbVfxRuntimeValueInternal.h"

#include <new>
#include <vector>

namespace liberafx {
using namespace vfx_runtime_detail;

auto Instance::bindValue(const std::uint8_t nodeId[16],
                         ValueHandle &out) const noexcept -> Result {
  auto profileScope = ProfileScope(profiling_, ProfileEvent::Bind,
                                   noProfileNode, profiling_.accessors);
  if (program_ == nullptr || nodeId == nullptr) {
    return Result::InvalidArgument;
  }
  for (auto index = std::uint32_t{0}; index < program_->nodeCount_; ++index) {
    if (std::memcmp(instruction(program_->bytes_, program_->version_, index),
                    nodeId, 16) == 0) {
      auto node = instruction(program_->bytes_, program_->version_, index);
      auto width = program_->version_ == 1 ? 1 : node[17];
      if (program_->version_ >= 3 && node[16] == customSignalOpcode) {
        return Result::InvalidValueType;
      }
      out = {program_, generation_, program_->generation_, index,
             static_cast<std::uint8_t>(width)};
      return Result::Ok;
    }
  }
  return Result::NodeNotFound;
}

auto Instance::bindParameter(const std::uint8_t nodeId[16],
                             std::uint8_t inputSlot, std::uint8_t component,
                             ParameterHandle &out) const noexcept -> Result {
  auto profileScope = ProfileScope(profiling_, ProfileEvent::Bind,
                                   noProfileNode, profiling_.accessors);
  if (program_ == nullptr || nodeId == nullptr) {
    return Result::InvalidArgument;
  }
  for (auto index = std::uint32_t{0}; index < program_->nodeCount_; ++index) {
    if (std::memcmp(instruction(program_->bytes_, program_->version_, index),
                    nodeId, 16) == 0) {
      auto current = instruction(program_->bytes_, program_->version_, index);
      auto laneCount = std::uint8_t{0};
      if (program_->version_ >= 3 && (current[16] == customParameterOpcode ||
                                      current[16] == customSignalOpcode)) {
        laneCount =
            inputSlot < current[18]
                ? program_->bindings_[index].descriptor->inputWidths[inputSlot]
                : 0;
      } else {
        auto opcode = current[16];
        auto width = program_->version_ == 1 ? 1u : current[17];
        if (program_->version_ == 1) {
          laneCount = (inputSlot == 0 &&
                       (opcode == 1 || (opcode >= 3 && opcode <= 6))) ||
                              (inputSlot == 1 && opcode >= 3 && opcode <= 6)
                          ? 1
                          : 0;
        } else if (inputSlot == 0) {
          if (opcode == enumValueOpcode) {
            laneCount = 1;
          }
          if (opcode == 1 || (opcode >= 7 && opcode <= 10) ||
              (opcode >= 3 && opcode <= 6) || (opcode >= 11 && opcode <= 22)) {
            laneCount = width;
          } else if (opcode == 29 || opcode == 30 || opcode == 32) {
            laneCount = 1;
          } else if (opcode >= 35 && opcode <= 37) {
            laneCount = width;
          } else if (opcode == int32Opcode ||
                     (opcode >= int32AddOpcode &&
                      opcode <= int32DivideOpcode) ||
                     opcode == floatToInt32Opcode ||
                     opcode == int32ToFloatOpcode) {
            laneCount = 1;
          }
        } else if ((opcode >= 3 && opcode <= 6) ||
                   (opcode >= 11 && opcode <= 22)) {
          laneCount = width;
        } else if (inputSlot == 1 && opcode >= int32AddOpcode &&
                   opcode <= int32DivideOpcode) {
          laneCount = 1;
        }
      }
      if (component >= laneCount) {
        return Result::InvalidValueType;
      }
      out = {program_, generation_, program_->generation_,
             index,    inputSlot,   component};
      return Result::Ok;
    }
  }
  return Result::NodeNotFound;
}

auto Instance::validateParameter(const Program &program,
                                 const std::uint8_t nodeId[16],
                                 std::uint8_t inputSlot, std::uint8_t component,
                                 bool isInt32, std::int32_t intValue,
                                 double floatValue) noexcept -> Result {
  if (program.bytes_ == nullptr || nodeId == nullptr) {
    return Result::InvalidArgument;
  }
  try {
    auto defaults = std::vector<double>(program.parameterValueCount());
    auto probe = Instance{};
    probe.program_ = &program;
    probe.defaults_ = defaults.data();
    probe.generation_ = 1;
    auto handle = ParameterHandle{};
    auto result = probe.bindParameter(nodeId, inputSlot, component, handle);
    if (result != Result::Ok) {
      return result;
    }
    return isInt32 ? probe.setParameterInt32(handle, intValue)
                   : probe.setParameter(handle, floatValue);
  } catch (const std::bad_alloc &) {
    return Result::InsufficientWork;
  }
}

auto Instance::defaultParameter(const Program &program,
                                const std::uint8_t nodeId[16],
                                std::uint8_t inputSlot, std::uint8_t component,
                                double &out) noexcept -> Result {
  if (program.bytes_ == nullptr || nodeId == nullptr) {
    return Result::InvalidArgument;
  }
  auto probe = Instance{};
  probe.program_ = &program;
  probe.generation_ = 1;
  auto handle = ParameterHandle{};
  auto result = probe.bindParameter(nodeId, inputSlot, component, handle);
  return result == Result::Ok ? probe.parameter(handle, out) : result;
}

auto Instance::bindSignal(const std::uint8_t nodeId[16],
                          SignalHandle &out) const noexcept -> Result {
  auto profileScope = ProfileScope(profiling_, ProfileEvent::Bind,
                                   noProfileNode, profiling_.accessors);
  if (program_ == nullptr || program_->version_ < 3 || nodeId == nullptr) {
    return Result::InvalidArgument;
  }
  for (auto index = std::uint32_t{0}; index < program_->nodeCount_; ++index) {
    if (std::memcmp(instruction(program_->bytes_, program_->version_, index),
                    nodeId, 16) == 0) {
      if (instruction(program_->bytes_, program_->version_, index)[16] !=
          customSignalOpcode) {
        return Result::InvalidValueType;
      }
      out = {program_, generation_, program_->generation_, index};
      return Result::Ok;
    }
  }
  return Result::NodeNotFound;
}

auto Instance::value(const ValueHandle &handle, double out[4]) const noexcept
    -> Result {
  auto profileScope = ProfileScope(profiling_, ProfileEvent::ReadValue,
                                   handle.nodeIndex, profiling_.accessors);
  if (out == nullptr) {
    return Result::InvalidArgument;
  }
  if (program_ == nullptr || handle.programIdentity != program_ ||
      handle.generation != generation_ ||
      handle.programGeneration != program_->generation_ ||
      handle.nodeIndex >= program_->nodeCount_) {
    return Result::InvalidHandle;
  }
  if (handle.componentCount == 0 || handle.componentCount > 4) {
    return Result::InvalidHandle;
  }
  auto node =
      instruction(program_->bytes_, program_->version_, handle.nodeIndex);
  if ((program_->version_ >= 3 && node[16] == customSignalOpcode) ||
      handle.componentCount != (program_->version_ == 1 ? 1 : node[17])) {
    return Result::InvalidHandle;
  }
  auto status = result();
  if (status != Result::Ok) {
    return status;
  }
  auto base = handle.nodeIndex * (program_->version_ == 1 ? 1 : 4);
  for (auto lane = 0u; lane < handle.componentCount; ++lane) {
    out[lane] = work_[base + lane];
  }
  for (auto lane = handle.componentCount; lane < 4; ++lane) {
    out[lane] = 0;
  }
  return Result::Ok;
}

auto Instance::valueInt32(const ValueHandle &handle,
                          std::int32_t &out) const noexcept -> Result {
  auto values = std::array<double, 4>{};
  auto status = value(handle, values.data());
  if (status != Result::Ok) {
    return status;
  }
  auto type = ValueType::None;
  status = program_->valueType(handle.nodeIndex, type);
  if (status != Result::Ok) {
    return status;
  }
  if (type != ValueType::Int32 || handle.componentCount != 1) {
    return Result::InvalidValueType;
  }
  return int32FromDouble(values[0], out);
}

auto Instance::parameter(const ParameterHandle &handle,
                         double &out) const noexcept -> Result {
  auto profileScope = ProfileScope(profiling_, ProfileEvent::ReadParameter,
                                   handle.nodeIndex, profiling_.accessors);
  if (phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (program_ == nullptr || handle.programIdentity != program_ ||
      handle.generation != generation_ ||
      handle.programGeneration != program_->generation_ ||
      handle.nodeIndex >= program_->nodeCount_) {
    return Result::InvalidHandle;
  }
  auto node =
      instruction(program_->bytes_, program_->version_, handle.nodeIndex);
  auto valid = false;
  if (program_->version_ >= 3 &&
      (node[16] == customParameterOpcode || node[16] == customSignalOpcode)) {
    auto descriptor = program_->bindings_[handle.nodeIndex].descriptor;
    valid = descriptor != nullptr && handle.inputSlot < node[18] &&
            handle.component < descriptor->inputWidths[handle.inputSlot];
  } else {
    auto opcode = node[16];
    auto width = program_->version_ == 1 ? 1u : node[17];
    auto laneCount = 0u;
    if (program_->version_ == 1) {
      if ((handle.inputSlot == 0 &&
           (opcode == 1 || (opcode >= 3 && opcode <= 6))) ||
          (handle.inputSlot == 1 && opcode >= 3 && opcode <= 6)) {
        laneCount = 1;
      }
    } else if (handle.inputSlot == 0) {
      if (opcode == enumValueOpcode) {
        laneCount = 1;
      }
      if (opcode == 1 || (opcode >= 7 && opcode <= 10) ||
          (opcode >= 3 && opcode <= 6) || (opcode >= 11 && opcode <= 22)) {
        laneCount = width;
      } else if (opcode == 29 || opcode == 30 || opcode == 32) {
        laneCount = 1;
      } else if (opcode >= 35 && opcode <= 37) {
        laneCount = width;
      } else if (opcode == int32Opcode ||
                 (opcode >= int32AddOpcode && opcode <= int32DivideOpcode) ||
                 opcode == floatToInt32Opcode || opcode == int32ToFloatOpcode) {
        laneCount = 1;
      }
    } else if (handle.inputSlot == 1 &&
               ((opcode >= 3 && opcode <= 6) ||
                (opcode >= 11 && opcode <= 22) ||
                (opcode >= int32AddOpcode && opcode <= int32DivideOpcode))) {
      laneCount = width;
    }
    valid = handle.inputSlot <= 1 && handle.component < laneCount;
  }
  if (!valid) {
    return Result::InvalidHandle;
  }
  if (program_->version_ == 1) {
    out = defaults_ == nullptr
              ? readDouble(node + (handle.inputSlot == 0 ? 28 : 36))
              : defaults_[handle.nodeIndex * 2 + handle.inputSlot];
  } else if (program_->version_ >= 3 && (node[16] == customParameterOpcode ||
                                         node[16] == customSignalOpcode)) {
    out = defaults_ == nullptr
              ? readDouble(node + 80 + handle.inputSlot * 32 +
                           handle.component * 8)
              : defaults_[handle.nodeIndex * 16 + handle.inputSlot * 4 +
                          handle.component];
  } else {
    out =
        defaults_ == nullptr
            ? readDouble(node + (handle.inputSlot == 0 ? 32 : 64) +
                         handle.component * 8)
            : defaults_[handle.nodeIndex * (program_->version_ >= 3 ? 16 : 8) +
                        handle.inputSlot * 4 + handle.component];
  }
  return Result::Ok;
}

auto Instance::setParameter(const ParameterHandle &handle,
                            double value) noexcept -> Result {
  auto profileScope = ProfileScope(profiling_, ProfileEvent::WriteParameter,
                                   handle.nodeIndex, profiling_.accessors);
  if (dispatching_) {
    return Result::Busy;
  }
  if (phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (program_ == nullptr || defaults_ == nullptr ||
      handle.programIdentity != program_ || handle.generation != generation_ ||
      handle.programGeneration != program_->generation_ ||
      handle.nodeIndex >= program_->nodeCount_) {
    return Result::InvalidHandle;
  }
  if (!std::isfinite(value)) {
    return Result::NonFinite;
  }
  auto node =
      instruction(program_->bytes_, program_->version_, handle.nodeIndex);
  if (program_->version_ >= 10 && handle.inputSlot < 4 &&
      valueTypeRecord(program_->bytes_, program_->valueTypeMetadataOffset_,
                      handle.nodeIndex)[2 + handle.inputSlot] ==
          valueTypeInt32 &&
      !validInt32(value)) {
    return Result::InvalidValueType;
  }
  if (node[16] == enumValueOpcode &&
      (handle.inputSlot != 0 || handle.component != 0 ||
       std::trunc(value) != value ||
       value < std::numeric_limits<std::int32_t>::min() ||
       value > std::numeric_limits<std::int32_t>::max())) {
    return Result::InvalidValueType;
  }
  if (program_->version_ >= 3 &&
      (node[16] == customParameterOpcode || node[16] == customSignalOpcode)) {
    auto descriptor = program_->bindings_[handle.nodeIndex].descriptor;
    if (descriptor == nullptr || handle.inputSlot >= node[18] ||
        handle.component >= descriptor->inputWidths[handle.inputSlot]) {
      return Result::InvalidHandle;
    }
    if (descriptor->inputIsColor[handle.inputSlot] != 0 &&
        (value < 0 || (handle.component == 3 && value > 1))) {
      return Result::InvalidValueType;
    }
    defaults_[handle.nodeIndex * 16 + handle.inputSlot * 4 + handle.component] =
        value;
  } else {
    auto opcode = node[16];
    auto width = program_->version_ == 1 ? 1u : node[17];
    auto laneCount = 0u;
    if (program_->version_ == 1) {
      if ((handle.inputSlot == 0 &&
           (opcode == 1 || (opcode >= 3 && opcode <= 6))) ||
          (handle.inputSlot == 1 && opcode >= 3 && opcode <= 6)) {
        laneCount = 1;
      }
    } else if (handle.inputSlot == 0) {
      if (opcode == enumValueOpcode) {
        laneCount = 1;
      }
      if (opcode == 1 || (opcode >= 7 && opcode <= 10) ||
          (opcode >= 3 && opcode <= 6) || (opcode >= 11 && opcode <= 22)) {
        laneCount = width;
      } else if (opcode == 29 || opcode == 30 || opcode == 32) {
        laneCount = 1;
      } else if (opcode >= 35 && opcode <= 37) {
        laneCount = width;
      } else if (opcode == int32Opcode ||
                 (opcode >= int32AddOpcode && opcode <= int32DivideOpcode) ||
                 opcode == floatToInt32Opcode || opcode == int32ToFloatOpcode) {
        laneCount = 1;
      }
    } else if (handle.inputSlot == 1 &&
               ((opcode >= 3 && opcode <= 6) ||
                (opcode >= 11 && opcode <= 22) ||
                (opcode >= int32AddOpcode && opcode <= int32DivideOpcode))) {
      laneCount = width;
    }
    if (handle.inputSlot > 1 || handle.component >= laneCount) {
      return Result::InvalidHandle;
    }
    if (program_->version_ == 1) {
      defaults_[handle.nodeIndex * 2 + handle.inputSlot] = value;
    } else {
      defaults_[handle.nodeIndex * (program_->version_ >= 3 ? 16 : 8) +
                handle.inputSlot * 4 + handle.component] = value;
    }
  }
  return Result::Ok;
}

auto Instance::setParameterInt32(const ParameterHandle &handle,
                                 std::int32_t value) noexcept -> Result {
  auto currentValue = 0.0;
  auto status = parameter(handle, currentValue);
  if (status != Result::Ok) {
    return status;
  }
  if (program_ == nullptr || program_->version_ < 10 || handle.inputSlot >= 4) {
    return Result::InvalidValueType;
  }
  auto type = valueTypeRecord(program_->bytes_, program_->valueTypeMetadataOffset_,
                              handle.nodeIndex)[2 + handle.inputSlot];
  if (type != valueTypeInt32 && type != valueTypeEnum) {
    return Result::InvalidValueType;
  }
  return setParameter(handle, static_cast<double>(value));
}

auto Instance::setParameter(const std::uint8_t nodeId[16],
                            std::uint8_t inputSlot, std::uint8_t component,
                            double value) noexcept -> Result {
  auto profileScope = ProfileScope(profiling_, ProfileEvent::WriteParameter,
                                   noProfileNode, profiling_.accessors);
  if (dispatching_) {
    return Result::Busy;
  }
  if (phase_.load(std::memory_order_acquire) == Phase::Running) {
    return Result::Busy;
  }
  if (program_ == nullptr || defaults_ == nullptr || nodeId == nullptr ||
      inputSlot > (program_->version_ >= 3 ? 3 : 1)) {
    return Result::InvalidArgument;
  }
  if (!std::isfinite(value)) {
    return Result::NonFinite;
  }
  for (auto index = std::uint32_t{0}; index < program_->nodeCount_; ++index) {
    auto current = instruction(program_->bytes_, program_->version_, index);
    if (std::memcmp(current, nodeId, 16) != 0) {
      continue;
    }
    auto opcode = current[16];
    if (program_->version_ >= 10 &&
        valueTypeRecord(program_->bytes_, program_->valueTypeMetadataOffset_,
                        index)[2 + inputSlot] == valueTypeInt32 &&
        !validInt32(value)) {
      return Result::InvalidValueType;
    }
    if (program_->version_ >= 3 &&
        (opcode == customParameterOpcode || opcode == customSignalOpcode)) {
      if (inputSlot >= current[18] || component >= 4) {
        return Result::InvalidValueType;
      }
      auto descriptor = program_->bindings_[index].descriptor;
      if (descriptor == nullptr ||
          component >= descriptor->inputWidths[inputSlot]) {
        return Result::InvalidValueType;
      }
      if (descriptor->inputIsColor[inputSlot] != 0 &&
          (value < 0 || (component == 3 && value > 1))) {
        return Result::InvalidValueType;
      }
      defaults_[index * 16 + inputSlot * 4 + component] = value;
      return Result::Ok;
    }
    auto width = program_->version_ == 1 ? 1u : current[17];
    auto laneCount = 0u;
    if (program_->version_ == 1) {
      if ((inputSlot == 0 && (opcode == 1 || (opcode >= 3 && opcode <= 6))) ||
          (inputSlot == 1 && opcode >= 3 && opcode <= 6)) {
        laneCount = 1;
      }
    } else if (inputSlot == 0) {
      if (opcode == 1 || (opcode >= 7 && opcode <= 10)) {
        laneCount = width;
      } else if ((opcode >= 3 && opcode <= 6) ||
                 (opcode >= 11 && opcode <= 22)) {
        laneCount = width;
      } else if (opcode == 29 || opcode == 30 || opcode == 32) {
        laneCount = 1;
      } else if (opcode >= 35 && opcode <= 37) {
        laneCount = width;
      } else if (opcode == int32Opcode ||
                 (opcode >= int32AddOpcode && opcode <= int32DivideOpcode) ||
                 opcode == floatToInt32Opcode || opcode == int32ToFloatOpcode) {
        laneCount = 1;
      }
    } else if ((opcode >= 3 && opcode <= 6) || (opcode >= 11 && opcode <= 22)) {
      laneCount = width;
    } else if (inputSlot == 1 && opcode >= int32AddOpcode &&
               opcode <= int32DivideOpcode) {
      laneCount = 1;
    }
    if (component >= laneCount) {
      return Result::InvalidValueType;
    }
    if (opcode >= 26 && opcode <= 28) {
      auto inputWidth = current[18];
      if (value < 0 || value >= inputWidth || std::floor(value) != value) {
        return Result::InvalidValueType;
      }
    }
    if (opcode >= 35 && opcode <= 37 &&
        (value < 0 || value >= 4 || std::floor(value) != value)) {
      return Result::InvalidValueType;
    }
    if (opcode == 10 && (value < 0 || (component == 3 && value > 1))) {
      return Result::InvalidValueType;
    }
    if (program_->version_ == 1) {
      defaults_[index * 2 + inputSlot] = value;
    } else if (program_->version_ >= 3) {
      defaults_[index * 16 + inputSlot * 4 + component] = value;
    } else {
      defaults_[index * 8 + inputSlot * 4 + component] = value;
    }
    return Result::Ok;
  }
  return Result::NodeNotFound;
}

auto Instance::value(const std::uint8_t nodeId[16], double &out) const noexcept
    -> Result {
  auto components = std::array<double, 4>{};
  auto count = std::uint8_t{};
  auto status = valueComponents(nodeId, components.data(), count);
  if (status == Result::Ok) {
    if (count != 1) {
      return Result::InvalidValueType;
    }
    out = components[0];
  }
  return status;
}

auto Instance::valueComponents(const std::uint8_t nodeId[16], double out[4],
                               std::uint8_t &componentCount) const noexcept
    -> Result {
  auto profileScope = ProfileScope(profiling_, ProfileEvent::ReadValue,
                                   noProfileNode, profiling_.accessors);
  if (nodeId == nullptr || out == nullptr) {
    return Result::InvalidArgument;
  }
  auto status = result();
  if (status != Result::Ok) {
    return status;
  }
  for (auto index = std::uint32_t{0}; index < program_->nodeCount_; ++index) {
    auto current = instruction(program_->bytes_, program_->version_, index);
    if (std::memcmp(current, nodeId, 16) == 0) {
      auto width = program_->version_ == 1 ? 1u : current[17];
      if (program_->version_ >= 3 && current[16] == customSignalOpcode) {
        return Result::InvalidValueType;
      }
      for (auto lane = 0u; lane < width; ++lane) {
        out[lane] = work_[index * (program_->version_ == 1 ? 1u : 4u) + lane];
      }
      for (auto lane = width; lane < 4; ++lane) {
        out[lane] = 0;
      }
      componentCount = static_cast<std::uint8_t>(width);
      return Result::Ok;
    }
  }
  return Result::NodeNotFound;
}

auto Instance::setUnconnectedParameter(const std::uint8_t nodeId[16],
                                       std::uint8_t inputSlot,
                                       std::uint8_t component,
                                       double value) noexcept -> Result {
  if (program_ == nullptr || inputSlot > (program_->version_ >= 3 ? 3 : 1)) {
    return Result::InvalidArgument;
  }
  auto handle = ParameterHandle{};
  auto status = bindParameter(nodeId, inputSlot, component, handle);
  if (status != Result::Ok) {
    return status;
  }
  auto current =
      instruction(program_->bytes_, program_->version_, handle.nodeIndex);
  auto offset =
      program_->version_ == 1 ? 20 + inputSlot * 4
      : program_->version_ >= 3 && (current[16] == customParameterOpcode ||
                                    current[16] == customSignalOpcode)
          ? 48 + inputSlot * 8
          : 24 + inputSlot * 4;
  if (read32(current + offset) != noInput) {
    return Result::InvalidValueType;
  }
  return setParameter(handle, value);
}
} // namespace liberafx
