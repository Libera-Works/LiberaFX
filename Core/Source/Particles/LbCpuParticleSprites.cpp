// #394: the live particles of a system straight into the arrays the GPU gets (docs/design/particle-layout.md, "Uploaded CPU
// particles"): one pass, only the columns the draw reads, no copy in between. LbCpuSpriteUpload.h says what is written.
#include "../Host/LbSpawnableHostInternal.h"
#include "../Renderer/Sprite/LbCpuSpriteUpload.h"
#include "liberafx/engine/Renderer/LbDrawnPlaces.h"
#include "LbCpuParticlesInternal.h"

#include <algorithm>
#include <cstring>

namespace liberafx {
namespace cpu_particle_sprites_detail {
using cpu_particle_detail::System;

// A particle in the columns.
struct ColumnSource final {
    const System& system;
    std::uint32_t slot;

    auto position(unsigned lane) const noexcept -> float { return system.particleData.position[lane][slot]; }
    auto velocity(unsigned lane) const noexcept -> float { return system.particleData.velocity[lane][slot]; }
    auto color(unsigned lane) const noexcept -> float { return system.particleData.color[lane][slot]; }
    auto size(unsigned lane) const noexcept -> float { return system.particleData.size[lane][slot]; }
    auto rotation() const noexcept -> float
    {
        return system.rotationChannel != System::kNoRenderChannel ? system.particleData.custom[system.rotationChannel][slot] : 0.0f;
    }
    auto age() const noexcept -> float { return static_cast<float>(system.particleData.age[slot]); }
    auto lifetime() const noexcept -> float { return system.particleData.life[slot]; }
    auto seed() const noexcept -> float { return cpu_particle_detail::renderRandom(system, slot); }
    auto id() const noexcept -> std::uint64_t { return system.particleData.id[slot]; }
    auto exactAge() const noexcept -> double { return system.particleData.age[slot]; }
    auto exactLife() const noexcept -> double { return system.particleData.life[slot]; }
    auto orientation(unsigned lane) const noexcept -> double
    {
        if (system.orientationChannel != System::kNoRenderChannel) return system.particleData.custom[system.orientationChannel + lane][slot];
        return lane == 3 ? 1.0 : 0.0;
    }
    auto custom(std::uint32_t index) const noexcept -> double
    {
        return index < system.particleData.custom.size() ? system.particleData.custom[index][slot] : 0.0;
    }
};

// A particle between two steps (#250); its Particle Custom values are those of the last step, as readRender gives them.
struct BlendedSource final : cpu_sprite_upload_detail::RenderSource {
    ColumnSource columns;
    auto custom(std::uint32_t index) const noexcept -> double { return columns.custom(index); }
};

} // namespace cpu_particle_sprites_detail

auto CpuParticleWorld::readSprites(const std::uint8_t systemId[16], std::size_t first, std::size_t count, const CpuSpriteUpload& upload,
    std::size_t& written, double blend) const noexcept -> Result
{
    using namespace cpu_particle_sprites_detail;
    using namespace cpu_sprite_upload_detail;
    written = 0;
    if (!systemId || count == 0 || !upload.program || !upload.particles ||
        (upload.box && !upload.rows) || !usable(*upload.program, upload.customSlots)) return Result::InvalidArgument;
    const auto found = std::find_if(impl_->systems.begin(), impl_->systems.end(),
        [&](const auto& item) { return std::memcmp(systemId, item->id.data(), 16) == 0; });
    if (found == impl_->systems.end()) return Result::InvalidHandle;
    const auto& system = **found;
    if (first > system.live) return Result::InvalidArgument;
    const auto& program = *upload.program;
    const auto layout = program.particleLayout;
    auto* words = upload.particles;
    const auto write = [&](const auto& source, double x, double y, double z, double width, double height) {
        auto* const next = gpu::writeGpuUpload(words, layout, source);
        writeInputs(program, words, source);
        words = next;
        if (upload.box) extend(*upload.box, upload.rows, x, y, z);
        if (upload.diagonal) extendDiagonal(*upload.diagonal, width, height);
    };
    count = std::min(count, system.live - first);
    const auto& data = system.particleData;
    const auto blends = blend < 1 && system.renderPrevious;
    for (auto index = std::size_t{}; index < count; ++index) {
        const auto slot = system.activeIndices[first + index];
        const auto columns = ColumnSource{system, slot};
        const auto* previous = blends ? cpu_particle_detail::renderPreviousFor(system, slot, blend) : nullptr;
        if (!previous) {
            write(columns, data.position[0][slot], data.position[1][slot], data.position[2][slot], data.size[0][slot], data.size[1][slot]);
            continue;
        }
        auto particle = RenderParticle{};
        cpu_particle_detail::readRender(system, slot, particle);
        cpu_particle_detail::blendRender(system, *previous, slot, blend, particle);
        write(BlendedSource{{particle, nullptr}, columns}, particle.position[0], particle.position[1], particle.position[2],
            particle.size[0], particle.size[1]);
    }
    written = count;
    return Result::Ok;
}

auto SpawnableHost::cpuParticleReadSprites(const SpawnableScope& scope, const std::uint8_t id[16], std::size_t first, std::size_t count,
    const CpuSpriteUpload& upload, std::size_t& written) const noexcept -> Result
{
    written = 0;
    if (!spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure != Result::Ok) return impl_->failure;
    if (scope.kind == SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->readSprites(id, first, count, upload, written, impl_->renderBlend()) : Result::InvalidHandle;
    const auto state = impl_->findTemplate(scope.containerId);
    const auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->readSprites(id, first, count, upload, written, impl_->renderBlend())
                                              : Result::InvalidHandle;
}

auto CpuParticleWorld::readPlaces(const std::uint8_t systemId[16], std::size_t first, std::size_t count, CpuParticlePlace* places,
    std::size_t& written) const noexcept -> Result
{
    written = 0;
    if (!systemId || count == 0 || !places) return Result::InvalidArgument;
    const auto found = std::find_if(impl_->systems.begin(), impl_->systems.end(),
        [&](const auto& item) { return std::memcmp(systemId, item->id.data(), 16) == 0; });
    if (found == impl_->systems.end()) return Result::InvalidHandle;
    const auto& system = **found;
    if (first > system.live) return Result::InvalidArgument;
    count = std::min(count, system.live - first);
    for (auto index = std::size_t{}; index < count; ++index) {
        const auto slot = system.activeIndices[first + index];
        places[index] = {slot, static_cast<std::uint32_t>(system.particleData.id[slot])};
    }
    written = count;
    return Result::Ok;
}

auto SpawnableHost::cpuParticlePlaces(const SpawnableScope& scope, const std::uint8_t id[16], std::size_t first, std::size_t count,
    CpuParticlePlace* places, std::size_t& written) const noexcept -> Result
{
    written = 0;
    if (!spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure != Result::Ok) return impl_->failure;
    if (scope.kind == SpawnableScopeKind::Effect)
        return impl_->cpuParticles ? impl_->cpuParticles->readPlaces(id, first, count, places, written) : Result::InvalidHandle;
    const auto state = impl_->findTemplate(scope.containerId);
    const auto instance = state ? impl_->findInstance(*state, scope.instanceId) : nullptr;
    return instance && instance->cpuParticles ? instance->cpuParticles->readPlaces(id, first, count, places, written)
                                              : Result::InvalidHandle;
}

} // namespace liberafx
