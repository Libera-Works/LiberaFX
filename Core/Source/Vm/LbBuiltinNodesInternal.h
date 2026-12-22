#pragma once

#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "../Collision/LbCollideNodes.h"
#include "../Math/LbNoiseNodes.h"
#include "../Math/QuaternionRandom/LbQuaternionRandomNodes.h"
#include <array>

namespace liberafx::builtin_node_detail
{
constexpr auto kLbArithmeticNodeCount = 47;
constexpr auto kLbScalarNodeCount = 11;
constexpr auto kLbSignalNodeCount = 2;
constexpr auto kLbLifetimeNodeCount = 2;
constexpr auto kLbHostTimeNodeCount = 5;
constexpr auto kLbDelayNodeCount = 1;
constexpr auto kLbForceNodeCount = 2;
constexpr auto kLbPhaseNodeCount = 3;
constexpr auto kLbQualityNodeCount = 6; // Scalability, Quality Tier, #101 Point Set Count, #290 Finish State x3
using ArithmeticNodeDescriptors = std::array<CustomNodeDescriptor, kLbArithmeticNodeCount>;
using SignalNodeDescriptors = std::array<CustomNodeDescriptor, kLbSignalNodeCount>;
using LifetimeNodeDescriptors = std::array<CustomNodeDescriptor, kLbLifetimeNodeCount>;
using HostTimeNodeDescriptors = std::array<CustomNodeDescriptor, kLbHostTimeNodeCount>;
using ForceNodeDescriptors = std::array<CustomNodeDescriptor, kLbForceNodeCount>;
using PhaseNodeDescriptors = std::array<CustomNodeDescriptor, kLbPhaseNodeCount>;
using QualityNodeDescriptors = std::array<CustomNodeDescriptor, kLbQualityNodeCount>;
constexpr auto kLbBuiltinNodeCount = kLbArithmeticNodeCount + kLbSignalNodeCount +
                                  kLbLifetimeNodeCount + kLbHostTimeNodeCount + kLbDelayNodeCount + kLbForceNodeCount +
                                  kLbPhaseNodeCount + kLbQualityNodeCount + kLbScalarNodeCount +
                                  quaternion_random_node_detail::kLbQuaternionRandomNodeCount +
                                  noise_node_detail::kLbNoiseNodeCount +
                                  collide_node_detail::kLbCollideNodeCount;

auto arithmeticNodeDescriptors() noexcept -> const ArithmeticNodeDescriptors&;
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
