#pragma once

#include "liberafx/LbVfxRuntime.h"
#include "liberafx/LbRuntimeResult.h"
#include "liberafx/LbFormatVersions.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// LFBK: the one container for baked data (docs/design/bake.md). Little endian, version 1.
namespace liberafx::bake {

enum class Kind : std::uint32_t { FieldSequence = 1, FlowMap = 2, PointSet = 3, Sdf = 4 };
enum class ValueFormat : std::uint32_t { Float32 = 0, Float16 = 1 };

inline constexpr std::uint32_t kVersion = formatVersions::bakedData;
inline constexpr std::size_t kHeaderBytes = 144;
inline constexpr std::uint32_t kMaxAxis = 256;
inline constexpr std::uint64_t kMaxCells = 1ull << 24;
inline constexpr std::uint32_t kMaxFrames = 4096;
inline constexpr std::uint64_t kMaxPayload = 256ull << 20;

struct Header final {
    Kind kind = Kind::FieldSequence;
    std::uint32_t channels = 3;
    ValueFormat format = ValueFormat::Float32;
    std::array<std::uint32_t, 3> dims{1, 1, 1};
    std::uint32_t frames = 1;
    float frameRate = 0;
    bool loop = false;
    std::array<std::uint8_t, 4> semantics{};
    std::array<double, 3> boxMin{};
    std::array<double, 3> boxSize{};
    double maxDistance = 0;
    std::array<std::uint8_t, 32> sourceHash{};

    std::uint64_t cellsPerFrame() const noexcept { return std::uint64_t{dims[0]} * dims[1] * dims[2]; }
    std::uint64_t valuesPerFrame() const noexcept { return cellsPerFrame() * channels; }
};

// A parsed LFBK: the header and every frame's values as float (f16 payloads are widened).
struct Data final {
    Header header;
    std::vector<float> values; // frames × cells × channels
    const float* frame(std::uint32_t index) const noexcept
    {
        return values.data() + static_cast<std::size_t>(index) * header.valuesPerFrame();
    }
};

// Validates and reads an LFBK; anything outside the limits or malformed is InvalidBinary.
LIBERA_RUNTIME_CORE_API auto read(const std::uint8_t* bytes, std::size_t count, Data& out) -> Result;
// Writes header + float values as an LFBK (f32 payload). values must hold frames × cells × channels.
LIBERA_RUNTIME_CORE_API auto write(const Header& header, const float* values, std::size_t count,
    std::vector<std::uint8_t>& out) -> Result;
// The frame pair and blend weight for effect time t (loop wraps, otherwise holds the last frame).
LIBERA_RUNTIME_CORE_API void frameAt(const Header& header, double time, std::uint32_t& first, std::uint32_t& second,
    double& blend) noexcept;

} // namespace liberafx::bake
