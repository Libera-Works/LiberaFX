// #390 A run without a graphics device: what the CPU side of an effect would read from the GPU.
#include "LbSpawnableHostInternal.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include <algorithm>
#include <string>
#include <vector>

namespace liberafx {

auto SpawnableHost::noGraphicsWarning() const -> std::string
{
    auto particles = false, fluids = false, grids = false, points = false, depth = false;
    const auto world = [&](const CpuParticleWorld* cpu) {
        depth = depth || cpu && cpu->usesSceneDepth();
        points = points || cpu && cpu->readsGpuPointSets();
    };
    const auto scope = [&](const std::vector<std::uint8_t>& containers, const std::vector<std::uint8_t>& programs,
        const std::vector<std::uint8_t>& render) {
        if (containers.empty() && programs.empty()) return;
        auto payload = gpu_payload::ScopePayload{};
        const auto json = gpu_payload::ScopeJson{containers.data(), containers.size(), programs.data(), programs.size(), render.data(), render.size()};
        if (gpu_payload::readGpuPayload(json, payload) != Result::Ok) return; // nothing of it runs here
        for (const auto& program : payload.programs)
        {
            particles = particles || program.fieldSource;
            grids = grids || !program.particleFields.empty();
        }
        for (const auto& fluid : payload.fluids2D) fluids = fluids || !fluid.field.tags.empty();
        for (const auto& fluid : payload.fluids3D)
        {
            particles = particles || fluid.fieldSource;
            fluids = fluids || !fluid.field.tags.empty();
        }
    };
    const auto& data = package();
    scope(data.rootGpuContainersJson, data.rootGpuProgramsJson, data.rootRenderConfiguration);
    for (const auto& entry : data.templates) scope(entry.gpuContainersJson, entry.gpuProgramsJson, entry.renderConfiguration);
    world(impl_->cpuParticles.get());
    for (const auto& state : impl_->templates) world(state->cpuDescriptorWorld.get());
    auto text = std::string{};
    const auto add = [&](bool used, const char* name) {
        if (used) text += (text.empty() ? "" : ", ") + std::string{name};
    };
    add(particles, "World Field of GPU particles or Fluid 3D");
    add(fluids, "Fluid Field");
    add(grids, "Particle Field of GPU particles");
    add(points, "Point Set of GPU particles");
    add(depth, "Scene Depth");
    if (text.empty()) return text;
    text = "There is no graphics device, so these values from the GPU stay empty: " + text + ".";
    auto names = std::vector<std::string>{};
    const auto output = [&](std::uint8_t kind, const std::string& name) {
        const auto sent = kind == static_cast<std::uint8_t>(NamedIoKind::OutputSignal) || kind == static_cast<std::uint8_t>(NamedIoKind::OutputProperty);
        if (sent && !name.empty() && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    };
    for (const auto& port : data.gameIoPorts) output(port.kind, port.name);
    for (const auto& state : impl_->templates)
    {
        auto port = ProgramGameIoPort{};
        for (auto index = std::size_t{}; state->program.gameIoPort(index, port); ++index) output(port.kind, port.name);
    }
    if (names.empty()) return text;
    text += " An output that depends on them sends 0 or \"no hit\". The outputs of this effect: ";
    for (const auto& name : names) text += (&name == &names.front() ? "" : ", ") + name;
    return text + ".";
}

} // namespace liberafx
