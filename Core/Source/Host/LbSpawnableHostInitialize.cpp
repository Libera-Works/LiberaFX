// SpawnableHost::Impl::initialize: templates, pools, routes and captures of a package.
#include "LbSpawnableHostInternal.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

namespace liberafx {
using namespace spawnable_host_detail;

auto SpawnableHost::Impl::createWorld(std::size_t scope, std::unique_ptr<CpuParticleWorld> &out) noexcept -> Result
{
    auto program = std::shared_ptr<const CpuParticleProgram>{};
    const auto result = plan->particles(scope, projectDescriptors.data(), projectDescriptors.size(), options.cpuParticleBatching, program);
    return result == Result::Ok ? CpuParticleWorld::create(std::move(program), out) : result;
}

auto SpawnableHost::Impl::initialize() -> Result {
  if (!options.maxActivePerTemplate || options.maxActivePerTemplate > kLbMaxInstancesPerGroup ||
      !options.memoryBudgetBytesPerTemplate || !options.eventCapacity ||
      options.eventCapacity > 8192 || !options.instructionBudget ||
      options.instructionBudget > 10000 || !options.valuedSignalFiringsPerFrame ||
      options.valuedSignalFiringsPerFrame > kLbMaxValuedSignalFiringsPerFrame ||
      packageData.templates.size() > 4096) {
    return Result::InvalidArgument;
  }
  auto result = Result::Ok;
  templates.reserve(packageData.templates.size());
  for (const auto &data : packageData.templates) {
    if (!isNonzero(data.containerId.data()) ||
        !isNonzero(data.signalTypeId.data()) || data.inputs.size() > 256 ||
        (data.parentContainerId &&
         !isNonzero(data.parentContainerId->data()))) {
      return Result::InvalidBinary;
    }
    if (findTemplate(data.containerId.data())) {
      return Result::InvalidBinary;
    }
    auto state = std::make_unique<TemplateState>();
    state->data = &data;
    templates.push_back(std::move(state));
  }
  for (const auto &state : templates) {
    auto cursor = state.get();
    auto depth = std::size_t{1};
    while (cursor->data->parentContainerId) {
      cursor = findTemplate(cursor->data->parentContainerId->data());
      if (!cursor || ++depth > 12) {
        return Result::InvalidBinary;
      }
      if (cursor == state.get()) {
        return Result::InvalidBinary;
      }
    }
    state->depth = static_cast<std::uint8_t>(depth);
    endsIdleInstances = endsIdleInstances || state->data->endWhenIdle;
    if (state->data->pausedBy && !pauses) pauses = std::make_unique<PausedGroups>(); // #515
    if (const auto &parent = state->data->parentContainerId) {
      findTemplate(parent->data())->ownsTemplates = true;
    }
  }
  for (const auto &route : packageData.destroyRoutes) {
    auto source = findTemplate(route.sourceContainerId.data());
    auto target = findTemplate(route.targetContainerId.data());
    if (!source || !target ||
        source->data->parentContainerId != target->data->parentContainerId) {
      return Result::InvalidBinary;
    }
    source->leadsOn = true; // #290
  }
  for (const auto &route : packageData.signalRoutes) {
    const auto source = findTemplate(route.sourceContainerId.data());
    if (!source) {
      return Result::InvalidBinary;
    }
    source->leadsOn = true; // #290
  }

  for (auto index = std::size_t{}; index < templates.size(); ++index) {
    auto &state = *templates[index];
    if (!state.data->cpuPrograms.empty()) {
      result = createWorld(1 + index, state.cpuDescriptorWorld);
      if (result != Result::Ok) {
        return result;
      }
      attachWorld(*state.cpuDescriptorWorld, state.data->containerId.data());
    }
    auto childCount = std::size_t{};
    auto signalCount = std::size_t{};
    for (const auto &candidate : templates) {
      if (!candidate->data->parentContainerId ||
          !sameId(candidate->data->parentContainerId->data(),
                  state.data->containerId.data())) {
        continue;
      }
      ++childCount;
      if (candidate->data->signalInputs) {
        signalCount += candidate->data->signalInputs->size();
      }
    }
    state.spawnCallbacks.resize(childCount);
    state.signalCallbacks.resize(signalCount);
    state.signalTypes.resize(signalCount);
    auto cpuSignalCount = std::size_t{};
    const auto cpuSignals = state.cpuDescriptorWorld
                                ? state.cpuDescriptorWorld->signalDescriptors(
                                      cpuSignalCount)
                                : nullptr;
    state.cpuCallbacks.resize(cpuSignalCount);
    state.descriptors.resize(1 + childCount + signalCount + cpuSignalCount);
    passthroughDescriptor(state.descriptors[0]);
    auto descriptorIndex = std::size_t{1};
    auto spawnIndex = std::size_t{};
    auto signalIndex = std::size_t{};
    for (const auto &candidate : templates) {
      if (!candidate->data->parentContainerId ||
          !sameId(candidate->data->parentContainerId->data(),
                  state.data->containerId.data())) {
        continue;
      }
      auto &callback = state.spawnCallbacks[spawnIndex++];
      callback.ownerTag = &currentOwnerTag;
      const auto extended =
          candidate->data->inputs.size() > 4 ||
          std::accumulate(candidate->data->inputs.begin(),
                          candidate->data->inputs.end(), std::size_t{},
                          [](std::size_t total, const auto &input) {
                            return total + input.width;
                          }) > 16;
      if (!extended) {
        if (candidate->data->inputs.size() > 4) {
          return Result::InvalidBinary;
        }
        callback.inputCount =
            static_cast<std::uint8_t>(candidate->data->inputs.size());
        for (auto input = std::size_t{}; input < candidate->data->inputs.size();
             ++input) {
          const auto &source = candidate->data->inputs[input];
          if (source.width < 1 || source.width > 4 ||
              (source.isColor && source.width != 4)) {
            return Result::InvalidBinary;
          }
          callback.nodeIds[input] = source.templateNodeId;
          callback.widths[input] = static_cast<std::uint8_t>(source.width);
        }
      }
      auto &spawnDescriptor = state.descriptors[descriptorIndex++];
      std::memcpy(spawnDescriptor.typeId,
                  candidate->data->signalTypeId.data(), 16);
      spawnDescriptor.abiVersion = 1;
      spawnDescriptor.execution = CustomExecution::Signal;
      spawnDescriptor.inputCount = callback.inputCount;
      spawnDescriptor.branchCount = 1;
      spawnDescriptor.function = enqueueSpawn;
      spawnDescriptor.context = &callback;
      for (auto input = 0u; input < spawnDescriptor.inputCount; ++input) {
        spawnDescriptor.inputTypes[input] = callback.widths[input];
        spawnDescriptor.inputIsColor[input] =
            candidate->data->inputs[input].isColor ? 1 : 0;
      }
      auto recordMatches = std::size_t{};
      auto recordType = std::array<std::uint8_t, 16>{};
      auto recordInputs = std::uint8_t{};
      result = findSignalNodes(state.data->bytecode, candidate->data->containerId.data(), recordType,
                               recordInputs, recordMatches);
      if (result != Result::Ok) {
        return result;
      }
      if (recordMatches != 1 || !sameId(recordType.data(), candidate->data->signalTypeId.data()) ||
          recordInputs != callback.inputCount) {
        return Result::InvalidBinary;
      }

      if (!candidate->data->signalInputs) {
        continue;
      }
      for (const auto &input : *candidate->data->signalInputs) {
        auto &signalCallback = state.signalCallbacks[signalIndex++];
        result = findSignalType(state.data->bytecode,
                                input.proxyNodeId.data(),
                                state.signalTypes[signalIndex - 1]);
        if (result != Result::Ok) {
          return result;
        }
        signalCallback.nodeId = input.templateNodeId;
        auto &signalDescriptor = state.descriptors[descriptorIndex++];
        std::memcpy(signalDescriptor.typeId,
                    state.signalTypes[signalIndex - 1].data(), 16);
        signalDescriptor.abiVersion = 1;
        signalDescriptor.execution = CustomExecution::Signal;
        signalDescriptor.branchCount = 1;
        signalDescriptor.function = dispatchTemplateSignal;
        signalDescriptor.context = &signalCallback;
        for (auto prior = std::size_t{1}; prior < descriptorIndex - 1; ++prior) {
          if (sameId(state.descriptors[prior].typeId,
                     signalDescriptor.typeId)) {
            return Result::InvalidBinary;
          }
        }
      }
    }
    for (auto cpuIndex = std::size_t{}; cpuIndex < cpuSignalCount; ++cpuIndex) {
      auto &callback = state.cpuCallbacks[cpuIndex];
      callback.activeWorld = &activeCpuParticles;
      std::memcpy(callback.nodeId.data(), cpuSignals[cpuIndex].typeId, 16);
      auto descriptor = cpuSignals[cpuIndex];
      descriptor.function = dispatchCpuParticleSignal;
      descriptor.context = &callback;
      state.descriptors[descriptorIndex++] = descriptor;
    }
    state.descriptors.insert(state.descriptors.end(), projectDescriptors.begin(),
                             projectDescriptors.end());
    result = loadProgram(state.data->bytecode, state.descriptors.data(),
                         state.descriptors.size(), state.bindings, state.program);
    if (result != Result::Ok) {
      return result;
    }
    state.portNames.reserve(state.program.gameIoPortCount());
    for (auto port = ProgramGameIoPort{}; state.program.gameIoPort(state.portNames.size(), port);) {
      state.portNames.push_back(NameId(port.name));
    }
    state.notePlace = {&packageData, &pointSetMessages, nullptr, state.data->containerId.data()};
    state.program.tellsValuesTo(&state.notePlace);
    prepareLiveInputs(state);
    result = giveInputs(state);
    if (result != Result::Ok) {
      return result;
    }
    const auto &data = *state.data;
    for (auto portIndex = std::size_t{};
         portIndex < state.program.gameIoPortCount(); ++portIndex) {
      auto port = ProgramGameIoPort{};
      if (!state.program.gameIoPort(portIndex, port) || port.kind > 3 || port.signalPosition) {
        return Result::InvalidBinary;
      }
      if (port.kind == static_cast<std::uint8_t>(NamedIoKind::OutputSignal)) {
        auto id = std::array<std::uint8_t, 16>{};
        std::memcpy(id.data(), port.nodeId, 16);
        state.outputIds.push_back(id);
      }
    }

    // #153: the pool's spawn queue keeps maxCaptureLanes captures per queued command (eventCapacity commands), and
    // only enqueueSpawn fills it: one capture per input component when the inputs fit its 16 lanes (4 inputs of at
    // most 4), none otherwise (extended inputs, captured and live inputs reach the instance through applyCaptures).
    // Size it to those lanes instead of 256 (128 commands x 256 x 32 bytes = 1 MiB per template).
    const auto inputLanes =
        std::accumulate(data.inputs.begin(), data.inputs.end(), std::size_t{},
                        [](std::size_t total, const auto &input) {
                          return total + input.width;
                        });
    const auto extended = data.inputs.size() > 4 || inputLanes > 16;
    const auto maxCaptureLanes = std::max<std::size_t>(1, extended ? 0 : inputLanes);
    result = GeneratorPool::createWithCaptureLimit(
        state.program, data.containerId.data(), options.maxActivePerTemplate,
        options.memoryBudgetBytesPerTemplate, std::min(options.eventCapacity, kLbQueueStart),
        maxCaptureLanes, state.pool);
    if (result == Result::Ok) {
      result = state.pool->leaveOutPastLimits(); // #376
    }
    if (result != Result::Ok) {
      return result;
    }

    auto lifecycleConfig = GeneratorLifecycle{};
    lifecycleConfig.instructionBudget = options.instructionBudget;
    lifecycleConfig.enableDeferredSignals = packageData.hasChildDeferredSignals;
    if (data.lifecycle) {
      if (data.lifecycle->onStartNodeId) {
        std::memcpy(lifecycleConfig.onStartNodeId,
                    data.lifecycle->onStartNodeId->data(), 16);
        lifecycleConfig.hasOnStart = true;
      }
      if (data.lifecycle->lifeNodeId && !data.endWhenIdle) { // #369: endScopeIfDone ends an Effect node, not the pool
        std::memcpy(lifecycleConfig.lifeNodeId,
                    data.lifecycle->lifeNodeId->data(), 16);
        lifecycleConfig.hasLife = true;
      }
    }
    result = state.pool->configureLifecycle(lifecycleConfig);
    if (result != Result::Ok) {
      return result;
    }
    if (data.signalOutputs && !data.signalOutputs->empty()) {
      state.outputIds.reserve(state.outputIds.size() +
                              data.signalOutputs->size());
      for (const auto &port : *data.signalOutputs) {
        state.outputIds.push_back(port.templateNodeId);
      }
    }
    if (state.ownsTemplates) {
      state.startsGroups = groupStarters(state.program, state.outputIds);
    }
    if (!state.outputIds.empty()) {
      result = state.pool->setSignalOutputs(
          reinterpret_cast<const std::uint8_t *>(state.outputIds.data()),
          state.outputIds.size());
      if (result != Result::Ok) {
        return result;
      }
    }
  }

  for (auto index = std::size_t{}; index < templates.size(); ++index) {
    auto &state = *templates[index];
    auto childIndex = std::size_t{};
    auto signalIndex = std::size_t{};
    for (const auto &candidate : templates) {
      if (!candidate->data->parentContainerId ||
          !sameId(candidate->data->parentContainerId->data(),
                  state.data->containerId.data())) {
        continue;
      }
      state.spawnCallbacks[childIndex].stopped = &candidate->qualityStopped; // #231
      state.spawnCallbacks[childIndex].skipped = &candidate->qualitySkippedSpawns; // #254
      state.spawnCallbacks[childIndex].pauses = pauses.get(); // #515
      state.spawnCallbacks[childIndex++].pool = candidate->pool.get();
      if (candidate->data->signalInputs) {
        for (const auto &input : *candidate->data->signalInputs) {
          (void)input;
          connectSignal(state.signalCallbacks[signalIndex++], *candidate);
        }
      }
    }
  }

  auto signalInputCount = std::size_t{};
  for (const auto &state : templates) {
    if (!state->data->parentContainerId && state->data->signalInputs) {
      signalInputCount += state->data->signalInputs->size();
    }
  }
  auto rootSpawnCount = std::count_if(
      templates.begin(), templates.end(), [](const auto &state) {
        return !state->data->parentContainerId.has_value();
      });
  // #153: the child game event ring exists only when a template can raise an output signal.
  auto childSignals = false, childMatrices = false;
  for (const auto &state : templates) {
    for (auto index = std::size_t{}; index < state->program.gameIoPortCount(); ++index) {
      auto port = ProgramGameIoPort{};
      if (!state->program.gameIoPort(index, port)) continue;
      if (port.kind == static_cast<std::uint8_t>(NamedIoKind::OutputSignal)) {
        childSignals = true;
        state->sentSignals.resize(state->program.gameIoPortCount());
      }
      childMatrices |= port.kind == static_cast<std::uint8_t>(NamedIoKind::OutputProperty) && port.signalValue && port.width == 16;
    }
  }
  if (childSignals) childGameEvents.resize(std::min(options.eventCapacity, kLbQueueStart), childMatrices);
  spawnContexts.resize(templates.size());
  signalInputs.resize(signalInputCount);
  parentDescriptors.resize(1 + rootSpawnCount + signalInputs.size());
  passthroughDescriptor(parentDescriptors[0]);
  auto descriptorIndex = std::size_t{1};
  for (auto index = std::size_t{}; index < templates.size(); ++index) {
    auto &state = *templates[index];
    if (state.data->parentContainerId) {
      continue;
    }
    auto &context = spawnContexts[index];
    context.callback.pool = state.pool.get();
    context.callback.ownerTag = &currentOwnerTag;
    context.callback.stopped = &state.qualityStopped; // #231
    context.callback.skipped = &state.qualitySkippedSpawns; // #254
    const auto extended =
        state.data->inputs.size() > 4 ||
        std::accumulate(state.data->inputs.begin(), state.data->inputs.end(),
                        std::size_t{},
                        [](std::size_t total, const auto &input) {
                          return total + input.width;
                        }) > 16;
    if (!extended) {
      if (state.data->inputs.size() > 4) {
        return Result::InvalidBinary;
      }
      context.callback.inputCount =
          static_cast<std::uint8_t>(state.data->inputs.size());
      for (auto input = std::size_t{}; input < state.data->inputs.size();
           ++input) {
        const auto &source = state.data->inputs[input];
        if (source.width < 1 || source.width > 4 ||
            (source.isColor && source.width != 4)) {
          return Result::InvalidBinary;
        }
        context.callback.nodeIds[input] = source.templateNodeId;
        context.callback.widths[input] =
            static_cast<std::uint8_t>(source.width);
      }
    }
    auto &descriptor = parentDescriptors[descriptorIndex++];
    std::memcpy(descriptor.typeId, state.data->signalTypeId.data(), 16);
    descriptor.abiVersion = 1;
    descriptor.execution = CustomExecution::Signal;
    descriptor.inputCount = context.callback.inputCount;
    descriptor.branchCount = 1;
    descriptor.function = enqueueSpawn;
    descriptor.context = &context.callback;
    for (auto input = 0u; input < descriptor.inputCount; ++input) {
      descriptor.inputTypes[input] = context.callback.widths[input];
      descriptor.inputIsColor[input] =
          state.data->inputs[input].isColor ? 1 : 0;
    }
    auto recordMatches = std::size_t{};
    auto recordType = std::array<std::uint8_t, 16>{};
    auto recordInputs = std::uint8_t{};
    result = findSignalNodes(packageData.parentBytecode, state.data->containerId.data(), recordType,
                             recordInputs, recordMatches);
    if (result != Result::Ok) {
      return result;
    }
    if (recordMatches != 1 || !sameId(recordType.data(), state.data->signalTypeId.data()) ||
        recordInputs != descriptor.inputCount) {
      return Result::InvalidBinary;
    }
  }

  auto signalContextIndex = std::size_t{};
  for (auto &statePointer : templates) {
    auto &state = *statePointer;
    if (state.data->parentContainerId || !state.data->signalInputs) {
      continue;
    }
    for (const auto &input : *state.data->signalInputs) {
      auto &context = signalInputs[signalContextIndex++];
      result = findSignalType(packageData.parentBytecode,
                              input.proxyNodeId.data(), context.typeId);
      if (result != Result::Ok) {
        return result;
      }
      connectSignal(context.callback, state);
      context.callback.nodeId = input.templateNodeId;
      auto &descriptor = parentDescriptors[descriptorIndex++];
      std::memcpy(descriptor.typeId, context.typeId.data(), 16);
      descriptor.abiVersion = 1;
      descriptor.execution = CustomExecution::Signal;
      descriptor.branchCount = 1;
      descriptor.function = dispatchTemplateSignal;
      descriptor.context = &context.callback;
      for (auto previous = std::size_t{1}; previous < descriptorIndex - 1;
           ++previous) {
        if (sameId(parentDescriptors[previous].typeId, descriptor.typeId)) {
          return Result::InvalidBinary;
        }
      }
    }
  }

  for (const auto &project : projectDescriptors) {
    for (auto index = std::size_t{}; index < descriptorIndex; ++index) {
      if (sameId(project.typeId, parentDescriptors[index].typeId)) {
        return Result::InvalidArgument;
      }
    }
  }
  parentDescriptors.insert(parentDescriptors.end(), projectDescriptors.begin(),
                           projectDescriptors.end());
  result = createWorld(0, cpuParticles);
  if (result != Result::Ok)
  {
    return result;
  }
  setSeeds(packageData.seed, {packageData.seed, packageData.seed}); // #213, #416
  attachWorld(*cpuParticles);
  gatherSharedPointReads();
  auto cpuSignalCount = std::size_t{};
  auto cpuSignals = cpuParticles->signalDescriptors(cpuSignalCount);
  if (cpuSignalCount != 0)
  {
    parentDescriptors.insert(parentDescriptors.end(), cpuSignals, cpuSignals + cpuSignalCount);
  }
  result = loadProgram(packageData.parentBytecode, parentDescriptors.data(),
                       parentDescriptors.size(), parentBindings, parentProgram);
  if (result != Result::Ok) {
    return result;
  }
  parentProgram.tellsValuesTo(&rootNotePlace);
  if (!templates.empty()) {
    startsGroups = groupStarters(parentProgram);
  }
  if (parentProgram.gameIoPortCount() != packageData.gameIoPorts.size()) {
    return Result::InvalidBinary;
  }
  gameIoPorts.reserve(packageData.gameIoPorts.size());
  for (auto index = std::size_t{}; index < packageData.gameIoPorts.size();
       ++index) {
    auto compiled = ProgramGameIoPort{};
    if (!parentProgram.gameIoPort(index, compiled) || !compiled.name) {
      return Result::InvalidBinary;
    }
    const auto &saved = packageData.gameIoPorts[index];
    if (saved.name != compiled.name || saved.kind != compiled.kind ||
        saved.width != compiled.width ||
        saved.isColor != (compiled.isColor != 0)) {
      return Result::InvalidBinary;
    }
    auto port = NamedIoPort{};
    port.name = compiled.name;
    port.kind = static_cast<NamedIoKind>(compiled.kind);
    std::memcpy(port.nodeId, compiled.nodeId, 16);
    std::memcpy(port.additionalNodeIds, compiled.additionalNodeIds,
                sizeof(port.additionalNodeIds));
    port.width = compiled.width;
    port.isColor = compiled.isColor != 0;
    port.isWorld = compiled.isWorld != 0;
    port.signalValue = compiled.signalValue != 0;
    port.signalPosition = compiled.signalPosition;
    port.nodeCount = compiled.nodeCount;
    // Matrix ports keep a logical authoring ID distinct from their runtime
    // rows.
    if (saved.runtimeNodeIds) {
      if (saved.runtimeNodeIds->size() != compiled.nodeCount) {
        return Result::InvalidBinary;
      }
      for (auto node = std::size_t{}; node < saved.runtimeNodeIds->size();
           ++node) {
        const auto *compiledNode =
            node == 0 ? compiled.nodeId : compiled.additionalNodeIds[node - 1];
        if (!sameId((*saved.runtimeNodeIds)[node].data(), compiledNode)) {
          return Result::InvalidBinary;
        }
      }
    } else if (compiled.nodeCount != 1 ||
               !sameId(saved.nodeId.data(), compiled.nodeId)) {
      return Result::InvalidBinary;
    }
    gameIoPorts.push_back(port);
  }
  if (const auto found = findSignalValueInputs(); found != Result::Ok) {
    return found;
  }

  auto workBytes = parentProgram.workBytes();
  auto defaultsCount = parentProgram.parameterValueCount();
  if (defaultsCount >
      std::numeric_limits<std::size_t>::max() / sizeof(double)) {
    return Result::InsufficientWork;
  }
  result = rootWork.allocate(workBytes, parentProgram.workAlignment());
  if (result != Result::Ok) {
    return result;
  }
  result = rootDefaults.allocate(defaultsCount * sizeof(double),
                                 parentProgram.defaultsAlignment());
  if (result != Result::Ok) {
    return result;
  }
  rootInstance.emplace();
  result = rootInstance->initialize(
      parentProgram, static_cast<double *>(rootWork.data),
      (workBytes + sizeof(double) - 1) / sizeof(double),
      static_cast<double *>(rootDefaults.data), defaultsCount);
  if (result != Result::Ok) {
    return result;
  }
  result = rootInstance->enableForceRequests();
  if (result != Result::Ok) {
    return result;
  }
  if (!gameIoPorts.empty()) {
    // #376: a place for every output, for one step can change all of them.
    const auto outputs = static_cast<std::size_t>(std::count_if(gameIoPorts.begin(), gameIoPorts.end(),
        [](const auto &port) { return port.kind == NamedIoKind::OutputProperty; }));
    const auto queue = std::max(kLbQueueStart, outputs);
    result = packageData.globals.empty()
        ? NamedIo::create(*rootInstance, gameIoPorts.data(), gameIoPorts.size(), queue, gameIo)
        : NamedIo::createWithGlobals(*rootInstance, gameIoPorts.data(), gameIoPorts.size(), queue, gameIo,
                                     packageData.globals); // #290
    if (result != Result::Ok) {
      return result;
    }
    gameIo->setOwnerPlace(ownerMatrix.data());
    gameIo->growEvents(); // #376
    gameIo->setSilent(options.rehearsal);
    lifecycle.emplace(*rootInstance, gameIo.get(), lifecycleStorage);
  } else {
    lifecycle.emplace(*rootInstance, nullptr, lifecycleStorage);
  }
  prepareSignalProperties();
  return packageData.valueRoutes.empty() ? Result::Ok : prepareValueRoutes();
}

} // namespace liberafx
