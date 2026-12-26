#pragma once
// Read-only access to a loaded Program's blocks for Core planners that decode the typed instruction stream
// (the CPU particle batch plan, #144 stage 4). Program::load has validated every block it exposes.
#include "LbVfxRuntimeBinaryInternal.h"
#include "../Math/LbCurveLut.h"
#include "../Host/LbTicks.h"

namespace liberafx::vfx_runtime_detail {
struct ProgramView final {
    const std::uint8_t* bytes = nullptr;
    std::uint32_t nodeCount = 0;
    std::uint32_t flags = 0;
    std::size_t nodeIds = 0, nodeMap = 0, code = 0, constants = 0, values = 0, parameters = 0, curves = 0, curveLuts = 0;
    std::uint32_t valueWords = 0, constantWords = 0, valueRecordCount = 0, parameterCount = 0;
    std::size_t routes = 0;
    std::uint32_t routeCount = 0;
    std::uint16_t enumSelectCount = 0, branchGuardCount = 0, logicalInstructionCount = 0;
    std::size_t enumSelects = 0, branchGuards = 0, enumMetadata = 0, branchClocks = 0; // Enum Select and guard records, their case lists
    std::size_t logicalInstructions = 0; // LFLE records, in the order their Signals are sent
    std::uint32_t signalQueueCapacity = 0;
    const CustomNodeBinding* bindings = nullptr;

    auto node(std::uint32_t index) const noexcept -> NodeRecord { return readNode(bytes, nodeMap, index); }
    auto nodeId(std::uint32_t index) const noexcept -> const std::uint8_t* { return bytes + nodeIds + std::size_t{index} * 16; }
    auto value(std::uint32_t index) const noexcept -> ValueRecord { return readValue(bytes, values, index); }
    auto constantWord(std::uint32_t offset) const noexcept -> float { return loadFloat(bytes + constants + std::size_t{offset} * 4); }
    auto curveKeys(std::uint32_t first) const noexcept -> const std::uint8_t* { return bytes + curves + std::size_t{first} * kLbCurveKeySize; }
    // #270: CLUT table `index` (Program::load checked it exists).
    auto curveLut(std::uint32_t index) const noexcept -> CurveLut { return readCurveLut(bytes + curveLuts, index); }
    // The input default of a custom node input (PMAP), the same lookup the interpreter makes.
    auto findParameter(std::uint32_t nodeIndex, std::uint8_t slot, ParameterRecord& out) const noexcept -> bool
    {
        for (auto index = 0u; index < parameterCount; ++index)
        {
            const auto record = readParameter(bytes, parameters, index);
            if (record.node == nodeIndex && record.slot == slot)
            {
                out = record;
                return true;
            }
        }
        return false;
    }
};

struct ProgramAccess final {
    // The type record of a custom or Logical node, by where its code starts.
    static auto typeOf(const Program& program, std::uint32_t code) noexcept -> TypeRecord
    {
        return readType(program.bytes_, program.typesOffset_, read32(program.bytes_ + program.codeOffset_ + code + 8));
    }
    static auto view(const Program& program) noexcept -> ProgramView
    {
        auto out = ProgramView{};
        out.bytes = program.bytes_;
        out.nodeCount = program.nodeCount_;
        out.flags = program.flags_;
        out.nodeIds = program.nodeIdsOffset_;
        out.nodeMap = program.nodeMapOffset_;
        out.code = program.codeOffset_;
        out.constants = program.constantsOffset_;
        out.values = program.valuesOffset_;
        out.parameters = program.parametersOffset_;
        out.curves = program.curvesOffset_;
        out.curveLuts = program.curveLutsOffset_;
        out.valueWords = program.valueWords_;
        out.constantWords = program.constantWords_;
        out.valueRecordCount = program.valueRecordCount_;
        out.parameterCount = program.parameterCount_;
        out.routes = program.logicalSignalRoutesOffset_;
        out.routeCount = program.logicalSignalRouteCount_;
        out.enumSelectCount = program.enumSelectCount_;
        out.branchGuardCount = program.branchGuardCount_;
        out.enumSelects = program.enumSelectRecordsOffset_;
        out.branchGuards = program.enumGuardRecordsOffset_;
        out.branchClocks = program.branchClockOffset_;
        out.enumMetadata = program.enumBranchMetadataOffset_;
        out.logicalInstructionCount = program.logicalInstructionCount_;
        out.logicalInstructions = program.logicalInstructionRecordsOffset_;
        out.signalQueueCapacity = program.logicalQueueCapacity_;
        out.bindings = program.bindings_;
        return out;
    }
};

// What an update of an Instance would give its nodes, for batched evaluation of the same program over many lanes
// (#151: RenderGraph/LbRenderGraphBatch.cpp).
struct InstanceAccess final {
    static auto program(const Instance& instance) noexcept -> const Program* { return instance.program_; }
    // The state bytes of node `index` (a custom or Logical node with state) of an initialized instance.
    static auto state(Instance& instance, std::uint32_t index) noexcept -> void*
    {
        return reinterpret_cast<std::uint8_t*>(instance.work_) + ProgramAccess::view(*instance.program_).bindings[index].stateOffset;
    }
    // The seconds branch `guard` has run (Branch Time), or below 0 before its first evaluation. Set it only between updates.
    static auto branchClock(const Instance& instance, std::uint32_t guard) noexcept -> double
    {
        const auto* clock = clockBytes(instance, guard);
        return read64(clock + 16) == 0 ? -1.0 : readDouble(clock);
    }
    static void setBranchClock(Instance& instance, std::uint32_t guard, double seconds) noexcept
    {
        auto* clock = clockBytes(instance, guard);
        writeDouble(clock, seconds < 0 ? 0.0 : seconds);
        writeDouble(clock + 8, 0.0);
        write64(clock + 16, seconds < 0 ? 0 : UINT64_MAX); // any update but the next one
    }
    static auto clockBytes(const Instance& instance, std::uint32_t guard) noexcept -> std::uint8_t*
    {
        return reinterpret_cast<std::uint8_t*>(instance.work_) + ProgramAccess::view(*instance.program_).branchClocks + std::size_t{guard} * 24;
    }
    // The phase an Instance's Current Phase and Phase Time gave at its last evaluation. Read when it is not running.
    static auto time(const Instance& instance) noexcept -> double { return instance.time_; }
    static auto phase(const Instance& instance) noexcept -> OwnerPhase
    {
        return {instance.currentPhase_, instance.time_ < instance.phaseStartTime_
            ? -1.0 : ticks::elapsedSeconds(instance.time_, instance.phaseStartTime_), instance.time_};
    }
    // #316: the phase this Instance's Current Phase and Phase Time read instead of its own. The pointer is kept until
    // the next initialize; null: its own phase.
    static void setOwnerPhase(Instance& instance, const OwnerPhase* phase) noexcept { instance.ownerPhase_ = phase; }
    // #368: what Time nodes, F-Curves without a Time wire and custom nodes read at update time 0 (a Render Graph).
    static void setTimeNode(Instance& instance, double seconds) noexcept { instance.timeNodeOffset_ = seconds; }
    // The instance's constant words (its defaults: parameters the host set, else the program's constants).
    static auto constants(const Instance& instance) noexcept -> const float* { return instance.constantBase(); }
    // True when nothing would make an update differ from running the plain program: no debug hooks, no curve
    // overrides, and no pending time context (an update consumes it, so only its first lane would see it).
    static auto plain(const Instance& instance) noexcept -> bool
    {
        return instance.extras().debugging.beforeNode == nullptr &&
               instance.extras().curveOverrideCount == 0 && !instance.pendingTimeContext_;
    }
    // The context fields Instance::callCustom sets, as updateAsync(time) would leave them.
    static void invocationContext(const Instance& instance, double time, CustomNodeInvocation& out) noexcept
    {
        out.time = time + instance.timeNodeOffset_;
        out.evaluationTime = time;
        out.effectTime = instance.pendingEffectTime_;
        out.frameDelta = instance.pendingFrameDelta_;
        out.hasTimeContext = instance.pendingTimeContext_;
        out.realEffectTime = instance.pendingRealEffectTime_;
        out.realInstanceAge = instance.pendingRealInstanceAge_;
        out.realFrameDelta = instance.pendingRealFrameDelta_;
        out.quality = &instance.quality_;
        out.instanceSeed = instance.hasInstanceSeed_ ? &instance.instanceSeed_ : nullptr;
        out.trulyRandomSeed = instance.trulyRandomSeed_;
        out.pointSetCounts = instance.pointSetCounts_;
        out.pointSetCountSize = instance.pointSetCountSize_;
        out.pointSetEventTotals = instance.pointSetEventTotals_;
        out.pointSetEventTotalSize = instance.pointSetEventTotalSize_;
        out.pointSets = instance.pointSets_;
    }
};
} // namespace liberafx::vfx_runtime_detail
