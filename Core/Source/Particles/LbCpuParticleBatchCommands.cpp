// The Signal commands of a CPU particle block (#144 stage 4, #151), after its values (LbCpuParticleBatchKernels.cpp):
// for the whole block at once where none can fail, else particle by particle as the interpreter runs them.
#include "../Math/LbFloatPolicy.h"
#include "../Host/LbPhaseTimers.h"
#include "LbCpuParticlesInternal.h"
#include "../Vm/LbValueNoteTexts.h"
#include "../Vm/LbVfxRuntimeValueInternal.h"
#include "LbCpuParticleBatchKernels.h"

#include <algorithm>

namespace liberafx::cpu_particle_detail {
using namespace vfx_runtime_detail;
using namespace cpu_particle_batch_kernels_detail;

auto System::attributeNote(std::uint32_t operation) noexcept -> const ValueNoteText*
{
    switch (operation)
    {
    case 0x23: return &value_notes::kLbSize;
    case 0x24: return &value_notes::kLbLifetime;
    case 0x25: return &value_notes::kLbNotFinite;
    case 0x26: return &value_notes::kLbAge;
    default: return nullptr;
    }
}

auto System::runBatchCommand(const BatchWork& work, const BatchCommand& command, std::uint32_t slot,
    std::size_t lane, BatchEvents* blockEvents) noexcept -> Result
{
    const auto& plan = *work.plan;
    auto& data = particleData;
    const auto in = [&](unsigned input, unsigned word) noexcept {
        return work.column(plan.inputs[command.firstInput + input] + word)[lane];
    };
    switch (command.operation)
    {
    case 0x20: for (auto word = 0u; word < 3; ++word) data.position[word][slot] = in(0, word); return Result::Ok;
    case 0x21: for (auto word = 0u; word < 3; ++word) data.velocity[word][slot] = in(0, word); return Result::Ok;
    case 0x22: for (auto word = 0u; word < 4; ++word) data.color[word][slot] = in(0, word); return Result::Ok;
    case 0x23:
    {
        auto wrong = false;
        for (auto word = 0u; word < 2; ++word) data.size[word][slot] = notBelowZero(in(0, word), wrong);
        return wrong ? Result::ValueReplaced : Result::Ok;
    }
    case 0x24:
    {
        auto wrong = false;
        data.life[slot] = notBelowZero(in(0, 0), wrong);
        return wrong ? Result::ValueReplaced : Result::Ok;
    }
    case 0x25:
    {
        const float acceleration[3] = {in(0, 0), in(0, 1), in(0, 2)};
        return moveParticle(data, slot, acceleration, static_cast<float>(deltaOf(slot)));
    }
    case 0x26:
    {
        auto wrong = !std::isfinite(in(0, 0));
        data.age[slot] = wrong ? 0.0f : notBelowZero(in(0, 0), wrong);
        return wrong ? Result::ValueReplaced : Result::Ok;
    }
    case 0x28:
        if (blockEvents) deferEmittedEvent(*blockEvents, slot, in(0, 0));
        return Result::Ok;
    case kLbPublishSignal:
        if (blockEvents) blockEvents->publish(slot, data.id[slot], *plan.extra().signalOutputs[command.firstInput], {});
        return Result::Ok;
    case 0x27:
        if (command.attribute != kLbNoOwnAttribute)
        {
            const auto value = in(1, 0);
            if (!std::isfinite(value)) return Result::InvalidArgument;
            data.custom[command.attribute][slot] = value;
            return Result::Ok;
        }
        [[fallthrough]];
    default:
    {
        // The Location write, and Set Custom with a calculated number: the particle callback itself, with the packed inputs.
        const auto* descriptor = plan.bindings[command.node].descriptor;
        if (descriptor == nullptr) return Result::UnknownCustomNode;
        // #500: the words of the inputs and nothing else is written (the whole room is 2 KB); no particle callback reads defaults.
        alignas(16) float inputs[kLbCustomMaxInputs * 16];
        CustomValueSlot slots[kLbCustomMaxInputs];
        auto offset = std::uint32_t{0};
        for (auto input = 0u; input < command.inputCount; ++input)
        {
            const auto words = vmTypeWords(plan.inputTypes[command.firstInput + input]);
            slots[input] = {plan.inputTypes[command.firstInput + input], descriptor->inputIsColor[input], static_cast<std::uint16_t>(words), offset};
            for (auto word = 0u; word < packedWords(words); ++word) inputs[offset + word] = word < words ? in(input, word) : 0.0f;
            offset += packedWords(words);
        }
        auto invocation = CustomNodeInvocation{};
        invocation.inputs = inputs;
        invocation.inputCount = command.inputCount;
        invocation.inputSlots = slots;
        invocation.context = descriptor->context;
        setCurrent(slot);
        return descriptor->function(invocation);
    }
    }
}

// #500: Set Custom, for the block. What it writes no other command reads, and no other command writes it: the writes
// can wait until Move has not failed, so they need no copy of what was there.
void System::writeOwnAttributes(const BatchWork& work, const std::uint32_t* particles, std::size_t size, std::size_t first) noexcept
{
    const auto& plan = *work.plan;
    for (auto index = plan.generated; index < plan.commands.size(); ++index)
    {
        const auto& command = plan.commands[index];
        if (command.operation != 0x27) continue;
        const auto* in = work.column(plan.inputs[command.firstInput + 1]) + first;
        auto* own = particleData.custom[command.attribute].data();
        for (auto p = std::size_t{}; p < size; ++p) own[particles[p]] = in[p];
    }
}

// #270: the entry's commands one at a time over all the block's particles when every one is a built-in attribute write.
// Each touches only its own particle, so the per-particle order of the writes is kept. Returns false, with nothing
// changed, when a write would fail: the caller then runs the block particle by particle and reports the same error
// at the same particle.
auto System::runColumnCommands(BatchWork& work, const std::uint32_t* particles, std::size_t size,
    std::size_t first, std::vector<std::uint32_t>* deaths, BatchEvents* blockEvents) noexcept -> bool
{
    const auto& plan = *work.plan;
    auto& data = particleData;
    const std::size_t stride = work.width;
    const auto* commands = plan.commands.data() + plan.generated;
    const auto* commandsEnd = plan.commands.data() + plan.commands.size();
    auto move = false, own = false;
    for (const auto* entry = commands; entry != commandsEnd; ++entry)
    {
        const auto& command = *entry;
        if (command.operation < 0x20 || command.operation > 0x26)
        {
            if (command.operation == 0x27 && command.attribute != kLbNoOwnAttribute &&
                finiteWords(work.column(plan.inputs[command.firstInput + 1]) + first, 1, size))
            {
                own = true;
                continue;
            }
            return false;
        }
        const auto* in = work.column(plan.inputs[command.firstInput]) + first;
        auto bad = 0u;
        switch (command.operation)
        {
        case 0x23:
            for (auto p = std::size_t{}; p < size; ++p) bad |= (in[p] < 0 || in[stride + p] < 0) ? 1u : 0u;
            break;
        case 0x24: for (auto p = std::size_t{}; p < size; ++p) bad |= in[p] < 0 ? 1u : 0u; break;
        case 0x25: move = true; break;
        case 0x26:
            for (auto p = std::size_t{}; p < size; ++p)
            {
                auto bits = std::uint32_t{};
                std::memcpy(&bits, in + p, sizeof(bits));
                bad |= ((bits & 0x7f800000u) == 0x7f800000u || in[p] < 0) ? 1u : 0u;
            }
            break;
        default: break;
        }
        if (bad != 0) return false;
    }
    Column<float>* written[13] = {&data.position[0], &data.position[1], &data.position[2], &data.velocity[0],
        &data.velocity[1], &data.velocity[2], &data.color[0], &data.color[1], &data.color[2], &data.color[3],
        &data.size[0], &data.size[1], &data.life};
    // What the writes overwrite, kept while Move may still fail so the per-particle replay starts from the same state.
    float snapshot[13 * kLbLanes];
    double ageSnapshot[kLbLanes];
    if (move)
    {
        for (auto word = 0u; word < 13; ++word)
            for (auto p = std::size_t{}; p < size; ++p) snapshot[word * kLbLanes + p] = (*written[word])[particles[p]];
        for (auto p = std::size_t{}; p < size; ++p) ageSnapshot[p] = data.age[particles[p]];
    }
    const auto dt = static_cast<float>(stepDelta);
    auto bad = 0u;
    for (const auto* entry = commands; entry != commandsEnd; ++entry)
    {
        const auto& command = *entry;
        const auto* in = work.column(plan.inputs[command.firstInput]) + first;
        const auto write = [&](auto& columns, unsigned words) noexcept {
            for (auto word = 0u; word < words; ++word)
            {
                auto* column = columns[word].data();
                for (auto p = std::size_t{}; p < size; ++p) column[particles[p]] = in[word * stride + p];
            }
        };
        switch (command.operation)
        {
        case 0x20: write(data.position, 3); break;
        case 0x21: write(data.velocity, 3); break;
        case 0x22: write(data.color, 4); break;
        case 0x23: write(data.size, 2); break;
        case 0x24: for (auto p = std::size_t{}; p < size; ++p) data.life[particles[p]] = in[p]; break;
        case 0x25:
            // moveParticle, lane by lane over the block.
            for (auto word = 0u; word < 3; ++word)
            {
                auto* velocity = data.velocity[word].data();
                auto* position = data.position[word].data();
                for (auto p = std::size_t{}; p < size; ++p)
                {
                    const auto slot = particles[p];
                    const auto v = velocity[slot] + in[word * stride + p] * dt;
                    const auto x = position[slot] + v * dt;
                    velocity[slot] = v;
                    position[slot] = x;
                    auto vBits = std::uint32_t{}, xBits = std::uint32_t{};
                    std::memcpy(&vBits, &v, sizeof(vBits));
                    std::memcpy(&xBits, &x, sizeof(xBits));
                    bad |= ((vBits & 0x7f800000u) == 0x7f800000u || (xBits & 0x7f800000u) == 0x7f800000u) ? 1u : 0u;
                }
            }
            break;
        case 0x26: for (auto p = std::size_t{}; p < size; ++p) data.age[particles[p]] = in[p]; break;
        default: break;
        }
    }
    if (bad != 0)
    {
        for (auto word = 0u; word < 13; ++word)
            for (auto p = std::size_t{}; p < size; ++p) (*written[word])[particles[p]] = snapshot[word * kLbLanes + p];
        for (auto p = std::size_t{}; p < size; ++p) data.age[particles[p]] = ageSnapshot[p];
        return false;
    }
    if (own) writeOwnAttributes(work, particles, size, first);
    if (deaths)
        for (auto p = std::size_t{}; p < size; ++p)
        {
            const auto slot = particles[p];
            if (over(slot))
            {
                data.active[slot] = false;
                deaths->push_back(slot);
            }
        }
    return true;
}

// #151: whether particle p did not send the Signal this command answers.
inline auto masked(const BatchWork& work, const BatchCommand& command, std::size_t p) noexcept -> bool
{
    return command.mask != kLbNoMask && work.column(command.mask)[p] == 0;
}

// What a plan with Compare nodes or gates does before a block's commands. Returns the first command left to run for the
// block.
auto System::runCompareCommands(BatchWork& work, const std::uint32_t* particles, std::size_t first,
    std::size_t size, BatchEvents* blockEvents) noexcept -> std::size_t
{
    const auto& plan = *work.plan;
    // #151: the block's values hold, so its Compare nodes now remember this step's condition (the interpreter commits
    // it here too).
    for (auto index = std::size_t{}; index < plan.conditionColumns.size(); ++index)
    {
        auto* last = particleData.conditions[index].data();
        if (plan.conditionColumns[index] == kLbNoMask) continue; // its branch does not run
        const auto* now = work.column(plan.conditionColumns[index]) + first;
        for (auto p = std::size_t{}; p < size; ++p) last[particles[first + p]] = now[p] != 0 ? 1 : 0;
    }
    storeGates(work, particleData, particles, first, size);
    keepValues(work, particles, first, size);
    auto sends = false;
    for (const auto mask : plan.masks)
    {
        const auto* sent = work.column(mask) + first;
        auto any = 0u;
        for (auto p = std::size_t{}; p < size; ++p) any |= sent[p] != 0 ? 1u : 0u;
        sends |= any != 0;
    }
    if (!sends) return plan.generated;
    // The Compare nodes' commands before the entry's. For the whole block at once when none of them can fail; else
    // particle by particle below, so that the first error is the interpreter's.
    auto ahead = plan.generatedFirst;
    for (auto index = std::size_t{}; index < plan.generated && ahead; ++index)
    {
        const auto& command = plan.commands[index];
        if (command.operation == 0x27) // #500: any finite number
        {
            const auto* in = work.column(plan.inputs[command.firstInput + 1]);
            for (auto p = first; p < first + size; ++p) ahead &= masked(work, command, p) || std::isfinite(in[p]);
        }
        if (command.operation != 0x23 && command.operation != 0x24 && command.operation != 0x26) continue;
        for (auto word = 0u; word < (command.operation == 0x23 ? 2u : 1u); ++word)
        {
            const auto* in = work.column(plan.inputs[command.firstInput] + word);
            for (auto p = first; p < first + size; ++p) ahead &= masked(work, command, p) || (std::isfinite(in[p]) && in[p] >= 0);
        }
    }
    if (!ahead) return 0;
    for (auto p = first; p < first + size; ++p)
        for (auto index = std::size_t{}; index < plan.generated; ++index)
            if (!masked(work, plan.commands[index], p))
                static_cast<void>(runBatchCommand(work, plan.commands[index], particles[p], p, blockEvents));
    return plan.generated;
}

void System::keepValues(const BatchWork& work, const std::uint32_t* particles, std::size_t first, std::size_t size) noexcept
{
    const auto& plan = *work.plan;
    if (!plan.extra().keepsValues() || plan.spawnStage) return; // it runs once
    for (const auto& node : plan.extra().temporals)
    {
        auto* evaluated = particleData.logical[node.state].data();
        for (auto p = first; p < first + size; ++p) evaluated[particles[p]] = 1;
        for (auto word = 0u; word < node.settings.width; ++word)
        {
            auto* kept = particleData.logical[node.state + 1 + word].data();
            const auto* in = work.column(node.input + word);
            for (auto p = first; p < first + size; ++p) kept[particles[p]] = in[p];
        }
    }
    for (auto index = std::size_t{}; index < plan.extra().clocks.size(); ++index)
    {
        auto* clock = particleData.clocks[index].data();
        for (auto p = first; p < first + size; ++p) clock[particles[p]] = branchClock(clock[particles[p]], plan.extra().clocks[index].runs);
    }
}

void System::keepOutputs(const BatchWork& work, const std::uint32_t* particles, std::size_t first, std::size_t size,
    BatchEvents& blockEvents) const noexcept
{
    const auto& plan = *work.plan;
    for (auto p = first; p < first + size; ++p)
        for (const auto& output : plan.extra().outputs)
        {
            auto values = std::array<double, 4>{};
            for (auto word = 0u; word < output.io->width; ++word)
                values[word] = wordToDouble(work.column(plan.inputs[output.input] + word)[p], plan.inputTypes[output.input]);
            blockEvents.publish(particles[p], particleData.id[particles[p]], *output.io, values);
        }
}

// The commands of particles[first, first + size) (at most one 32-particle block), whose values are in the plan's
// columns at the same lanes.
auto System::runBatchCommands(BatchWork& work, const std::uint32_t* particles, std::size_t first,
    std::size_t size, std::vector<std::uint32_t>* deaths, BatchEvents* blockEvents) noexcept -> Result
{
    const auto& plan = *work.plan;
    if (plan.masks.empty() && plan.gates.empty()) keepValues(work, particles, first, size);
    const auto begin = plan.masks.empty() && plan.gates.empty() ? std::size_t{}
        : runCompareCommands(work, particles, first, size, blockEvents);
    if (begin == plan.generated && !plan.entryMasked && !updatesSpreadBirths() &&
        runColumnCommands(work, particles + first, size, first, deaths, blockEvents))
    {
        if (blockEvents && !plan.extra().outputs.empty()) keepOutputs(work, particles, first, size, *blockEvents);
        return Result::Ok;
    }
    for (auto p = first; p < first + size; ++p)
    {
        const auto slot = particles[p];
        for (auto index = begin; index < plan.commands.size(); ++index)
        {
            const auto& command = plan.commands[index];
            if (masked(work, command, p)) continue;
            const auto result = runBatchCommand(work, command, slot, p, blockEvents);
            if (result != Result::Ok && !told(plan, command.node, result, attributeNote(command.operation)))
            {
                work.failedNode = command.node;
                return result;
            }
        }
        if (blockEvents && !plan.extra().outputs.empty()) keepOutputs(work, particles, p, 1, *blockEvents);
        // Update retires the particle now; its death is recorded by the caller in slot order (#151).
        if (deaths && over(slot))
        {
            particleData.active[slot] = false;
            deaths->push_back(slot);
        }
    }
    return Result::Ok;
}

// #581: what the commands and the outputs read, and what is kept for the next step, leaves the program here.
void System::leaveValues(BatchWork& work, std::size_t size) noexcept
{
    const auto& plan = *work.plan;
    const auto leave = [&](std::uint32_t column, unsigned words) {
        for (auto word = 0u; word < words; ++word) value_rules::leave(work.column(column + word), size);
    };
    const auto input = [&](std::uint32_t index) {
        if (plan.inputTypes[index] != kLbTypeInt32) leave(plan.inputs[index], vmTypeWords(plan.inputTypes[index]));
    };
    for (const auto& command : plan.commands)
        if (command.operation != kLbPublishSignal)
            for (auto index = 0u; index < command.inputCount; ++index) input(command.firstInput + index);
    for (const auto& output : plan.extra().outputs) input(output.input);
    for (const auto& node : plan.extra().temporals) leave(node.input, node.settings.width);
}

auto System::evaluateBatch(BatchWork& work, const std::uint32_t* particles, std::size_t size, double time,
    const HostQualitySnapshot& quality, bool* commandsStarted, std::vector<std::uint32_t>* deaths,
    std::size_t* failedAt, BatchEvents* blockEvents) noexcept -> Result
{
    const auto& plan = *work.plan;
    if (failedAt) *failedAt = 0;
    if (work.uniformStatus != Result::Ok) return work.uniformStatus;
    auto valuesPhase = phase_timers::Scope{phase_timers::Phase::BatchValues};
    auto status = runBatchValues(work, particles, size, time, quality);
    valuesPhase.stop();
    if (status != Result::Ok)
    {
        if (size <= kLbBatchLanes) return status;
        // #270 D: a chunk wider than one block failed. Values are pure, so run it again block by block, values then
        // commands, as 32-particle blocks always ran: the first failing block and everything before it end up as
        // they would have. `failedAt` tells the caller where that block starts.
        for (auto first = std::size_t{}; first < size; first += kLbBatchLanes)
        {
            const auto count = std::min<std::size_t>(kLbBatchLanes, size - first);
            if (commandsStarted) *commandsStarted = false;
            status = runBatchValues(work, particles + first, count, time, quality);
            if (status == Result::Ok)
            {
                if (commandsStarted) *commandsStarted = true;
                if (work.wrongValues) leaveValues(work, count);
                status = runBatchCommands(work, particles + first, 0, count, deaths, blockEvents);
            }
            if (status != Result::Ok)
            {
                if (failedAt) *failedAt = first;
                return status;
            }
        }
        return Result::Ok;
    }
    phase_timers::Scope commandsPhase{phase_timers::Phase::BatchCommands};
    // All values are sampled before Signals, as in the interpreter. The Update caller requests ordered retirement as
    // well as the marker that distinguishes pure failures from already committed commands.
    if (commandsStarted) *commandsStarted = true;
    if (work.wrongValues) leaveValues(work, size);
    for (auto first = std::size_t{}; first < size; first += kLbBatchLanes)
    {
        status = runBatchCommands(work, particles, first, std::min<std::size_t>(kLbBatchLanes, size - first), deaths, blockEvents);
        if (status != Result::Ok)
        {
            if (failedAt) *failedAt = first;
            return status;
        }
    }
    return Result::Ok;
}
} // namespace liberafx::cpu_particle_detail
