#pragma once

#include "liberafx/LbVfxRuntime.h"
#include "QuaternionRandom/LbQuaternionRandomNodes.h"
#include <array>

namespace liberafx::builtin_node_detail
{
constexpr auto kLbArithmeticNodeCount = 47;
constexpr auto kLbScalarNodeCount = 11;
constexpr auto kLbMatrixNodeCount = 13;
constexpr auto kLbOrderedMatrixNodeCount = 4;
constexpr auto kLbSignalNodeCount = 2;
constexpr auto kLbLifetimeNodeCount = 2;
constexpr auto kLbHostTimeNodeCount = 5;
constexpr auto kLbDelayNodeCount = 1;
constexpr auto kLbForceNodeCount = 2;
constexpr auto kLbPhaseNodeCount = 3;
constexpr auto kLbQualityNodeCount = 3; // Scalability, Quality Tier, #101 Point Set Count
using ArithmeticNodeDescriptors = std::array<CustomNodeDescriptor, kLbArithmeticNodeCount>;
using MatrixNodeDescriptors = std::array<CustomNodeDescriptor, kLbMatrixNodeCount>;
using OrderedMatrixNodeDescriptors = std::array<CustomNodeDescriptor, kLbOrderedMatrixNodeCount>;
using SignalNodeDescriptors = std::array<CustomNodeDescriptor, kLbSignalNodeCount>;
using LifetimeNodeDescriptors = std::array<CustomNodeDescriptor, kLbLifetimeNodeCount>;
using HostTimeNodeDescriptors = std::array<CustomNodeDescriptor, kLbHostTimeNodeCount>;
using ForceNodeDescriptors = std::array<CustomNodeDescriptor, kLbForceNodeCount>;
using PhaseNodeDescriptors = std::array<CustomNodeDescriptor, kLbPhaseNodeCount>;
using QualityNodeDescriptors = std::array<CustomNodeDescriptor, kLbQualityNodeCount>;
constexpr auto kLbBuiltinNodeCount = kLbArithmeticNodeCount + kLbMatrixNodeCount + kLbOrderedMatrixNodeCount + kLbSignalNodeCount +
                                  kLbLifetimeNodeCount + kLbHostTimeNodeCount + kLbDelayNodeCount + kLbForceNodeCount +
                                  kLbPhaseNodeCount + kLbQualityNodeCount + kLbScalarNodeCount +
                                  quaternion_random_node_detail::kLbQuaternionRandomNodeCount;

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
