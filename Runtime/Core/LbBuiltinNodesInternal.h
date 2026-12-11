#pragma once

#include "liberafx/LbVfxRuntime.h"
#include "QuaternionRandom/LbQuaternionRandomNodes.h"
#include <array>

namespace liberafx::builtin_node_detail
{
constexpr auto arithmeticNodeCount = 47;
constexpr auto scalarNodeCount = 11;
constexpr auto matrixNodeCount = 13;
constexpr auto orderedMatrixNodeCount = 4;
constexpr auto signalNodeCount = 2;
constexpr auto lifetimeNodeCount = 2;
constexpr auto hostTimeNodeCount = 5;
constexpr auto delayNodeCount = 1;
constexpr auto forceNodeCount = 2;
constexpr auto phaseNodeCount = 3;
constexpr auto qualityNodeCount = 3; // Scalability, Quality Tier, #101 Point Set Count
using ArithmeticNodeDescriptors = std::array<CustomNodeDescriptor, arithmeticNodeCount>;
using MatrixNodeDescriptors = std::array<CustomNodeDescriptor, matrixNodeCount>;
using OrderedMatrixNodeDescriptors = std::array<CustomNodeDescriptor, orderedMatrixNodeCount>;
using SignalNodeDescriptors = std::array<CustomNodeDescriptor, signalNodeCount>;
using LifetimeNodeDescriptors = std::array<CustomNodeDescriptor, lifetimeNodeCount>;
using HostTimeNodeDescriptors = std::array<CustomNodeDescriptor, hostTimeNodeCount>;
using ForceNodeDescriptors = std::array<CustomNodeDescriptor, forceNodeCount>;
using PhaseNodeDescriptors = std::array<CustomNodeDescriptor, phaseNodeCount>;
using QualityNodeDescriptors = std::array<CustomNodeDescriptor, qualityNodeCount>;
constexpr auto builtinNodeCount = arithmeticNodeCount + matrixNodeCount + orderedMatrixNodeCount + signalNodeCount +
                                  lifetimeNodeCount + hostTimeNodeCount + delayNodeCount + forceNodeCount +
                                  phaseNodeCount + qualityNodeCount + scalarNodeCount +
                                  quaternion_random_node_detail::quaternionRandomNodeCount;

auto arithmeticNodeDescriptors() noexcept -> const ArithmeticNodeDescriptors&;
auto matrixNodeDescriptors() noexcept -> const MatrixNodeDescriptors&;
auto orderedMatrixNodeDescriptors() noexcept -> const OrderedMatrixNodeDescriptors&;
auto signalNodeDescriptors() noexcept -> const SignalNodeDescriptors&;
auto lifetimeNodeDescriptors() noexcept -> const LifetimeNodeDescriptors&;
auto hostTimeNodeDescriptors() noexcept -> const HostTimeNodeDescriptors&;
auto forceNodeDescriptors() noexcept -> const ForceNodeDescriptors&;
auto phaseNodeDescriptors() noexcept -> const PhaseNodeDescriptors&;
/// #109 Scalability (value per quality tier) and Quality Tier (the tier index).
auto qualityNodeDescriptors() noexcept -> const QualityNodeDescriptors&;
/// The tier a node follows: the host's tier when known, otherwise High.
auto effectiveQualityTier(const HostQualitySnapshot* quality) noexcept -> unsigned;
} // namespace liberafx::builtin_node_detail
