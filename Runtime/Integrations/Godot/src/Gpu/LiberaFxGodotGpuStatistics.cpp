// #128 limits and costs (docs/design/limits-and-costs.md): what the GPU side of one effect holds. Capacity and the
// particle buffers come from the emitters' authored capacity (the live count is not read back: the kernel's binding
// budget has no room for a counter buffer), fluid bytes and drops from the fluid renderers.
#include "LiberaFxGodotGpuImpl.h"

namespace liberafx::godot_adapter {

void PackageGpuRenderer::costs(std::uint64_t& capacity, std::uint64_t& bytes, std::uint64_t& fluidDrops) const noexcept
{
    for (const auto& emitter : impl_->emitters)
    {
        capacity += emitter.capacity;
        bytes += static_cast<std::uint64_t>(emitter.capacity) *
            (static_cast<std::uint64_t>(kLbParticleStride) + static_cast<std::uint64_t>(emitter.customFloatStride) * 4u);
    }
    if (impl_->fluids) impl_->fluids->costs(bytes, fluidDrops);
    if (impl_->volumes) impl_->volumes->costs(bytes, fluidDrops);
}

} // namespace liberafx::godot_adapter
