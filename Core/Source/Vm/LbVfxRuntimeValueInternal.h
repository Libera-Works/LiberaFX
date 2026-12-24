#pragma once

#include "LbVfxRuntimeBinaryInternal.h"

namespace liberafx::vfx_runtime_detail {
inline auto alignUp(std::size_t value, std::size_t alignment,
                    std::size_t &out) noexcept -> bool {
  auto padding = alignment - 1;
  if (value > std::numeric_limits<std::size_t>::max() - padding) {
    return false;
  }
  out = (value + padding) & ~padding;
  return true;
}

inline auto isAligned(const void *pointer, std::size_t alignment) noexcept
    -> bool {
  return pointer != nullptr &&
         reinterpret_cast<std::uintptr_t>(pointer) % alignment == 0;
}

inline auto stateOffset(const CustomNodeBinding *bindings,
                        std::size_t nodeIndex) noexcept -> std::size_t {
  return bindings[nodeIndex].stateOffset;
}

// A value word as the number a host reads.
inline auto wordToDouble(float word, std::uint8_t type) noexcept -> double {
  return type == kLbTypeInt32 ? static_cast<double>(wordToInt(word))
                              : static_cast<double>(word);
}

// #500: whether a Parameter node may run again in the same step, and on any thread: it says what its result follows from
// (CustomNodeReads) and keeps nothing. A node that a host puts in the place of a Core node says so itself, or does not.
inline auto isPureCustomNode(const CustomNodeDescriptor *descriptor) noexcept
    -> bool {
  return descriptor != nullptr && descriptor->abiVersion == 1 &&
         descriptor->execution == CustomExecution::Parameter &&
         descriptor->stateBytes == 0 && descriptor->context == nullptr &&
         descriptor->initialize == nullptr && descriptor->cleanup == nullptr &&
         descriptor->reads != CustomNodeReads::Unstated;
}

inline auto validInt32(double value) noexcept -> bool {
  return std::isfinite(value) && std::trunc(value) == value &&
         value >= std::numeric_limits<std::int32_t>::min() &&
         value <= std::numeric_limits<std::int32_t>::max();
}

inline auto int32FromDouble(double value, std::int32_t &result) noexcept
    -> Result {
  if (!std::isfinite(value)) {
    return Result::NonFinite;
  }
  if (!validInt32(value)) {
    return Result::InvalidValueType;
  }
  result = static_cast<std::int32_t>(value);
  return Result::Ok;
}

inline auto validCurveKey(const std::uint8_t *key) noexcept -> bool {
  auto time = readDouble(key);
  auto value = readDouble(key + 8);
  auto inSlope = readDouble(key + 16);
  auto outSlope = readDouble(key + 24);
  if (!std::isfinite(time) || std::abs(time) > 1'000'000 ||
      !std::isfinite(value) || std::abs(value) > 1'000'000 ||
      !std::isfinite(inSlope) || std::abs(inSlope) > 1'000'000 ||
      !std::isfinite(outSlope) || std::abs(outSlope) > 1'000'000 ||
      key[32] > 2) {
    return false;
  }
  for (auto byte = 33u; byte < kLbCurveKeySize; ++byte) {
    if (key[byte] != 0) {
      return false;
    }
  }
  return true;
}

// The value between two neighbouring keys (left.time < time <= right.time).
inline auto curveSegment(const std::uint8_t *left, const std::uint8_t *right,
                         double time) noexcept -> double {
  auto leftTime = readDouble(left);
  auto rightTime = readDouble(right);
  auto leftValue = readDouble(left + 8);
  auto rightValue = readDouble(right + 8);
  auto span = rightTime - leftTime;
  auto t = (time - leftTime) / span;
  switch (left[32]) {
  case 0:
    return leftValue;
  case 1:
    return leftValue + (rightValue - leftValue) * t;
  case 2:
    return (2 * t * t * t - 3 * t * t + 1) * leftValue +
           (t * t * t - 2 * t * t + t) * span * readDouble(left + 24) +
           (-2 * t * t * t + 3 * t * t) * rightValue +
           (t * t * t - t * t) * span * readDouble(right + 16);
  default:
    return 0;
  }
}

inline auto evaluateCurve(const std::uint8_t *keys, std::uint32_t count,
                          double time) noexcept -> double {
  if (count == 0) {
    return 0;
  }
  auto keyAt = [&](std::uint32_t index) noexcept {
    return keys + std::size_t{index} * kLbCurveKeySize;
  };
  auto first = keyAt(0);
  auto last = keyAt(count - 1);
  if (time <= readDouble(first)) {
    return readDouble(first + 8);
  }
  if (time >= readDouble(last)) {
    return readDouble(last + 8);
  }
  auto low = 0u;
  auto high = count - 1;
  while (high - low > 1) {
    auto middle = low + (high - low) / 2;
    if (time <= readDouble(keyAt(middle))) {
      high = middle;
    } else {
      low = middle;
    }
  }
  return curveSegment(keyAt(low), keyAt(high), time);
}

inline auto evaluateCurve(const CurveKey *keys, std::size_t count,
                          double time) noexcept -> double {
  if (count == 0) {
    return 0;
  }
  if (time <= keys[0].time) {
    return keys[0].value;
  }
  if (time >= keys[count - 1].time) {
    return keys[count - 1].value;
  }
  auto low = std::size_t{};
  auto high = count - 1;
  while (high - low > 1) {
    auto middle = low + (high - low) / 2;
    if (time <= keys[middle].time) {
      high = middle;
    } else {
      low = middle;
    }
  }
  const auto &left = keys[low];
  const auto &right = keys[high];
  auto span = right.time - left.time;
  auto t = (time - left.time) / span;
  switch (left.interpolation) {
  case 0:
    return left.value;
  case 1:
    return left.value + (right.value - left.value) * t;
  case 2:
    return (2 * t * t * t - 3 * t * t + 1) * left.value +
           (t * t * t - 2 * t * t + t) * span * left.outSlope +
           (-2 * t * t * t + 3 * t * t) * right.value +
           (t * t * t - t * t) * span * right.inSlope;
  default:
    return 0;
  }
}

inline auto rangesOverlap(const void *first, std::size_t firstSize,
                          const void *second, std::size_t secondSize) noexcept
    -> bool {
  if (firstSize == 0 || secondSize == 0) {
    return false;
  }
  auto firstStart = reinterpret_cast<std::uintptr_t>(first);
  auto secondStart = reinterpret_cast<std::uintptr_t>(second);
  if (firstSize > std::numeric_limits<std::uintptr_t>::max() - firstStart ||
      secondSize > std::numeric_limits<std::uintptr_t>::max() - secondStart) {
    return true;
  }
  return firstStart < secondStart + secondSize &&
         secondStart < firstStart + firstSize;
}
} // namespace liberafx::vfx_runtime_detail
