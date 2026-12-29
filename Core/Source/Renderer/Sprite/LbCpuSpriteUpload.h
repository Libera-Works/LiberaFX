// #394: how one CPU particle becomes the rows of its draw. The two readers of the particles, the copies of
// the engines (LbCpuSpriteGpu.cpp) and the columns of the simulation (LbCpuParticleSprites.cpp), share it, so both give the same
// bits.
#pragma once

#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace liberafx::cpu_sprite_upload_detail {

// Whether program can be packed with so many Particle Custom slots.
inline auto usable(const draw::CpuSpriteGpuProgram& program, std::size_t customSlots) noexcept -> bool
{
    if (!gpu::gpuUploadLayoutKnown(program.particleLayout)) return false;
    for (const auto& input : program.inputs) {
        if (!gpu::validGpuNamedWord(input.offset, input.width, program.particleLayout)) return false;
        if (input.source == draw::CpuSpriteGpuInput::Source::Custom && input.index >= customSlots) return false;
    }
    return true;
}

// The program's named attributes in one uploaded particle, whose named rows are zeros (writeGpuUpload). source: id, age and life (as double), orientation by lane, custom by slot.
template <class Source> void writeInputs(const draw::CpuSpriteGpuProgram& program, std::uint32_t* particle, const Source& source) noexcept
{
    using Input = draw::CpuSpriteGpuInput::Source;
    for (const auto& input : program.inputs) {
        float lanes[4]{};
        switch (input.source) {
        case Input::Seed: lanes[0] = static_cast<float>(renderParticleSeed(source.id())); break;
        case Input::Id: lanes[0] = static_cast<float>(static_cast<double>(source.id())); break;
        case Input::NormalizedAge: {
            const auto age = source.exactAge();
            const auto life = source.exactLife();
            lanes[0] = static_cast<float>(life > 0 ? std::clamp(age / life, 0.0, 1.0) : 0.0);
            break;
        }
        case Input::Orientation: {
            // #127: unit quaternion; a zero (or non-finite length) one reads identity, as in the CPU evaluator.
            const double q[4]{source.orientation(0), source.orientation(1), source.orientation(2), source.orientation(3)};
            const auto length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            if (std::isfinite(length) && length > 1e-12) {
                for (auto lane = 0u; lane < 4; ++lane) lanes[lane] = static_cast<float>(q[lane] / length);
            } else {
                lanes[0] = lanes[1] = lanes[2] = 0;
                lanes[3] = 1;
            }
            break;
        }
        case Input::Custom: lanes[0] = static_cast<float>(source.custom(input.index)); break;
        }
        std::memcpy(particle + input.offset, lanes, input.width * sizeof(float));
    }
}

// Grows box by one position through rows; a position that is not finite is skipped.
inline void extend(CpuSpriteGpuBox& box, const double rows[12], double x, double y, double z) noexcept
{
    double point[3];
    for (auto row = 0; row < 3; ++row)
        point[row] = rows[row * 4] * x + rows[row * 4 + 1] * y + rows[row * 4 + 2] * z + rows[row * 4 + 3];
    if (!std::isfinite(point[0]) || !std::isfinite(point[1]) || !std::isfinite(point[2])) return;
    for (auto axis = 0; axis < 3; ++axis) {
        box.min[axis] = box.valid ? std::min(box.min[axis], point[axis]) : point[axis];
        box.max[axis] = box.valid ? std::max(box.max[axis], point[axis]) : point[axis];
    }
    box.valid = true;
}

inline void extendDiagonal(double& largest, double width, double height) noexcept
{
    const auto diagonal = std::sqrt(width * width + height * height);
    if (std::isfinite(diagonal)) largest = std::max(largest, diagonal);
}

// A particle as the engines copy it (RenderParticle).
struct RenderSource {
    const RenderParticle& particle;
    const double* customs;
    float random;

    auto position(unsigned lane) const noexcept -> float { return static_cast<float>(particle.position[lane]); }
    auto velocity(unsigned lane) const noexcept -> float { return static_cast<float>(particle.velocity[lane]); }
    auto color(unsigned lane) const noexcept -> float { return static_cast<float>(particle.color[lane]); }
    auto size(unsigned lane) const noexcept -> float { return static_cast<float>(particle.size[lane]); }
    auto rotation() const noexcept -> float { return static_cast<float>(particle.rotation); }
    auto age() const noexcept -> float { return static_cast<float>(particle.age); }
    auto lifetime() const noexcept -> float { return static_cast<float>(particle.life); }
    auto seed() const noexcept -> float { return random; }
    auto id() const noexcept -> std::uint64_t { return particle.id; }
    auto exactAge() const noexcept -> double { return particle.age; }
    auto exactLife() const noexcept -> double { return particle.life; }
    auto orientation(unsigned lane) const noexcept -> double { return particle.orientation[lane]; }
    auto custom(std::uint32_t slot) const noexcept -> double { return customs[slot]; }
};

} // namespace liberafx::cpu_sprite_upload_detail
