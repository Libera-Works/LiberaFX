// #128 limits and costs (docs/design/limits-and-costs.md): what the GPU side of one effect holds. Capacity and the
// particle buffers come from the emitters' authored capacity (the live count is not read back: the kernel's binding
// budget has no room for a counter buffer), fluid bytes and drops from the fluid renderers.
#include "LiberaFxGodotGpuImpl.h"

namespace liberafx::godot_adapter {

void PackageGpuRenderer::costs(std::uint64_t& capacity, std::uint64_t& bytes, std::uint64_t& fluidDrops,
    std::uint64_t& spawnDrops) const noexcept
{
    for (const auto& emitter : impl_->emitters)
    {
        capacity += emitter.capacity;
        bytes += static_cast<std::uint64_t>(emitter.capacity) *
            (static_cast<std::uint64_t>(kLbParticleStride) + static_cast<std::uint64_t>(emitter.customFloatStride) * 4u);
    }
    spawnDrops += impl_->eventSpawnDrops->load();
    if (impl_->fluids) impl_->fluids->costs(bytes, fluidDrops);
    if (impl_->volumes) impl_->volumes->costs(bytes, fluidDrops);
}

void PackageGpuRenderer::measureDrawBoxes(const std::shared_ptr<gpu_detail::GpuDrawBoxLog>& log)
{
    if (!log) impl_->drawBoxes.reset();
    else if (!impl_->drawBoxes) impl_->drawBoxes = std::make_unique<GpuDrawBoxes>();
    if (log) impl_->drawBoxes->log = log;
}

namespace gpu_detail {

auto drawBoxes(GpuDrawBoxLog& log) -> godot::Array
{
    auto out = godot::Array{};
    const auto corner = [](const std::array<double, 3>& place) {
        auto values = godot::PackedFloat64Array{};
        for (const auto value : place) values.push_back(value);
        return values;
    };
    std::lock_guard<std::mutex> guard(log.lock);
    for (const auto& [key, seen] : log.seen)
    {
        const auto& [node, renderer, camera] = key;
        auto item = godot::Dictionary{};
        item["node"] = String::utf8(sprites::idText(node).c_str());
        item["renderer"] = String::utf8(renderer.c_str());
        item["camera"] = camera;
        item["min"] = corner(seen.box.min);
        item["max"] = corner(seen.box.max);
        item["near_min"] = corner(seen.nearCamera.min);
        item["near_max"] = corner(seen.nearCamera.max);
        out.append(item);
    }
    return out;
}

} // namespace gpu_detail
} // namespace liberafx::godot_adapter
