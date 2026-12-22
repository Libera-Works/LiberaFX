#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx {
namespace cpu_sprite_gpu_detail {

auto floatBits(float value) noexcept -> std::uint32_t
{
    auto bits = std::uint32_t{};
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

auto put(std::uint32_t* words, double value) noexcept -> void
{
    *words = floatBits(static_cast<float>(value));
}

} // namespace cpu_sprite_gpu_detail

auto renderParticleSeed(std::uint64_t id) noexcept -> double
{
    auto value = id + 0x9e3779b97f4a7c15ull;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ull;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebull;
    value ^= value >> 31;
    return static_cast<double>(value >> 11) * 0x1.0p-53;
}

auto cpuSpriteRandom01(std::uint64_t id) noexcept -> float
{
    auto x = id * 0x9E3779B97F4A7C15ull;
    x ^= x >> 31;
    return static_cast<float>((x >> 40) & 0xFFFFFFu) / 16777215.0f;
}

auto packCpuSpriteGpuParticles(const draw::CpuSpriteGpuProgram& program, const RenderParticle* particles,
    std::size_t count, const double* custom, std::size_t customSlots, std::uint32_t* particleWords,
    float* customWords, const float* randoms) noexcept -> Result
{
    using cpu_sprite_gpu_detail::put;
    using Source = draw::CpuSpriteGpuInput::Source;
    if (count == 0) return Result::Ok;
    const auto stride = static_cast<std::size_t>(program.customStride);
    if (!particles || !particleWords || (stride && !customWords)) return Result::InvalidArgument;
    for (const auto& input : program.inputs) {
        if (input.offset + input.width > stride) return Result::InvalidArgument;
        if (input.source == Source::Custom && (input.index >= customSlots || !custom)) return Result::InvalidArgument;
    }
    for (std::size_t index = 0; index < count; ++index) {
        const auto& particle = particles[index];
        auto* words = particleWords + index * kLbCpuSpriteGpuParticleWords;
        std::fill_n(words, kLbCpuSpriteGpuParticleWords, 0u);
        for (auto lane = 0u; lane < 3; ++lane) {
            put(words + gpu::kLbGpuParticlePositionOffset / 4 + lane, particle.position[lane]);
            put(words + gpu::kLbGpuParticleVelocityOffset / 4 + lane, particle.velocity[lane]);
        }
        put(words + gpu::kLbGpuParticleAgeOffset / 4, particle.age);
        put(words + gpu::kLbGpuParticleLifetimeOffset / 4, particle.life);
        for (auto lane = 0u; lane < 4; ++lane) put(words + gpu::kLbGpuParticleColorOffset / 4 + lane, particle.color[lane]);
        for (auto lane = 0u; lane < 2; ++lane) put(words + gpu::kLbGpuParticleSizeOffset / 4 + lane, particle.size[lane]);
        put(words + gpu::kLbGpuParticleRotationOffset / 4, particle.rotation);
        // The GPU seed stays 0: it is never read (CPU-mode programs read Seed from CustomData). Custom1 carries the CPU
        // instance random for the sprite-instances kernel's CPU flag.
        words[gpu::kLbGpuParticleAliveOffset / 4] = 1;
        words[gpu::kLbGpuParticleCustom1Offset / 4] = cpu_sprite_gpu_detail::floatBits(randoms ? randoms[index] : cpuSpriteRandom01(particle.id));
        if (!stride) continue;
        auto* out = customWords + index * stride;
        std::fill_n(out, stride, 0.0f);
        for (const auto& input : program.inputs) {
            auto* lanes = out + input.offset;
            switch (input.source) {
            case Source::Seed: lanes[0] = static_cast<float>(renderParticleSeed(particle.id)); break;
            case Source::Id: lanes[0] = static_cast<float>(static_cast<double>(particle.id)); break;
            case Source::NormalizedAge:
                lanes[0] = static_cast<float>(particle.life > 0 ? std::clamp(particle.age / particle.life, 0.0, 1.0) : 0.0);
                break;
            case Source::Orientation: {
                // #127: unit quaternion; a zero (or non-finite length) one reads identity, as in the CPU evaluator.
                const auto* q = particle.orientation;
                const auto length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
                if (std::isfinite(length) && length > 1e-12) {
                    for (auto lane = 0u; lane < 4; ++lane) lanes[lane] = static_cast<float>(q[lane] / length);
                } else {
                    lanes[0] = lanes[1] = lanes[2] = 0;
                    lanes[3] = 1;
                }
                break;
            }
            case Source::Custom: lanes[0] = static_cast<float>(custom[index * customSlots + input.index]); break;
            }
        }
    }
    return Result::Ok;
}

auto cpuSpriteGpuPositionBox(const RenderParticle* particles, std::size_t count, const double rows[12]) noexcept
    -> CpuSpriteGpuBox
{
    auto box = CpuSpriteGpuBox{};
    if (!particles || !rows) return box;
    for (auto index = std::size_t{}; index < count; ++index) {
        const auto* p = particles[index].position;
        double point[3];
        for (auto row = 0; row < 3; ++row)
            point[row] = rows[row * 4] * p[0] + rows[row * 4 + 1] * p[1] + rows[row * 4 + 2] * p[2] + rows[row * 4 + 3];
        if (!std::isfinite(point[0]) || !std::isfinite(point[1]) || !std::isfinite(point[2])) continue;
        for (auto axis = 0; axis < 3; ++axis) {
            box.min[axis] = box.valid ? std::min(box.min[axis], point[axis]) : point[axis];
            box.max[axis] = box.valid ? std::max(box.max[axis], point[axis]) : point[axis];
        }
        box.valid = true;
    }
    return box;
}

auto cpuSpriteGpuReach(const float* instances, std::size_t count, const double meshCentre[3], const double meshExtent[3],
    const CpuSpriteGpuBox& positions) noexcept -> double
{
    if (!instances || !meshCentre || !meshExtent || !positions.valid) return -1;
    auto reach = -1.0;
    for (auto index = std::size_t{}; index < count; ++index) {
        const auto* m = instances + index * 16;
        if (std::all_of(m, m + 12, [](float value) { return value == 0.0f; })) continue; // hidden
        auto finite = true;
        auto most = 0.0;
        for (auto row = 0; row < 3; ++row) {
            const auto* r = m + row * 4;
            const auto centre = double(r[3]) + r[0] * meshCentre[0] + r[1] * meshCentre[1] + r[2] * meshCentre[2];
            const auto half = std::abs(double(r[0])) * meshExtent[0] + std::abs(double(r[1])) * meshExtent[1] +
                std::abs(double(r[2])) * meshExtent[2];
            finite = finite && std::isfinite(centre) && std::isfinite(half);
            most = std::max({most, positions.min[row] - (centre - half), (centre + half) - positions.max[row]});
        }
        if (finite) reach = std::max(reach, most);
    }
    return reach;
}

auto cpuSpriteGpuSizeReach(const draw::CpuSpriteGpuProgram& program, const RenderParticle* particles, std::size_t count,
    double sizeScale, double lengthScale) noexcept -> double
{
    using SizeSource = draw::CpuSpriteGpuProgram::SizeSource;
    if (!std::isfinite(lengthScale)) return -1;
    if (program.sizeSource == SizeSource::Constant) {
        const auto diagonal = std::sqrt(program.sizeConstant[0] * program.sizeConstant[0] + program.sizeConstant[1] * program.sizeConstant[1]);
        return std::isfinite(diagonal) ? 0.5 * diagonal * std::abs(lengthScale) : -1;
    }
    if (program.sizeSource != SizeSource::Particle || !particles || !std::isfinite(sizeScale)) return -1;
    auto largest = -1.0;
    for (auto index = std::size_t{}; index < count; ++index) {
        const auto diagonal = std::sqrt(particles[index].size[0] * particles[index].size[0] + particles[index].size[1] * particles[index].size[1]);
        if (std::isfinite(diagonal)) largest = std::max(largest, diagonal);
    }
    return largest < 0 ? -1 : 0.5 * largest * std::abs(sizeScale) * std::abs(lengthScale);
}

} // namespace liberafx
