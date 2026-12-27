#pragma once
// #593: which Point Set of a host the engine or the effect world supplies. The name is a shared name (LbSharedName.h).
#include "liberafx/engine/Math/LbNameId.h"

namespace liberafx
{
struct PointSetKey final
{
    NameId name;            // a mesh's identity, a slot, or a read of Shared Points; "no name" is no set
    std::uint64_t kind = 0; // 0: a mesh; else the functions below and bone_points::setKey

    friend constexpr auto operator==(const PointSetKey& a, const PointSetKey& b) noexcept -> bool { return a.name == b.name && a.kind == b.kind; }
    friend constexpr auto operator!=(const PointSetKey& a, const PointSetKey& b) noexcept -> bool { return !(a == b); }
};
constexpr auto pointSetCurveKey(NameId slot, std::uint32_t index) noexcept -> PointSetKey { return {slot, 1ull << 60 | index}; }
constexpr auto pointSetPointsKey(NameId slot) noexcept -> PointSetKey { return {slot, 2ull << 60}; }
// #201 Shared Points (table kind 12): one key per distinct read (its names and attribute columns).
constexpr auto pointSetSharedKey(NameId read) noexcept -> PointSetKey { return {read, 3ull << 60}; }
// #165: values says what the reader of a bone slot wants filled.
constexpr auto pointSetBonesKey(NameId slot, std::uint64_t values) noexcept -> PointSetKey { return {slot, 4ull << 60 | values}; }
} // namespace liberafx
