#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "LbCpuSpriteUpload.h"
#include <algorithm>
#include <cmath>

namespace liberafx {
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
    using namespace cpu_sprite_upload_detail;
    if (count == 0) return Result::Ok;
    const auto stride = std::size_t{program.customStride};
    if (!particles || !particleWords || (stride && !customWords) || !usable(program, custom ? customSlots : 0)) return Result::InvalidArgument;
    for (auto index = std::size_t{}; index < count; ++index) {
        const auto source = RenderSource{particles[index], custom + (custom ? index * customSlots : 0),
            randoms ? randoms[index] : cpuSpriteRandom01(particles[index].id)};
        particleWords = gpu::writeGpuUpload(particleWords, program.particleLayout, source);
        if (stride) writeInputs(program, customWords + index * stride, source);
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
        cpu_sprite_upload_detail::extend(box, rows, p[0], p[1], p[2]);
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

auto cpuSpriteGpuDiagonalReach(const draw::CpuSpriteGpuProgram& program, double diagonal, double sizeScale, double lengthScale) noexcept
    -> double
{
    using SizeSource = draw::CpuSpriteGpuProgram::SizeSource;
    if (!std::isfinite(lengthScale)) return -1;
    if (program.sizeSource == SizeSource::Constant) {
        const auto constant = std::sqrt(program.sizeConstant[0] * program.sizeConstant[0] + program.sizeConstant[1] * program.sizeConstant[1]);
        return std::isfinite(constant) ? 0.5 * constant * std::abs(lengthScale) : -1;
    }
    if (program.sizeSource != SizeSource::Particle || !std::isfinite(sizeScale)) return -1;
    return diagonal < 0 ? -1 : 0.5 * diagonal * std::abs(sizeScale) * std::abs(lengthScale);
}

auto cpuSpriteGpuSizeReach(const draw::CpuSpriteGpuProgram& program, const RenderParticle* particles, std::size_t count,
    double sizeScale, double lengthScale) noexcept -> double
{
    auto largest = -1.0;
    if (program.sizeSource == draw::CpuSpriteGpuProgram::SizeSource::Particle && particles)
        for (auto index = std::size_t{}; index < count; ++index)
            cpu_sprite_upload_detail::extendDiagonal(largest, particles[index].size[0], particles[index].size[1]);
    return cpuSpriteGpuDiagonalReach(program, largest, sizeScale, lengthScale);
}

} // namespace liberafx
