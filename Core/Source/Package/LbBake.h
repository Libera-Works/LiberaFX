#pragma once

#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// LFBK: the one container for baked data (docs/design/bake.md). Little endian, version 1.
namespace liberafx::bake {

enum class Kind : std::uint32_t { FieldSequence = 1, FlowMap = 2, PointSet = 3, Sdf = 4, VertexAnimation = 5 };
enum class ValueFormat : std::uint32_t { Float32 = 0, Float16 = 1, Unorm16 = 2 };

inline constexpr std::uint32_t kLbVersion = formatVersions::kLbBakedData;
inline constexpr std::size_t kLbHeaderBytes = 144;
inline constexpr std::uint32_t kLbMaxAxis = 256;
inline constexpr std::uint64_t kLbMaxCells = 1ull << 24;
inline constexpr std::uint32_t kLbMaxFrames = 4096;
inline constexpr std::uint64_t kLbMaxPayload = 256ull << 20;
// Point Set (bake.md §2.1): 12 floats a point (position 3, normal 3, colour 4, uv0 2), the primitives, the named columns.
inline constexpr std::uint32_t kLbPointChannels = 12;
inline constexpr std::uint32_t kLbMaxPointColumns = 16, kLbMaxPointColumnName = 64;
enum class Primitive : std::uint8_t { Points = 0, Lines = 1, Triangles = 2 };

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

// Point Set only (#116): values that belong to the points under a name, `width` (1..4) floats a point.
struct PointColumn final {
    std::string name;
    std::uint32_t width = 1;
    std::vector<float> values;
};

// A parsed LFBK: the header and every frame's values as float (f16 payloads are widened).
struct Data final {
    Header header;
    std::vector<float> values; // frames × cells × channels
    // Point Set only: the primitive kind and its indices (two a line, three a triangle).
    Primitive primitive = Primitive::Points;
    std::vector<std::uint32_t> indices;
    std::vector<PointColumn> columns;
    const float* frame(std::uint32_t index) const noexcept
    {
        return values.data() + static_cast<std::size_t>(index) * header.valuesPerFrame();
    }
};

// The header alone, checked, and the size of the payload after it. A kind with contents of its own (VertexAnimation,
// liberafx/engine/Procedural/LbVertexAnimation.h) reads and writes the rest itself.
LIBERA_RUNTIME_CORE_API auto readHeader(const std::uint8_t* bytes, std::size_t count, Header& out, std::uint64_t& payload) -> Result;
LIBERA_RUNTIME_CORE_API auto writeHeader(const Header& header, std::uint64_t payload, std::vector<std::uint8_t>& out) -> Result;
// Validates and reads an LFBK of floats (every kind but VertexAnimation); anything outside the limits or malformed is InvalidBinary.
LIBERA_RUNTIME_CORE_API auto read(const std::uint8_t* bytes, std::size_t count, Data& out) -> Result;
// Writes header + float values as an LFBK (f32 payload). values must hold frames × cells × channels.
LIBERA_RUNTIME_CORE_API auto write(const Header& header, const float* values, std::size_t count,
    std::vector<std::uint8_t>& out) -> Result;
// Writes a Point Set LFBK: header (kind PointSet, dims = point count, 1, 1; channels kLbPointChannels) + 12 floats a
// point + the primitives + the named columns.
LIBERA_RUNTIME_CORE_API auto writePoints(const Header& header, const float* values, std::size_t count, Primitive primitive,
    const std::uint32_t* indices, std::size_t indexCount, std::vector<std::uint8_t>& out,
    const std::vector<PointColumn>& columns = {}) -> Result;
// The frame pair and blend weight for effect time t (loop wraps, otherwise holds the last frame).
LIBERA_RUNTIME_CORE_API void frameAt(const Header& header, double time, std::uint32_t& first, std::uint32_t& second,
    double& blend) noexcept;

} // namespace liberafx::bake
