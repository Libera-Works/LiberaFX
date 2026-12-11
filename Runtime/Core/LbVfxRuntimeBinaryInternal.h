#pragma once

#include "liberafx/LbFormatVersions.h"
#include "liberafx/LbVfxRuntime.h"
#include "liberafx/math/LbVectorMath.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace liberafx::vfx_runtime_detail {

constexpr auto kLbTypedHeaderSize = std::size_t{16};
// Every record is kLbCustomInstructionSize bytes; the fields of a non-custom record end at kLbTypedInstructionSize.
constexpr auto kLbTypedInstructionSize = std::size_t{96};
constexpr auto kLbCustomInstructionSize = std::size_t{256};
constexpr auto kLbCurveKeySize = std::size_t{40};
constexpr auto kLbMaxNodes = std::uint32_t{10000};
constexpr auto kLbMaxCurveKeysPerInstruction = std::uint32_t{10000};
constexpr auto kLbMaxCurveKeysTotal = std::uint32_t{100000};
constexpr auto kLbMaxSignalRoutes = std::size_t{1000000};
constexpr auto kLbMaxLogicalQueueEvents = std::size_t{1000000};
constexpr auto kLbNoInput = std::uint32_t{0xffffffffu};
constexpr auto kLbCustomParameterOpcode = std::uint8_t{40};
constexpr auto kLbCustomSignalOpcode = std::uint8_t{41};
constexpr auto kLbCurveOpcode = std::uint8_t{42};
constexpr auto kLbEnumValueOpcode = std::uint8_t{43};
constexpr auto kLbEnumSelectOpcode = std::uint8_t{44};
constexpr auto kLbBranchTimeOpcode = std::uint8_t{45};
constexpr auto kLbLogicalEventSignalOpcode = std::uint8_t{47};
constexpr auto kLbCurrentPhaseOpcode = std::uint8_t{55};
constexpr auto kLbPhaseTimeOpcode = std::uint8_t{56};

constexpr auto isEnumSourceOpcode(std::uint8_t opcode) noexcept -> bool {
  return opcode == kLbEnumValueOpcode || opcode == kLbCurrentPhaseOpcode;
}

inline auto branchGuard(const std::uint8_t *current,
                        std::uint16_t version) noexcept -> std::uint32_t;
constexpr auto kLbInt32Opcode = std::uint8_t{48};
constexpr auto kLbInt32AddOpcode = std::uint8_t{49};
constexpr auto kLbInt32SubtractOpcode = std::uint8_t{50};
constexpr auto kLbInt32MultiplyOpcode = std::uint8_t{51};
constexpr auto kLbInt32DivideOpcode = std::uint8_t{52};
constexpr auto kLbFloatToInt32Opcode = std::uint8_t{53};
constexpr auto kLbInt32ToFloatOpcode = std::uint8_t{54};
constexpr auto kLbCustomMaxPorts = std::uint8_t{4};
constexpr auto kLbEnumBranchHeaderSize = std::size_t{16};
constexpr auto kLbEnumValueRecordSize = std::size_t{24};
constexpr auto kLbEnumSelectRecordSize = std::size_t{68};
constexpr auto kLbEnumCaseRecordSize = std::size_t{40};
constexpr auto kLbEnumGuardRecordSize = std::size_t{40};
constexpr auto kLbLogicalEventHeaderSize = std::size_t{16};
constexpr auto kLbValueTypeHeaderSize = std::size_t{8};
constexpr auto kLbValueTypeRecordSize = std::size_t{8};
constexpr auto kLbLogicalInstructionRecordSize = std::size_t{32};
constexpr auto kLbLogicalSignalRouteRecordSize = std::size_t{12};
constexpr auto kLbCustomWorkAlignment = std::size_t{16};
constexpr auto kLbMaxCustomStateAlignment = std::size_t{64};
constexpr auto kLbLogicalCompareTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x01};
constexpr auto kLbLogicalAndTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x02};
constexpr auto kLbLogicalOrTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x03};
constexpr auto kLbLogicalSignalToNumberTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x04};
constexpr auto kLbLogicalLoopClockTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x05};
constexpr auto kLbLogicalQualityBranchTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x06};
constexpr auto kLbLogicalEmissionBurstTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x08};
constexpr auto kLbLogicalSignalCaptureTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x07};
constexpr auto kLbLogicalTemporal1TypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x09};

constexpr auto kLbLogicalTemporal2TypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x0a};

constexpr auto kLbLogicalTemporal3TypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x0b};

constexpr auto kLbLogicalTemporal4TypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x0c};

constexpr auto kLbLogicalTemporal5TypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x00, 0x0d};

constexpr auto kLbValueTypeFloat = std::uint8_t{1};
constexpr auto kLbValueTypeInt32 = std::uint8_t{2};
constexpr auto kLbValueTypeVector2 = std::uint8_t{3};
constexpr auto kLbValueTypeVector3 = std::uint8_t{4};
constexpr auto kLbValueTypeVector4 = std::uint8_t{5};
constexpr auto kLbValueTypeColor = std::uint8_t{6};
constexpr auto kLbValueTypeEnum = std::uint8_t{7};
inline std::atomic<std::uint64_t> nextProgramGeneration{1};
inline std::atomic<std::uint64_t> nextInstanceGeneration{1};
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559,
              "LIBERA FX requires IEEE-754 binary64.");

inline auto validStateAlignment(std::size_t alignment) noexcept -> bool;
inline auto instruction(const std::uint8_t *bytes, std::uint16_t version,
                        std::size_t index) noexcept -> const std::uint8_t *;

inline auto read16(const std::uint8_t *bytes) noexcept -> std::uint16_t {
  return static_cast<std::uint16_t>(bytes[0] | (std::uint16_t{bytes[1]} << 8));
}

inline auto read32(const std::uint8_t *bytes) noexcept -> std::uint32_t {
  return std::uint32_t{bytes[0]} | (std::uint32_t{bytes[1]} << 8) |
         (std::uint32_t{bytes[2]} << 16) | (std::uint32_t{bytes[3]} << 24);
}

inline auto branchGuard(const std::uint8_t *current,
                        std::uint16_t /*version*/) noexcept -> std::uint32_t {
  auto opcode = current[16];
  auto customLayout = opcode == kLbCustomParameterOpcode ||
                      opcode == kLbCustomSignalOpcode ||
                      opcode == kLbLogicalEventSignalOpcode;
  return read32(current + (customLayout ? 44 : 112));
}

inline auto read64(const std::uint8_t *bytes) noexcept -> std::uint64_t {
  auto value = std::uint64_t{0};
  for (auto index = 0u; index < 8; ++index) {
    value |= std::uint64_t{bytes[index]} << (index * 8);
  }
  return value;
}

inline auto readI32(const std::uint8_t *bytes) noexcept -> std::int32_t {
  auto bits = read32(bytes);
  auto value = std::int32_t{};
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

inline auto readDouble(const std::uint8_t *bytes) noexcept -> double {
  auto bits = read64(bytes);
  auto value = double{};
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

inline void write64(std::uint8_t *bytes, std::uint64_t value) noexcept {
  for (auto index = 0u; index < 8; ++index) {
    bytes[index] = static_cast<std::uint8_t>(value >> (index * 8));
  }
}

inline void writeDouble(std::uint8_t *bytes, double value) noexcept {
  auto bits = std::uint64_t{};
  std::memcpy(&bits, &value, sizeof(bits));
  write64(bytes, bits);
}

inline auto instruction(const std::uint8_t *bytes, std::uint16_t version,
                        std::size_t index) noexcept -> const std::uint8_t *;

inline auto instruction(const std::uint8_t *bytes, std::uint16_t /*version*/,
                        std::size_t index) noexcept -> const std::uint8_t * {
  return bytes + kLbTypedHeaderSize + index * kLbCustomInstructionSize;
}

inline auto validStateAlignment(std::size_t alignment) noexcept -> bool {
  return alignment >= kLbCustomWorkAlignment &&
         alignment <= kLbMaxCustomStateAlignment &&
         (alignment & (alignment - 1)) == 0;
}

} // namespace liberafx::vfx_runtime_detail
