// Per-frame Effect Graph inputs of a GPU Particle, read on the main thread before the simulation is recorded:
// burst triggers, the Emitter Matrix and the Owner Discontinuity rows (#128, the EffectValues buffer).
#include "LiberaFxGodotGpuDetail.h"

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

namespace {

auto readValue(const Emitter& emitter, SpawnableHost& host, const NodeId& node, std::array<double, 4>& values,
    std::uint8_t& width) -> Result
{
    return emitter.instanceId == 0 ? host.rootValue(node.data(), values.data(), width)
        : host.childValue(emitter.containerId.data(), emitter.instanceId, node.data(), values.data(), width);
}

} // namespace

auto readFrameInputs(Emitter& emitter, SpawnableHost& host, String& error) -> Result
{
    if (emitter.hasBurstTrigger && emitter.emissionOpen) {
        auto countVals = std::array<double, 4>{};
        auto valVals = std::array<double, 4>{};
        auto countW = std::uint8_t{}, valW = std::uint8_t{};
        const auto r1 = readValue(emitter, host, emitter.burstCountNode, countVals, countW);
        const auto r2 = readValue(emitter, host, emitter.burstValueNode, valVals, valW);
        if (r1 == Result::Ok && r2 == Result::Ok && countW >= 1 && valW >= 1) {
            const auto total = std::floor(countVals[0]);
            const auto triggers = std::max(0.0, total - emitter.lastBurstCounter);
            emitter.lastBurstCounter = total;
            const auto perTrigger = std::isfinite(valVals[0]) && valVals[0] > 0.0 ? std::floor(valVals[0]) : 0.0;
            const auto add = static_cast<std::uint32_t>(std::min(double(emitter.capacity), triggers * perTrigger));
            if (add > 0) {
                const auto room = emitter.capacity > emitter.pendingBurst ? emitter.capacity - emitter.pendingBurst : 0u;
                emitter.pendingBurst += std::min(room, add);
            }
        }
    }
    if (emitter.hasEmitterMatrix) {
        for (auto row = 0u; row < 4; ++row) {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            const auto result = readValue(emitter, host, emitter.emitterRows[row], values, width);
            if (result != Result::Ok || width != 4) return fail(error, "Could not read Emitter Matrix", Result::InvalidValueType);
            for (auto column = 0u; column < 4; ++column) {
                if (!std::isfinite(values[column]) || std::abs(values[column]) > std::numeric_limits<float>::max())
                    return fail(error, "Emitter Matrix is not finite", Result::NonFinite);
                if (row == 3 && std::abs(values[column] - (column == 3 ? 1.0 : 0.0)) > 1e-5)
                    return fail(error, "Emitter Matrix must be affine", Result::InvalidArgument);
                emitter.emitterTransform[row * 4 + column] = static_cast<float>(values[column]);
            }
        }
    }
    // #128 Owner Discontinuity: six FloatX4 rows, uploaded as they are (row 0 lane 3 and row 1 lane 3 unused).
    if (emitter.hasDiscontinuity) {
        for (auto row = 0u; row < 6u; ++row) {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            const auto result = readValue(emitter, host, emitter.discontinuityRows[row], values, width);
            if (result != Result::Ok || width != 4)
                return fail(error, "Could not read GPU Owner Discontinuity", Result::InvalidValueType);
            for (auto lane = 0u; lane < 4u; ++lane) {
                if (!std::isfinite(values[lane]) || std::abs(values[lane]) > std::numeric_limits<float>::max())
                    return fail(error, "GPU Owner Discontinuity is not finite", Result::NonFinite);
                emitter.effectValueRows[row * 4 + lane] = static_cast<float>(values[lane]);
            }
        }
    }
    return Result::Ok;
}

namespace {

auto effectValueBytes(const Emitter& emitter, PackedByteArray& bytes) -> bool
{
    if (bytes.resize(effectValueBufferBytes) != OK) return false;
    for (auto lane = 0u; lane < emitter.effectValueRows.size(); ++lane)
        putFloat(bytes.ptrw() + lane * 4u, emitter.effectValueRows[lane]);
    return true;
}

} // namespace

auto createEffectValues(RenderingDevice& device, Emitter& emitter) -> bool
{
    auto bytes = PackedByteArray{};
    if (!effectValueBytes(emitter, bytes)) return false;
    emitter.particleResources().effectValueBuffer = device.storage_buffer_create(effectValueBufferBytes, bytes);
    return emitter.particleResources().effectValueBuffer.is_valid();
}

auto uploadEffectValues(RenderingDevice& device, const Emitter& emitter) -> bool
{
    const auto& buffer = emitter.particleResources().effectValueBuffer;
    auto bytes = PackedByteArray{};
    if (!emitter.hasDiscontinuity) return true; // the defaults written at creation stay
    return buffer.is_valid() && effectValueBytes(emitter, bytes) &&
        device.buffer_update(buffer, 0, effectValueBufferBytes, bytes) == OK;
}

} // namespace liberafx::godot_adapter::gpu_detail
