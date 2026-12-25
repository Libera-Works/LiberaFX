// #391: what a package needs of an engine's renderer, for the check at an import (docs/design/target-renderers.md, section 6).
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Procedural/LbProceduralAdapter.h"
#include "liberafx/engine/Renderer/LbPostProcess.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace liberafx::package_needs_detail
{
auto needsOf(const draw::Target& target) -> std::uint32_t
{
    return target.kind == draw::TargetKind::RenderTexture ? kLbNeedsRenderTargets : 0u;
}

auto needsOf(const draw::RenderDescription& description) -> std::uint32_t
{
    auto needs = std::uint32_t{};
    for (const auto& draw : description.draws)
    {
        needs |= needsOf(draw.target);
        if (draw.kind == draw::Kind::Decal) needs |= kLbNeedsDecals;
        if (draw.soft.distance > 0) needs |= kLbNeedsDepthFade;
    }
    for (const auto& resource : description.procedural)
    {
        // A texture without an identity changes while the effect plays: an import makes no file of it.
        if (resource.kind == draw::ProceduralKind::Texture && resource.identity.empty()) needs |= kLbNeedsMovingTextures;
        if (resource.kind == draw::ProceduralKind::Material && procedural_adapter::readsDepthFade(resource.definition))
            needs |= kLbNeedsDepthFade;
    }
    return needs;
}

// off: the systems that never run at the renderer's Feature Level.
auto needsOf(const gpu_payload::ScopePayload& scope, const std::vector<std::array<std::uint8_t, 16>>& off) -> std::uint32_t
{
    const auto runs = [&](const auto& fluid) { return std::find(off.begin(), off.end(), fluid.nodeId) == off.end(); };
    auto needs = std::any_of(scope.fluids2D.begin(), scope.fluids2D.end(), runs) ||
        std::any_of(scope.fluids3D.begin(), scope.fluids3D.end(), runs) ? kLbNeedsFluids : 0u;
    for (const auto& program : scope.programs)
    {
        if (!program.drawn()) continue;
        needs |= kLbNeedsGpuParticles;
        for (const auto& resource : program.resources)
            if (resource.kind == gpu_payload::ResourceKind::SceneDepth) needs |= kLbNeedsSceneDepth;
        for (const auto& renderer : program.renderers)
        {
            if (renderer.leftOut) continue;
            needs |= needsOf(renderer.target);
            if (renderer.kind == gpu_payload::RendererKind::Decal) needs |= kLbNeedsDecals;
            if (renderer.soft.distance > 0) needs |= kLbNeedsDepthFade;
        }
        for (const auto& draw : program.topologyDraws)
            if (!draw.publishOnly) needs |= needsOf(draw.target);
    }
    return needs;
}

auto drawsSystem(const draw::RenderDescription& description, const std::array<std::uint8_t, 16>& system) -> bool
{
    return std::any_of(description.draws.begin(), description.draws.end(), [&](const draw::Draw& draw) {
        return (draw.ribbon ? draw.ribbon->source : draw.systemNodeId) == system;
    });
}

// A CPU particle that collides with what the camera sees. Only the loaded programs tell it. Programs that do not load without the game's
// Node Packs say nothing here. One that is off at the Feature Level does not count: with Stop it is in off, with Hide everything that
// draws it is missing in atLevel. One that nothing ever draws does count.
auto needsOf(const std::vector<std::uint8_t>& cpuPrograms, const std::vector<std::array<std::uint8_t, 16>>& off,
    const draw::RenderDescription& all, const draw::RenderDescription& atLevel) -> std::uint32_t
{
    auto world = std::unique_ptr<CpuParticleWorld>{};
    if (cpuPrograms.empty() || CpuParticleWorld::create(cpuPrograms.data(), cpuPrograms.size(), nullptr, 0, world, false) != Result::Ok) return 0;
    for (auto index = std::size_t{}; index < world->systemCount(); ++index)
    {
        auto id = std::array<std::uint8_t, 16>{};
        if (!world->systemUsesSceneDepth(index) || world->systemIdAt(index, id.data()) != Result::Ok) continue;
        if (std::find(off.begin(), off.end(), id) == off.end() && (drawsSystem(atLevel, id) || !drawsSystem(all, id))) return kLbNeedsSceneDepth;
    }
    return 0;
}

// #526: an Output Property that belongs to a module, not only one about how strong or how far.
auto asksForScreen(const SpawnablePackage& package) -> bool
{
    return std::any_of(package.gameIoPorts.begin(), package.gameIoPorts.end(), [](const auto& port) {
        const auto index = post_process::propertyIndex(port.name.c_str());
        return index >= 0 && static_cast<std::size_t>(index) < post_process::kLbModuleProperties;
    });
}
} // namespace liberafx::package_needs_detail

namespace liberafx
{
auto readPackageNeeds(const std::uint8_t* bytes, std::size_t count, std::string_view renderer, std::uint32_t& out) -> Result
{
    using namespace package_needs_detail;
    out = 0;
    auto package = SpawnablePackage{};
    if (const auto result = loadSpawnablePackage(bytes, count, package); result != Result::Ok) return result;
    const auto level = featureLevelOf(package, renderer);
    const auto off = systemsOffAt(package, "gpu", level), cpuOff = systemsOffAt(package, "cpu", level);
    auto needs = std::uint32_t{};
    const auto add = [&](const std::vector<std::uint8_t>& containers, const std::vector<std::uint8_t>& programs,
        const std::vector<std::uint8_t>& render, const std::vector<std::uint8_t>& cpuPrograms) {
        auto scope = gpu_payload::ScopePayload{};
        const auto json = gpu_payload::ScopeJson{containers.data(), containers.size(), programs.data(), programs.size(), render.data(), render.size(), level};
        if (const auto result = gpu_payload::readGpuPayload(json, scope, nullptr); result != Result::Ok) return result;
        needs |= needsOf(scope, off);
        auto all = draw::RenderDescription{}, atLevel = draw::RenderDescription{};
        if (!render.empty())
        {
            auto result = draw::describeRender(render.data(), render.size(), all, false, nullptr, 0);
            if (result == Result::Ok) result = draw::describeRender(render.data(), render.size(), atLevel, false, nullptr, level);
            if (result != Result::Ok) return result;
            needs |= needsOf(atLevel);
        }
        needs |= needsOf(cpuPrograms, cpuOff, all, atLevel);
        return Result::Ok;
    };
    if (const auto result = add(package.rootGpuContainersJson, package.rootGpuProgramsJson, package.rootRenderConfiguration, package.cpuPrograms);
        result != Result::Ok) return result;
    for (const auto& entry : package.templates)
        if (const auto result = add(entry.gpuContainersJson, entry.gpuProgramsJson, entry.renderConfiguration, entry.cpuPrograms);
            result != Result::Ok) return result;
    if (asksForScreen(package)) needs |= kLbNeedsPostProcess;
    out = needs;
    return Result::Ok;
}
} // namespace liberafx
