// #250 render interpolation of a fixed-step effect (docs/design/time-determinism.md, "Fixed step"). Just before the
// last step of an advance the host copies what every live particle draws (captureRenderPrevious); render readers then
// mix that previous step with the current one by the clock's alpha, so the drawn frame moves smoothly between steps
// at any frame rate. Render-side only: the simulation never reads the copy, so stepping stays bit-identical.
#include "LbCpuParticlesInternal.h"

#include <cmath>

namespace liberafx::cpu_particle_detail {
namespace {
auto mix(double previous, double current, double blend) noexcept -> double
{
    return previous + (current - previous) * blend;
}
} // namespace

auto renderPreviousFor(const System& system, std::uint32_t slot, double blend) noexcept -> const RenderPrevious*
{
    const auto* previous = system.renderPrevious.get();
    if (!(blend < 1) || !previous || slot >= previous->id.size()) return nullptr;
    const auto id = system.particleData.id[slot];
    return id != 0 && previous->id[slot] == id ? previous : nullptr;
}

void blendSnapshot(const RenderPrevious& previous, std::uint32_t slot, double blend, CpuParticleSnapshot& out) noexcept
{
    for (auto lane = 0u; lane < 3; ++lane)
        out.position[lane] = static_cast<float>(mix(previous.position[lane][slot], out.position[lane], blend));
    for (auto lane = 0u; lane < 4; ++lane)
        out.color[lane] = static_cast<float>(mix(previous.color[lane][slot], out.color[lane], blend));
    for (auto lane = 0u; lane < 2; ++lane)
        out.size[lane] = static_cast<float>(mix(previous.size[lane][slot], out.size[lane], blend));
}

void blendTiming(const RenderPrevious& previous, std::uint32_t slot, double blend, CpuParticleTiming& out) noexcept
{
    out.age = mix(previous.age[slot], out.age, blend);
}

void readRender(const System& system, std::uint32_t slot, RenderParticle& out) noexcept
{
    const auto& data = system.particleData;
    for (auto lane = 0u; lane < 3; ++lane) {
        out.position[lane] = data.position[lane][slot];
        out.velocity[lane] = data.velocity[lane][slot];
    }
    for (auto lane = 0u; lane < 4; ++lane) out.color[lane] = data.color[lane][slot];
    for (auto lane = 0u; lane < 2; ++lane) out.size[lane] = data.size[lane][slot];
    out.age = data.age[slot];
    out.life = data.life[slot];
    out.id = data.id[slot];
    out.random = renderRandom(system, slot);
    // #127: Rotation and Orientation live in custom channels only when a stage uses them.
    out.rotation = system.rotationChannel != System::kNoRenderChannel ? data.custom[system.rotationChannel][slot] : 0.0;
    for (auto lane = 0u; lane < 4; ++lane)
        out.orientation[lane] = system.orientationChannel != System::kNoRenderChannel ?
            data.custom[system.orientationChannel + lane][slot] : lane == 3 ? 1.0 : 0.0;
}

void blendRender(const System& system, const RenderPrevious& previous, std::uint32_t slot, double blend,
    RenderParticle& out) noexcept
{
    for (auto lane = 0u; lane < 3; ++lane) out.position[lane] = mix(previous.position[lane][slot], out.position[lane], blend);
    for (auto lane = 0u; lane < 4; ++lane) out.color[lane] = mix(previous.color[lane][slot], out.color[lane], blend);
    for (auto lane = 0u; lane < 2; ++lane) out.size[lane] = mix(previous.size[lane][slot], out.size[lane], blend);
    out.age = mix(previous.age[slot], out.age, blend);
    if (system.rotationChannel != System::kNoRenderChannel)
        out.rotation = mix(previous.rotation[slot], out.rotation, blend);
    if (system.orientationChannel == System::kNoRenderChannel) return;
    // Normalised lerp on the shorter arc; a degenerate mix keeps the current orientation.
    auto dot = 0.0;
    for (auto lane = 0u; lane < 4; ++lane) dot += previous.orientation[lane][slot] * out.orientation[lane];
    const auto sign = dot < 0 ? -1.0 : 1.0;
    double mixed[4]{};
    auto length = 0.0;
    for (auto lane = 0u; lane < 4; ++lane)
    {
        mixed[lane] = mix(sign * previous.orientation[lane][slot], out.orientation[lane], blend);
        length += mixed[lane] * mixed[lane];
    }
    length = std::sqrt(length);
    if (!(length > 1e-12) || !std::isfinite(length)) return;
    for (auto lane = 0u; lane < 4; ++lane) out.orientation[lane] = mixed[lane] / length;
}

void blendMaterial(const System& system, const RenderPrevious& previous, std::uint32_t slot, double blend,
    LiberaParticleMaterialValues& out) noexcept
{
    const auto age = mix(previous.age[slot], system.particleData.age[slot], blend);
    const auto life = system.particleData.life[slot];
    out.standard[0] = life > 0 ? static_cast<float>(std::clamp(age / life, 0.0, 1.0)) : 0;
    out.standard[1] = static_cast<float>(age);
    for (auto lane = 0u; lane < 4; ++lane)
        out.color[lane] = static_cast<float>(mix(previous.color[lane][slot], out.color[lane], blend));
}
} // namespace liberafx::cpu_particle_detail

namespace liberafx {
auto CpuParticleWorld::captureRenderPrevious() noexcept -> Result
{
    using cpu_particle_detail::RenderPrevious;
    using cpu_particle_detail::System;
    for (auto& pointer : impl_->systems)
    {
        auto& system = *pointer;
        const auto& data = system.particleData;
        try
        {
            if (!system.renderPrevious) system.renderPrevious = std::make_unique<RenderPrevious>();
            auto& previous = *system.renderPrevious;
            // Grows with the slots (never shrinks), as the particle columns do.
            if (previous.id.size() < data.slots)
            {
                previous.id.resize(data.slots);
                for (auto& lane : previous.position) lane.resize(data.slots);
                for (auto& lane : previous.color) lane.resize(data.slots);
                for (auto& lane : previous.size) lane.resize(data.slots);
                previous.age.resize(data.slots);
                if (system.rotationChannel != System::kNoRenderChannel) previous.rotation.resize(data.slots);
                if (system.orientationChannel != System::kNoRenderChannel)
                    for (auto& lane : previous.orientation) lane.resize(data.slots);
            }
        }
        catch (const std::bad_alloc&)
        {
            dropRenderPrevious();
            return Result::InsufficientWork;
        }
        auto& previous = *system.renderPrevious;
        std::fill(previous.id.begin(), previous.id.end(), std::uint64_t{});
        for (auto index = std::size_t{}; index < system.live; ++index)
        {
            const auto slot = system.activeIndices[index];
            previous.id[slot] = data.id[slot];
            for (auto lane = 0u; lane < 3; ++lane) previous.position[lane][slot] = data.position[lane][slot];
            for (auto lane = 0u; lane < 4; ++lane) previous.color[lane][slot] = data.color[lane][slot];
            for (auto lane = 0u; lane < 2; ++lane) previous.size[lane][slot] = data.size[lane][slot];
            previous.age[slot] = data.age[slot];
            if (system.rotationChannel != System::kNoRenderChannel)
                previous.rotation[slot] = data.custom[system.rotationChannel][slot];
            if (system.orientationChannel != System::kNoRenderChannel)
                for (auto lane = 0u; lane < 4; ++lane)
                    previous.orientation[lane][slot] = data.custom[system.orientationChannel + lane][slot];
        }
    }
    return Result::Ok;
}

void CpuParticleWorld::dropRenderPrevious() noexcept
{
    for (auto& system : impl_->systems) system->renderPrevious.reset();
}
} // namespace liberafx
