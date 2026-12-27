#include "LiberaFxGodotFluid3DEvents.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include <godot_cpp/variant/packed_byte_array.hpp>

namespace liberafx::godot_adapter::fluid3d {
using namespace godot;

auto createSurfaceEvents(RenderingDevice& device, const liberafx::gpu::Fluid3DSettings& settings,
    const std::vector<SurfaceEventsConfig>& configs, SurfaceEventsList& out, String& error) -> bool
{
    out.clear();
    if (configs.empty()) return true;
    const auto bytes = liberafx::gpu::fluid3DEventPoints(settings) * liberafx::gpu::kLbGpuParticleStrideBytes;
    auto zero = PackedByteArray{};
    if (zero.resize(bytes) != OK)
    {
        error = "Could not allocate the spray of a Fluid 3D";
        return false;
    }
    zero.fill(0);
    for (const auto& config : configs)
    {
        auto item = std::make_shared<SurfaceEvents>();
        out.push_back(item);
        item->config = config;
        item->records = device.storage_buffer_create(bytes, zero);
        if (!item->records.is_valid())
        {
            releaseSurfaceEvents(device, out);
            error = "Could not allocate the spray of a Fluid 3D";
            return false;
        }
        item->source.config = config.publish;
        item->source.records = item->records;
    }
    return true;
}

void releaseSurfaceEvents(RenderingDevice& device, SurfaceEventsList& items)
{
    for (auto& item : items)
    {
        gpu_detail::releaseFluidPointSet(device, item->source);
        if (item->records.is_valid()) device.free_rid(item->records);
        item->records = RID{};
    }
    items.clear();
}

} // namespace liberafx::godot_adapter::fluid3d
