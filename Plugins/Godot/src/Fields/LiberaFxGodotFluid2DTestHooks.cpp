// Verification only: reads and clears the fields of Fluid 2D. Compiled with LIBERAFX_GODOT_TEST_HOOKS alone.
#include "LiberaFxGodotFluid2DBridge.h"
#include "../Gpu/LiberaFxGodotTestReadback.h"

namespace liberafx::godot_adapter {
namespace detail {

auto FluidRenderBridge::testReadFields(const FluidResources& resources, std::uint64_t fieldBytes,
    std::array<PackedByteArray, kLbFieldCount>& output, String& detail) -> Result
{
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    auto fields = std::make_shared<std::array<PackedByteArray, kLbFieldCount>>();
    enqueue([this, resources, fieldBytes, result, message, fields]() {
        if (!device_) {
            *message = "Global Fluid2D RenderingDevice is unavailable for test readback";
            return;
        }
        finishRecordedWork(*device_);
        for (auto index = std::size_t{}; index < kLbFieldCount; ++index) {
            (*fields)[index] = device_->buffer_get_data(resources.fields[index]);
            if (static_cast<std::uint64_t>((*fields)[index].size()) != fieldBytes) {
                *message = "Global Fluid2D field readback returned an unexpected byte count";
                return;
            }
        }
        *result = Result::Ok;
    });
    if (auto* server = RenderingServer::get_singleton()) {
        server->force_sync();
    } else {
        return error(detail, "Godot RenderingServer is unavailable for Fluid2D test readback");
    }
    detail = *message;
    if (*result == Result::Ok) {
        output = std::move(*fields);
    }
    return *result;
}

auto FluidRenderBridge::testZeroVelocity(const FluidResources& resources, std::uint64_t fieldBytes,
    String& detail) -> Result
{
    auto zero = PackedByteArray{};
    if (zero.resize(static_cast<std::int64_t>(fieldBytes)) != OK) {
        return error(detail, "Could not allocate Fluid2D test velocity reset", Result::InsufficientWork);
    }
    zero.fill(0);
    auto result = std::make_shared<Result>(Result::NotReady);
    auto message = std::make_shared<String>();
    enqueue([this, resources, zero, result, message]() {
        if (!device_) {
            *message = "Global Fluid2D RenderingDevice is unavailable";
            return;
        }
        for (const auto field : {Fluid2DField::Velocity, Fluid2DField::VelocityScratch}) {
            if (device_->buffer_update(resources.fields[static_cast<std::size_t>(field)],
                    0, static_cast<std::uint32_t>(zero.size()), zero) != OK) {
                *message = "Could not clear Fluid2D test velocity";
                return;
            }
        }
        *result = Result::Ok;
    });
    if (auto* server = RenderingServer::get_singleton()) {
        server->force_sync();
    } else {
        return error(detail, "Godot RenderingServer is unavailable for Fluid2D test setup");
    }
    detail = *message;
    return *result;
}

} // namespace detail
} // namespace liberafx::godot_adapter
