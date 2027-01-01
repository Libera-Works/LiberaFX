// #437 (docs/design/spread-births.md): the births of a step along the way of the Emitter Matrix, and what every birth has in
// common on the batch path and in the interpreter.
#include "LbCpuParticlesInternal.h"

#include <algorithm>

namespace liberafx::cpu_particle_detail {
void System::spreadStep(Instance& root, bool emitting, bool jumped, std::uint64_t hostStep, double plain) noexcept
{
    auto& spread = *birthSpread;
    spread.active = false;
    auto current = birth_spread::Matrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto total = 0.0, whole = 0.0;
    auto known = emitting;
    if (known && nonzero(emissionSource)) known = spread.rates.read(root, program->rateNodes, total, whole);
    else
    {
        whole = spread.track.whole + plain;
        total = whole + remainder;
    }
    for (auto row = 0u; row < 4 && known && spread.placed; ++row)
    {
        auto values = std::array<double, 4>{};
        auto width = std::uint8_t{};
        known = root.valueComponents(program->emitterRowIds[row].data(), values.data(), width) == Result::Ok && width == 4;
        std::copy(values.begin(), values.end(), current.begin() + row * 4);
    }
    if (!known)
    {
        spread.track.started = false;
        return;
    }
    if (!spread.track.started) spread.firstStep = hostStep;
    auto previous = birth_spread::Matrix{};
    if (!spread.track.advance(current, total, whole, jumped, spread.births, previous)) return;
    // The host's first step with a system can come in two parts, as at its start. The GPU has it as one, which spreads nothing.
    if (!spread.births.moves && hostStep == spread.firstStep) return;
    if (spread.births.moves) spread.way = birth_spread::makeWay(previous, current);
    spread.firstId = nextId;
    spread.step = stepDelta;
    spread.active = true;
}

void System::fillBirths(BatchWork& work, const std::uint32_t* particles, std::size_t size) noexcept
{
    if (!birthSpread || !birthSpread->places()) return;
    for (auto p = std::size_t{}; p < size; ++p)
    {
        const auto rows = birthSpread->way.at(birthSpread->part(particleData.id[particles[p]]));
        for (const auto& uniform : work.plan->uniforms)
            if (uniform.emitterEntry < rows.size()) work.column(uniform.column)[p] = static_cast<float>(rows[uniform.emitterEntry]);
    }
}

auto System::born(std::uint32_t slot) noexcept -> bool
{
    auto& data = particleData;
    if (data.life[slot] <= 0) return false;
    if (!birthSpread || !birthSpread->active || customUpdateAge) return true;
    data.age[slot] = birthSpread->lived(data.id[slot]);
    return !over(slot);
}

auto System::bear(std::uint32_t slot, double time, const HostQualitySnapshot& quality) noexcept -> Result
{
    if (birthSpread && birthSpread->places())
    {
        const auto rows = birthSpread->way.at(birthSpread->part(particleData.id[slot]));
        for (const auto& io : program->stages[0].io)
            for (auto lane = 0u; io.emitterRow < 3 && lane < io.width; ++lane)
                boundInputs[io.input][lane] = rows[io.emitterRow * 4 + io.component + lane];
    }
    const auto result = run(slot, 0, time, quality);
    if (result != Result::Ok || !born(slot)) return result;
    const auto first = FirstUpdate{*this};
    return run(slot, 1, time, quality);
}

void System::finishBirth(std::uint32_t slot) noexcept
{
    auto& data = particleData;
    if (pathIndex) pathIndex->noteBirth(slot, data.id[slot]);
    holdAge(slot);
    // A spread birth may be over within its step.
    const auto dead = data.life[slot] <= 0 || (birthSpread && birthSpread->active && data.age[slot] >= data.life[slot]);
    if (dead) recordEventPoint(kLbEventDeath, slot);
    data.active[slot] = !dead;
    live += dead ? 0 : 1;
}
} // namespace liberafx::cpu_particle_detail
