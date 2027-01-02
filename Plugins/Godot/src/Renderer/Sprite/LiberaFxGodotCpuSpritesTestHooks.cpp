// Verification only: the same particles through the CPU path and the GPU path. Compiled with LIBERAFX_GODOT_TEST_HOOKS alone.
#include "LiberaFxGodotRender.h"
#include "LiberaFxGodotGpuCpuSprites.h"
#include "LiberaFxGodotCpuSpriteBatches.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace liberafx::godot_adapter {

auto PackageRenderRenderer::testCpuSpriteParity(SpawnableHost& host, godot::Dictionary& out, bool model) -> Result
{
    auto index = std::size_t{};
    while (index < rootCpuRenderables_.size() && !(rootCpuRenderables_[index].gpuSprites &&
            draws_->rootCpuParticles[index].model == model && cpuSpriteOnGpu(draws_->rootCpuParticles[index], rootCpuRenderables_[index])))
        ++index;
    out["eligible"] = index < rootCpuRenderables_.size();
    if (index == rootCpuRenderables_.size() || !root_) return Result::NotReady;
    auto& renderable = rootCpuRenderables_[index];
    const auto previous = gpu_detail::cpuSpritesOnGpu();
    // The same particles twice: the CPU path, then the GPU path.
    gpu_detail::setCpuSpritesOnGpu(false);
    auto result = updateCpuParticles(host, {}, draws_->rootCpuParticles, rootCpuRenderables_, *root_);
    const auto cpuPlaced = renderable.placed;
    // A model's mirrored members are in the mirrored MultiMesh's array, after the plain ones here.
    const auto plain = renderable.activeCount;
    const auto mirrored = model ? renderable.mirrorCount : 0u;
    const auto total = plain + mirrored;
    auto cpu = std::vector<float>(renderable.buffer.ptr(), renderable.buffer.ptr() + std::size_t{plain} * 16);
    if (mirrored)
        cpu.insert(cpu.end(), renderable.mirrorBuffer.ptr(), renderable.mirrorBuffer.ptr() + std::size_t{mirrored} * 16);
    auto cpuChannels = renderable.channels;
    gpu_detail::setCpuSpritesOnGpu(true);
    auto reach = 0.0, reachReference = 0.0;
    // #310: with the downloads of the frames before finished, the GPU draw below measures its own instances.
    if (renderable.gpuSprites) renderable.gpuSprites->readReach({}, reach, reachReference);
    if (result == Result::Ok) result = updateCpuParticles(host, {}, draws_->rootCpuParticles, rootCpuRenderables_, *root_);
    gpu_detail::setCpuSpritesOnGpu(previous);
    if (result != Result::Ok) return result;
    const auto parts = renderable.gpuSprites ? renderable.gpuSprites->parts() : 1u;
    out["cpu_instances"] = static_cast<std::int64_t>(total);
    out["gpu_instances"] = static_cast<std::int64_t>(renderable.activeCount);
    auto gpu = std::vector<float>{}, gpuChannels = std::vector<float>{};
    if (!renderable.gpuSprites || renderable.activeCount != total || total == 0) return Result::NotReady;
    if (!renderable.gpuSprites->readInstances(renderable.multiMesh.get(), total / parts, gpu, gpuChannels))
    {
        out["read"] = false;
        return Result::NotReady;
    }
    auto reachInstances = gpu;
    if (model)
    {
        // Both paths' members as placements relative to the anchor (the instance's basis and kMirror applied), ordered
        // by position: which MultiMesh holds a member can differ (the CPU splits by its draw-space determinant, the GPU
        // by the placed one), the placement cannot. The GPU writes every member at its slot in both MultiMeshes.
        auto gpuMirror = std::vector<float>{}, unused = std::vector<float>{};
        if (!renderable.mirrorMultiMesh.isValid() ||
            !renderable.gpuSprites->readInstances(renderable.mirrorMultiMesh.get(), total, gpuMirror, unused))
        {
            out["read"] = false;
            return Result::NotReady;
        }
        const auto shown = [](const float* m) { return std::any_of(m, m + 12, [](float value) { return value != 0.0f; }); };
        // #310: the reach counts the mirrored members too, where they are drawn (kMirror: row 0 negated).
        auto gpuMirrored = std::int64_t{};
        for (auto member = std::size_t{}; member < total; ++member)
            if (const auto* m = gpuMirror.data() + member * 16; shown(m))
            {
                auto* plainRows = reachInstances.data() + member * 16;
                std::copy(m, m + 16, plainRows);
                for (auto lane = 0; lane < 4; ++lane) plainRows[lane] = -plainRows[lane];
                ++gpuMirrored;
            }
        out["gpu_mirrored"] = gpuMirrored;
        using Member = std::array<float, 16>;
        // basis * (mirror ? kMirror : I) * m, colour kept.
        const auto place = [](const float* m, const godot::Basis& basis, bool mirror) {
            auto rows = godot::Basis(m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]);
            auto origin = godot::Vector3(m[3], m[7], m[11]);
            if (mirror)
            {
                rows = kMirror.basis * rows;
                origin = kMirror.basis.xform(origin);
            }
            rows = basis * rows;
            origin = basis.xform(origin);
            auto out = Member{};
            for (auto row = 0; row < 3; ++row)
            {
                for (auto column = 0; column < 3; ++column) out[row * 4 + column] = static_cast<float>(rows.rows[row][column]);
                out[row * 4 + 3] = static_cast<float>(origin[row]);
            }
            for (auto lane = 12; lane < 16; ++lane) out[lane] = m[lane];
            return out;
        };
        auto cpuMembers = std::vector<Member>{}, gpuMembers = std::vector<Member>{};
        for (auto member = 0u; member < total; ++member)
            cpuMembers.push_back(place(cpu.data() + std::size_t{member} * 16, cpuPlaced.basis, member >= plain));
        for (auto member = 0u; member < total; ++member)
        {
            if (shown(gpu.data() + std::size_t{member} * 16)) gpuMembers.push_back(place(gpu.data() + std::size_t{member} * 16, {}, false));
            if (shown(gpuMirror.data() + std::size_t{member} * 16))
                gpuMembers.push_back(place(gpuMirror.data() + std::size_t{member} * 16, {}, true));
        }
        out["cpu_mirrored"] = static_cast<std::int64_t>(mirrored);
        if (gpuMembers.size() != cpuMembers.size()) return Result::NotReady;
        const auto byOrigin = [](const Member& a, const Member& b) {
            return std::tie(a[3], a[7], a[11]) < std::tie(b[3], b[7], b[11]);
        };
        std::sort(cpuMembers.begin(), cpuMembers.end(), byOrigin);
        std::sort(gpuMembers.begin(), gpuMembers.end(), byOrigin);
        cpu.clear();
        gpu.clear();
        for (const auto& member : cpuMembers) cpu.insert(cpu.end(), member.begin(), member.end());
        for (const auto& member : gpuMembers) gpu.insert(gpu.end(), member.begin(), member.end());
    }
    out["reach_measured"] = renderable.gpuSprites->readReach(reachInstances, reach, reachReference);
    out["reach"] = reach;
    out["reach_reference"] = reachReference;
    // The CPU quads in the GPU instance's space (both sit at the anchor; the CPU instance adds the draw basis).
    // (A model's members are already placements relative to the anchor, above.)
    const auto basis = model ? godot::Basis{} : cpuPlaced.basis;
    auto worst = 0.0;
    auto failures = 0;
    auto first = godot::String{};
    const auto compare = [&](std::uint32_t instance, const char* what, double expected, double actual) {
        const auto difference = std::abs(expected - actual) / std::max(1.0, std::abs(expected));
        worst = std::max(worst, difference);
        if (difference <= 2e-4) return;
        if (failures++ == 0)
            first = godot::vformat("instance %d %s: CPU %f, GPU %f", static_cast<int>(instance), what, expected, actual);
    };
    for (auto instance = 0u; instance < total; ++instance)
    {
        const auto* c = cpu.data() + std::size_t{instance} * 16;
        const auto* g = gpu.data() + std::size_t{instance} * 16;
        const auto column = [&](const float* m, int axis) { return godot::Vector3(m[axis], m[4 + axis], m[8 + axis]); };
        const godot::Vector3 cpuAxes[] = {basis.xform(column(c, 0)), basis.xform(column(c, 1)), basis.xform(column(c, 2)),
            basis.xform(column(c, 3))};
        // #285 stage 2: a model's three axes and origin are its Transform3D as they are.
        for (auto axis = 0; axis < 4; ++axis)
            for (auto lane = 0; lane < 3 && (model || axis != 2); ++lane)
                compare(instance, axis == 3 ? "origin" : axis == 0 ? "x axis" : axis == 1 ? "y axis" : "z axis",
                    cpuAxes[axis][lane], column(g, axis)[lane]);
        for (auto lane = 12; lane < 16; ++lane) compare(instance, "color", c[lane], g[lane]);
        if (model) continue;
        // The normal by direction: its length follows the basis on one path and is unit on the other.
        const auto normalCpu = cpuAxes[2].normalized(), normalGpu = column(g, 2).normalized();
        if (cpuAxes[2].length() > 0 || column(g, 2).length() > 0) compare(instance, "normal", 1.0, normalCpu.dot(normalGpu));
        for (auto lane = 0; lane < 16; ++lane)
            compare(instance, "channel", cpuChannels[std::size_t{instance} * 16 + lane], gpuChannels[std::size_t{instance} * 16 + lane]);
    }
    out["instances"] = static_cast<std::int64_t>(total);
    out["worst"] = worst;
    out["failures"] = failures;
    out["first_failure"] = first;
    return Result::Ok;
}

} // namespace liberafx::godot_adapter
