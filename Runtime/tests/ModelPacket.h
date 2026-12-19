#pragma once
#include "liberafx/LbGeometryPlan.h"
#include <cstring>
#include <vector>

// The packet (LFGP) of a shape and its modifiers, as the converter writes one, and the block older converters wrote.
namespace liberafx::model_packet {

inline auto simpleShape(std::uint32_t kind) -> LiberaProceduralModelDescriptor
{
    auto d = LiberaProceduralModelDescriptor{};
    d.version = 1; d.shape = kind; d.segmentsU = 8; d.segmentsV = 4;
    d.size[0] = d.size[1] = d.size[2] = 1;
    d.innerRadius = .5f; d.sweepDegrees = 360; d.turns = 1; d.tubeRadius = .08f;
    d.flags = LIBERA_PROCEDURAL_CAPPED | LIBERA_PROCEDURAL_TANGENTS;
    return d;
}

inline auto write(const LiberaProceduralModelDescriptor& shape, const std::vector<LiberaProceduralModelModifier>& modifiers = {})
    -> std::vector<std::uint8_t>
{
    auto out = std::vector<std::uint8_t>{};
    const auto append = [&](const void* data, std::size_t size)
    {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        out.insert(out.end(), bytes, bytes + size);
    };
    const auto word = [&](std::uint32_t value) { append(&value, sizeof(value)); };
    word(geometry_plan::kLbGeometryPacketMagic);
    word(geometry_plan::kLbGeometryPacketVersion);
    word(static_cast<std::uint32_t>(modifiers.size() + 1));
    word(0);
    word(static_cast<std::uint32_t>(geometry_plan::Operation::Shape));
    word(0);
    word(~0u); // no group
    word(0);
    append(&shape, sizeof(shape));
    for (auto i = 0u; i < modifiers.size(); ++i)
    {
        word(static_cast<std::uint32_t>(geometry_plan::Operation::Modifier));
        word(1);
        word(i);
        word(~0u);
        word(0);
        append(&modifiers[i], sizeof(modifiers[i]));
    }
    const auto size = static_cast<std::uint32_t>(out.size());
    std::memcpy(out.data() + 12, &size, sizeof(size));
    return out;
}

// A box without modifiers from before #192.
inline auto old() -> std::vector<std::uint8_t>
{
    auto out = std::vector<std::uint8_t>(116);
    const std::uint32_t header[] = {0x31584650u, 1, 0, 256, 0, 1, 0, 0};
    const auto shape = simpleShape(LIBERA_SHAPE_BOX);
    std::memcpy(out.data(), header, sizeof(header));
    std::memcpy(out.data() + 32, &shape, sizeof(shape));
    return out;
}

}
