#pragma once
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "../TestCheck.h"
#include <cstring>
#include <vector>

// A shape and its modifiers: as steps, as an instance and as the packet (LFGP) the converter writes; and the block older
// converters wrote.
namespace liberafx::model_packet {

using Steps = std::vector<geometry_plan::Step>;

inline auto steps(const LiberaProceduralModelDescriptor& shape, const std::vector<LiberaProceduralModelModifier>& modifiers = {}) -> Steps
{
    auto out = Steps(modifiers.size() + 1);
    out[0].shape = shape;
    for (auto i = 0u; i < modifiers.size(); ++i)
    {
        auto& step = out[i + 1];
        step.operation = geometry_plan::Operation::Modifier;
        step.inputCount = 1;
        step.inputs[0] = i;
        step.modifier = modifiers[i];
    }
    return out;
}

inline auto build(const Steps& steps) -> geometry_plan::Instance
{
    auto plan = geometry_plan::Plan{};
    auto out = geometry_plan::Instance{};
    LIBERAFX_CHECK(geometry_plan::Plan::create(steps.data(), static_cast<std::uint32_t>(steps.size()), {}, plan) == Result::Ok);
    LIBERAFX_CHECK(geometry_plan::Instance::create(plan, out) == Result::Ok);
    return out;
}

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

// A shape copied to the points of Point Set slot 0, 1, ... in turn, each step onto the result of the last one.
inline auto writeCopies(const LiberaProceduralModelDescriptor& shape, std::uint32_t sets, std::uint32_t count = 0)
    -> std::vector<std::uint8_t>
{
    auto out = write(shape);
    const auto word = [&](std::uint32_t value)
    {
        const auto at = out.size();
        out.resize(at + sizeof(value));
        std::memcpy(out.data() + at, &value, sizeof(value));
    };
    for (auto slot = 0u; slot < sets; ++slot)
    {
        for (const auto value : {static_cast<std::uint32_t>(geometry_plan::Operation::CopyToPoints), 1u, slot, ~0u, 0u,
            static_cast<std::uint32_t>(geometry_plan::PointSource::Given), slot, count, 0u, 0u, 0u, 0u, 0x3f800000u, 0x3f800000u})
        {
            word(value);
        }
        for (auto turn = 0; turn < 6; ++turn)
        {
            word(0);
        }
        word(~0u); // no column for the number of a copy (#539)
        word(~0u); // and none for its place
    }
    const std::uint32_t sizes[]{sets + 1, static_cast<std::uint32_t>(out.size())};
    std::memcpy(out.data() + 8, sizes, sizeof(sizes));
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
