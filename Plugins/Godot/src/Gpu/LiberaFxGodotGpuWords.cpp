// Packed words of GPU buffers and push constants, and the adapter's error helper. The package GPU JSON is read by Core
// (liberafx/engine/Gpu/LbGpuPayload.h, LiberaFxGodotGpuPayload.cpp).
#include "LiberaFxGodotGpuInternal.h"

#include <cstring>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;

auto fail(String& error, const String& detail, Result result) -> Result
{
    error = detail;
    return result;
}

auto word(const std::uint8_t* bytes) -> std::uint32_t
{
    return std::uint32_t(bytes[0]) | (std::uint32_t(bytes[1]) << 8) |
        (std::uint32_t(bytes[2]) << 16) | (std::uint32_t(bytes[3]) << 24);
}

auto floatWord(const std::uint8_t* bytes) -> float
{
    const auto bits = word(bytes);
    auto value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void putWord(std::uint8_t* bytes, std::uint32_t value)
{
    for (auto i = 0u; i < 4u; ++i)
    {
        bytes[i] = static_cast<std::uint8_t>(value >> (i * 8));
    }
}

void putFloat(std::uint8_t* bytes, float value)
{
    auto bits = std::uint32_t{};
    std::memcpy(&bits, &value, sizeof(value));
    putWord(bytes, bits);
}

auto isFloat(std::uint32_t type) -> bool
{
    return type == 0 || (type >= 4 && type <= 6);
}

auto lanes(std::uint32_t type) -> std::uint32_t
{
    return type >= 4 ? type - 2 : 1;
}

} // namespace liberafx::godot_adapter::gpu_detail
