#pragma once

#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include <array>
#include <cstdint>
#include <vector>

// The Point Set nodes (docs/design/point-sets-attributes.md): one implementation for the stages of CPU particles and, as built-in
// nodes, for the programs the host evaluates (#534: the Effect Graph, Spawnable Groups and Emissions).
namespace liberafx::cpu_particle_detail
{
struct PointSetLibrary;

// The operation of a Point Set node, the last byte of its type id (typeId).
inline constexpr std::uint8_t kLbPointSetSample = 0x90, kLbPointSetRead2 = 0x92, kLbPointSetRead3 = 0x93,
                              kLbPointSetRead4 = 0x94, kLbPointSetReadColor = 0x95, kLbPointSetCount = 0x96,
                              kLbCurveLocation = 0x99, kLbPointSetRead1 = 0x9a, kLbCurveNumberLocation = 0x9b;

// What "Curve uniform" spreads along a curve: the particles born in a step, and the place of one of them. A host graph has none.
struct SpawnedPlace final
{
    double index = 0, count = 0;
};

// {set, domain, index, stream} -> Location. seed: what a pick without an index follows.
auto pointSetSample(const PointSetLibrary* library, std::uint32_t seed, double stream, CustomNodeInvocation& call) noexcept -> Result;
// {set, domain} -> count.
auto pointSetCount(const PointSetLibrary* library, CustomNodeInvocation& call) noexcept -> Result;
// {set, value, mode, duration[, curve]} -> Location.
auto curveLocation(const PointSetLibrary* library, bool numbered, const SpawnedPlace* spawned, CustomNodeInvocation& call) noexcept -> Result;
// {location, attribute} -> `width` lanes.
auto pointSetRead(const PointSetLibrary* library, std::uint32_t width, CustomNodeInvocation& call) noexcept -> Result;

// #513 set `index` of a Point Set table at time 0, in the layout of point_set::freeze; a curve as the lines of its arc-length steps.
// May throw std::bad_alloc.
auto readPointSetTable(const std::vector<std::uint8_t>& table, std::uint32_t index, std::vector<float>& points,
                       std::vector<std::uint32_t>& indices, std::uint8_t& primitive) -> Result;

inline constexpr std::size_t kLbHostPointSetNodeCount = 9;
// The same type ids as in a particle stage, read from CustomNodeInvocation::pointSets.
auto hostPointSetNodeDescriptors() noexcept -> const std::array<CustomNodeDescriptor, kLbHostPointSetNodeCount>&;
auto isHostPointSetNode(const CustomNodeDescriptor* descriptor) noexcept -> bool;
}
