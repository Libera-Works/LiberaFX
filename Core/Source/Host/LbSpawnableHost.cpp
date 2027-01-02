#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Host/LbBuiltinSignals.h"
#include "liberafx/engine/Host/LbEffectLifecycle.h"
#include "liberafx/engine/Live/LbSpawnableDebugJob.h"
#include <atomic>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

namespace liberafx::spawnable_host_detail {
namespace spawnable_host_bytecode_detail {
auto read32(const std::uint8_t *bytes) noexcept -> std::uint32_t {
  return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
         (static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);
}
} // namespace spawnable_host_bytecode_detail

auto bytecodeNodeCount(const std::vector<std::uint8_t> &bytes,
                       std::size_t &count) noexcept -> Result {
  using spawnable_host_bytecode_detail::read32;
  if (bytes.size() < kLbBytecodeHeaderBytes || std::memcmp(bytes.data(), "LFXB", 4) != 0 ||
      bytes[4] != formatVersions::kLbVfxProgram || bytes[5] != 0 || bytes[6] != kLbBytecodeHeaderBytes ||
      bytes[7] != 0) {
    return Result::InvalidBinary;
  }
  auto value = read32(bytes.data() + 8);
  if (value > 10000) {
    return Result::InvalidBinary;
  }
  count = value;
  return Result::Ok;
}

auto findSignalNodes(const std::vector<std::uint8_t> &bytes, const std::uint8_t nodeId[16],
                     std::array<std::uint8_t, 16> &typeId, std::uint8_t &inputCount,
                     std::size_t &matches) noexcept -> Result {
  using spawnable_host_bytecode_detail::read32;
  matches = 0;
  auto count = std::size_t{};
  auto result = bytecodeNodeCount(bytes, count);
  if (result != Result::Ok) {
    return result;
  }
  // The typed blocks (docs/design/bytecode.md): NODE, SMAP, CODE, CNST, VALS, PMAP, TYPE, CURV, CLUT.
  const char *tags[] = {"NODE", "SMAP", "CODE", "CNST", "VALS", "PMAP", "TYPE", "CURV", "CLUT"};
  std::size_t offsets[9]{}, sizes[9]{};
  auto cursor = kLbBytecodeHeaderBytes;
  for (auto block = 0u; block < 9; ++block) {
    if (bytes.size() - cursor < 8 || std::memcmp(bytes.data() + cursor, tags[block], 4) != 0) {
      return Result::InvalidBinary;
    }
    sizes[block] = read32(bytes.data() + cursor + 4);
    offsets[block] = cursor + 8;
    if (sizes[block] > bytes.size() - offsets[block]) {
      return Result::InvalidBinary;
    }
    cursor = offsets[block] + sizes[block];
  }
  if (sizes[0] != count * 16 || sizes[1] != count * 16) {
    return Result::InvalidBinary;
  }
  for (auto index = std::size_t{}; index < count; ++index) {
    const auto *map = bytes.data() + offsets[1] + index * 16;
    if (map[9] != 3 || !sameId(bytes.data() + offsets[0] + index * 16, nodeId)) {
      continue;
    }
    auto code = read32(map);
    if (code > sizes[2] || sizes[2] - code < 12) {
      return Result::InvalidBinary;
    }
    auto type = read32(bytes.data() + offsets[2] + code + 8);
    if (type >= sizes[6] / 56) {
      return Result::InvalidBinary;
    }
    const auto *record = bytes.data() + offsets[6] + std::size_t{type} * 56;
    std::memcpy(typeId.data(), record, typeId.size());
    inputCount = record[21];
    ++matches;
  }
  return Result::Ok;
}

auto loadProgram(const std::vector<std::uint8_t> &bytes,
                 const CustomNodeDescriptor *registry,
                 std::size_t registryCount,
                 std::vector<CustomNodeBinding> &bindings, Program &out)
    -> Result {
  auto count = std::size_t{};
  auto result = bytecodeNodeCount(bytes, count);
  if (result != Result::Ok) {
    return result;
  }
  bindings.resize(count);
  return Program::load(bytes.data(), bytes.size(), registry, registryCount,
                       bindings.data(), bindings.size(), out);
}

auto findSignalType(const std::vector<std::uint8_t> &bytes,
                    const std::uint8_t nodeId[16],
                    std::array<std::uint8_t, 16> &typeId) noexcept -> Result {
  auto matches = std::size_t{};
  auto inputCount = std::uint8_t{};
  auto result = findSignalNodes(bytes, nodeId, typeId, inputCount, matches);
  if (result != Result::Ok) {
    return result;
  }
  return matches == 1 && isNonzero(typeId.data()) ? Result::Ok
                                                  : Result::InvalidBinary;
}

auto enqueueSpawn(CustomNodeInvocation &call) noexcept -> Result {
  auto &context = *static_cast<SpawnCallbackContext *>(call.context);
  // #231: a Spawnable Group stopped at this tier drops its spawns (nothing is replayed later).
  if (context.stopped && *context.stopped) {
    if (context.skipped) ++*context.skipped; // #254: counted in the statistics (QualityStopSpawns)
    call.selectedBranch = 0;
    return Result::Ok;
  }
  auto captures = std::array<GeneratorCapture, 16>{};
  auto count = std::size_t{};
  for (auto input = 0u; input < context.inputCount; ++input) {
    for (auto lane = 0u; lane < context.widths[input]; ++lane) {
      auto &capture = captures[count++];
      std::memcpy(capture.nodeId, context.nodeIds[input].data(), 16);
      capture.component = static_cast<std::uint8_t>(lane);
      capture.value = call.inputs[input * 4 + lane];
    }
  }
  call.selectedBranch = 0;
  auto effectTime = call.hasTimeContext ? call.effectTime : call.time;
  const auto ownerTag = context.ownerTag ? *context.ownerTag : 0;
  if (context.pauses) effectTime = context.pauses->hostTime(ownerTag, effectTime);
  return context.pool->enqueueSpawnTagged(effectTime, captures.data(), count,
                                          ownerTag);
}

auto dispatchTemplateSignal(CustomNodeInvocation &call) noexcept -> Result {
  auto &context = *static_cast<SignalInputCallbackContext *>(call.context);
  call.selectedBranch = 0;
  auto effectTime = call.hasTimeContext ? call.effectTime : call.time;
  const auto ownerTag = context.ownerTag ? *context.ownerTag : 0;
  if (context.pauses) effectTime = context.pauses->hostTime(ownerTag, effectTime);
  return context.deliver ? context.deliver(context, effectTime, ownerTag)
                         : context.pool->dispatchSignalOwned(context.nodeId.data(), effectTime, 10000, ownerTag);
}

auto dispatchCpuParticleSignal(CustomNodeInvocation &call) noexcept -> Result {
  auto &context = *static_cast<CpuSignalCallbackContext *>(call.context);
  if (!context.activeWorld || !*context.activeWorld) {
    return Result::NotReady;
  }
  call.selectedBranch = 0;
  return (*context.activeWorld)->queueSignal(context.nodeId.data());
}

auto passthroughDescriptor(CustomNodeDescriptor &out) noexcept -> void {
  std::memcpy(out.typeId, kLbSignalPassthroughTypeId.data(), 16);
  out.abiVersion = 1;
  out.execution = CustomExecution::Signal;
  out.branchCount = 1;
  out.function = signalPassthrough;
}
} // namespace liberafx::spawnable_host_detail

namespace liberafx {
void host::SpawnableDebugJob::run(void *self) noexcept {
  auto &job = *static_cast<SpawnableDebugJob *>(self);
  const auto &request = job.request_;
  try {
    switch (request.operation) {
    case SpawnableDebugOperation::Advance:
      job.result_ = job.host_.advance(request.time, request.frameDelta);
      break;
    case SpawnableDebugOperation::Signal:
      job.result_ = job.host_.dispatchSignal(request.node.data());
      break;
    case SpawnableDebugOperation::GameSignal:
      job.result_ = job.host_.fireGameSignal(request.name.data());
      break;
    case SpawnableDebugOperation::Finish:
      job.result_ = job.host_.finish(request.time);
      break;
    case SpawnableDebugOperation::NotifyEnd:
      job.result_ =
          job.host_.notifyEndRequest(request.scope, request.node.data());
      break;
    default:
      job.result_ = Result::InvalidArgument;
      break;
    }
  } catch (const std::bad_alloc &) {
    job.result_ = Result::InsufficientWork;
  } catch (...) {
    job.result_ = Result::NotReady;
  }
  job.done_.store(true, std::memory_order_release);
}
} // namespace liberafx
