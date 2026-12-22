#pragma once

#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Vm/LbVfxRuntime.h"
#include "liberafx/engine/Vm/LbVmOperations.generated.h"
#include "../Math/LbVectorMath.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace liberafx::vfx_runtime_detail {

// #144 program format, docs/design/bytecode.md.
constexpr auto kLbHeaderSize = std::size_t{32};
constexpr auto kLbNodeRecordSize = std::size_t{16};
constexpr auto kLbValueRecordSize = std::size_t{12};
constexpr auto kLbParameterRecordSize = std::size_t{12};
constexpr auto kLbTypeRecordSize = std::size_t{56};
constexpr auto kLbCurveKeySize = std::size_t{40};
constexpr auto kLbMaxNodes = std::uint32_t{10000};
constexpr auto kLbMaxWords = std::uint32_t{1u << 24};
constexpr auto kLbMaxCurveKeysPerInstruction = std::uint32_t{10000};
constexpr auto kLbMaxCurveKeysTotal = std::uint32_t{100000};
constexpr auto kLbMaxSignalRoutes = std::size_t{1000000};
constexpr auto kLbMaxLogicalQueueEvents = std::size_t{1000000};
constexpr auto kLbNoInput = std::uint32_t{0xffffffffu};
constexpr auto kLbConstantBit = std::uint32_t{0x80000000u};
constexpr auto kLbNoGuard = std::uint16_t{0xffff};
// Logical (Core) descriptors keep four double ports internally.
constexpr auto kLbCustomMaxPorts = std::uint8_t{4};

// Node kinds (SMAP byte 9).
enum class NodeKind : std::uint8_t {
  Operation = 0, Alias = 1, CustomParameter = 2, CustomSignal = 3, Logical = 4, Curve = 5,
  EnumValue = 6, EnumSelect = 7, BranchTime = 8, CurrentPhase = 9, PhaseTime = 10, Time = 11
};
constexpr auto kLbNodeKindCount = std::uint8_t{12};
constexpr auto isCustomNode(NodeKind kind) noexcept -> bool {
  return kind == NodeKind::CustomParameter || kind == NodeKind::CustomSignal;
}
constexpr auto kLbValueFlagColor = std::uint8_t{1};
constexpr auto kLbValueFlagEnum = std::uint8_t{2};
constexpr auto kLbParameterFlagColor = std::uint8_t{1};
constexpr auto kLbParameterFlagConnected = std::uint8_t{2};
constexpr auto kLbParameterFlagEnum = std::uint8_t{4};
constexpr auto kLbParameterFlagChannel = std::uint8_t{8};

constexpr auto kLbEnumBranchHeaderSize = std::size_t{16};
constexpr auto kLbEnumValueRecordSize = std::size_t{24};
constexpr auto kLbEnumSelectRecordSize = std::size_t{68};
constexpr auto kLbEnumCaseRecordSize = std::size_t{40};
constexpr auto kLbEnumGuardRecordSize = std::size_t{40};
constexpr auto kLbLogicalEventHeaderSize = std::size_t{16};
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

// #359 a variable of a graph that is no particle stage: its value, and one that sets it (configuration: the value's node).
constexpr auto kLbLogicalVariableValueTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x01, 0x33};

constexpr auto kLbLogicalVariableSetTypeId = std::array<std::uint8_t, 16>{
    0xe9, 0x77, 0x8c, 0x40, 0x20, 0x9b, 0x4c, 0xe8,
    0x91, 0x8d, 0x35, 0xc0, 0x00, 0x00, 0x01, 0x34};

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
inline auto read16(const std::uint8_t *bytes) noexcept -> std::uint16_t {
  return static_cast<std::uint16_t>(bytes[0] | (std::uint16_t{bytes[1]} << 8));
}

inline auto read32(const std::uint8_t *bytes) noexcept -> std::uint32_t {
  return std::uint32_t{bytes[0]} | (std::uint32_t{bytes[1]} << 8) |
         (std::uint32_t{bytes[2]} << 16) | (std::uint32_t{bytes[3]} << 24);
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

inline auto validStateAlignment(std::size_t alignment) noexcept -> bool {
  return alignment >= kLbCustomWorkAlignment &&
         alignment <= kLbMaxCustomStateAlignment &&
         (alignment & (alignment - 1)) == 0;
}

} // namespace liberafx::vfx_runtime_detail

#include "liberafx/engine/Vm/LbVmOperations.generated.h"

namespace liberafx::vfx_runtime_detail {

inline auto loadFloat(const std::uint8_t *bytes) noexcept -> float {
  auto value = 0.0f;
  std::memcpy(&value, bytes, sizeof(value));
  return value;
}

inline auto wordToInt(float word) noexcept -> std::int32_t {
  auto value = std::int32_t{};
  std::memcpy(&value, &word, sizeof(value));
  return value;
}

inline auto intToWord(std::int32_t value) noexcept -> float {
  auto word = 0.0f;
  std::memcpy(&word, &value, sizeof(word));
  return word;
}

// Word count of an LbVmType id, 0 when the id is not a value type.
inline auto vmTypeWords(std::uint8_t type) noexcept -> std::uint32_t {
  return type != 0 && type < vm::kLbVmTypeCount ? vm::kLbVmTypeWords[type] : 0;
}

inline auto vmTypeIsFloat(std::uint8_t type) noexcept -> bool {
  return type != 0 && type < vm::kLbVmTypeCount &&
         type != static_cast<std::uint8_t>(vm::LbVmType::Int32);
}

constexpr auto kLbTypeInt32 = static_cast<std::uint8_t>(vm::LbVmType::Int32);
constexpr auto kLbTypeFloat = static_cast<std::uint8_t>(vm::LbVmType::Float);
constexpr auto kLbTypeFloat4 = static_cast<std::uint8_t>(vm::LbVmType::Float4);

// Float type for 1..4 words (logical descriptors and Signal payloads).
inline auto floatTypeForWidth(std::uint32_t width) noexcept -> std::uint8_t {
  return width >= 1 && width <= 4 ? static_cast<std::uint8_t>(width) : 0;
}

// Custom node output i starts at the sum of the earlier outputs' words, each rounded up to 4.
inline auto packedWords(std::uint32_t words) noexcept -> std::uint32_t {
  return (words + 3u) & ~3u;
}

// Node record (SMAP) fields.
struct NodeRecord final {
  std::uint32_t code = kLbNoInput;
  std::uint32_t firstValue = kLbNoInput;
  std::uint8_t valueCount = 0;
  NodeKind kind = NodeKind::Operation;
  std::uint8_t flags = 0;
  std::uint8_t branchCount = 0;
  std::uint32_t guard = kLbNoInput;
};

inline auto readNode(const std::uint8_t *bytes, std::size_t mapOffset,
                     std::uint32_t index) noexcept -> NodeRecord {
  auto record = bytes + mapOffset + std::size_t{index} * kLbNodeRecordSize;
  auto node = NodeRecord{};
  node.code = read32(record);
  node.firstValue = read32(record + 4);
  node.valueCount = record[8];
  node.kind = static_cast<NodeKind>(record[9]);
  node.flags = record[10];
  node.branchCount = record[11];
  auto guard = read16(record + 12);
  node.guard = guard == kLbNoGuard ? kLbNoInput : guard;
  return node;
}

// Value record (VALS) fields.
struct ValueRecord final {
  std::uint32_t node = 0;
  std::uint8_t port = 0;
  std::uint8_t type = 0;
  std::uint8_t flags = 0;
  std::uint32_t offset = 0; // bit 31: constant pool
};

inline auto readValue(const std::uint8_t *bytes, std::size_t valuesOffset,
                      std::uint32_t index) noexcept -> ValueRecord {
  auto record = bytes + valuesOffset + std::size_t{index} * kLbValueRecordSize;
  return {read32(record), record[4], record[5], record[6], read32(record + 8)};
}

// Parameter record (PMAP) fields.
struct ParameterRecord final {
  std::uint32_t node = 0;
  std::uint8_t slot = 0;
  std::uint8_t type = 0;
  std::uint8_t flags = 0;
  std::uint32_t offset = 0;
};

inline auto readParameter(const std::uint8_t *bytes, std::size_t offset,
                          std::uint32_t index) noexcept -> ParameterRecord {
  auto record = bytes + offset + std::size_t{index} * kLbParameterRecordSize;
  return {read32(record), record[4], record[5], record[6], read32(record + 8)};
}

// Type record (TYPE) fields.
struct TypeRecord final {
  const std::uint8_t *typeId = nullptr;
  std::uint32_t abiVersion = 0;
  std::uint8_t kind = 0;
  std::uint8_t inputCount = 0, outputCount = 0, branchCount = 0;
  const std::uint8_t *inputTypes = nullptr;
  const std::uint8_t *outputTypes = nullptr;
  std::uint16_t inputColors = 0;
  std::uint8_t outputColors = 0;
};

inline auto readType(const std::uint8_t *bytes, std::size_t offset,
                     std::uint32_t index) noexcept -> TypeRecord {
  auto record = bytes + offset + std::size_t{index} * kLbTypeRecordSize;
  auto type = TypeRecord{};
  type.typeId = record;
  type.abiVersion = read32(record + 16);
  type.kind = record[20];
  type.inputCount = record[21];
  type.outputCount = record[22];
  type.branchCount = record[23];
  type.inputTypes = record + 24;
  type.outputTypes = record + 40;
  type.inputColors = read16(record + 48);
  type.outputColors = record[50];
  return type;
}

// Instruction header word.
struct InstructionHeader final {
  std::uint16_t op = 0;
  std::uint8_t flags = 0;
  std::uint8_t operandCount = 0;
};

inline auto readInstruction(const std::uint8_t *code) noexcept -> InstructionHeader {
  auto word = read32(code);
  return {static_cast<std::uint16_t>(word & 0xffffu),
          static_cast<std::uint8_t>((word >> 16) & 0xffu),
          static_cast<std::uint8_t>(word >> 24)};
}

// #359: only a Select reads this instruction's result, directly or through others with this bit. A result that is no finite
// number (or a division by zero) then does not stop the evaluation: it stays as NaN, and stops it if a Select chooses it.
constexpr auto kLbInstructionForSelect = std::uint8_t{1};

// How many inputs of such an instruction must be finite numbers before it runs: all, but of a Select only the number and
// the limit. Its two values may be wrong; it then checks the one it chooses, as every Select does.
constexpr auto checkedInputs(std::uint16_t op, std::uint32_t inputCount) noexcept -> std::uint32_t
{
    constexpr auto first = static_cast<std::uint16_t>(vm::LbVmOp::SelectF1), last = static_cast<std::uint16_t>(vm::LbVmOp::SelectM44);
    return op >= first && op <= last ? 2u : inputCount;
}

// #276: a node of Program::decoded_ (built by decodeNodes at load): the node map's code and guard, the kind, the
// instruction's op and operand count, and where its operands start in the same buffer.
constexpr auto kLbDecodedNodeWords = std::size_t{4};
struct DecodedNode final {
  std::uint32_t code = kLbNoInput;
  std::uint32_t guard = kLbNoInput;
  NodeKind kind = NodeKind::Operation;
  std::uint8_t operandCount = 0;
  std::uint16_t op = 0;
  bool forSelect = false; // kLbInstructionForSelect
  const std::uint32_t *operands = nullptr;
};

inline auto decodedNode(const std::uint32_t *table, std::uint32_t index) noexcept -> DecodedNode {
  const auto record = table + std::size_t{index} * kLbDecodedNodeWords;
  auto node = DecodedNode{};
  node.code = record[0];
  node.guard = record[1];
  node.kind = static_cast<NodeKind>(record[2] & 0x7fu);
  node.forSelect = (record[2] & 0x80u) != 0;
  node.operandCount = static_cast<std::uint8_t>((record[2] >> 8) & 0xffu);
  node.op = static_cast<std::uint16_t>(record[2] >> 16);
  node.operands = table + record[3];
  return node;
}

constexpr auto opId(vm::LbVmOp op) noexcept -> std::uint16_t {
  return static_cast<std::uint16_t>(op);
}

} // namespace liberafx::vfx_runtime_detail

namespace liberafx::vfx_runtime_detail {
// The loaded blocks the metadata validators need.
struct ProgramLayout final {
  const std::uint8_t *bytes = nullptr;
  std::uint32_t nodeCount = 0;
  std::size_t nodeIds = 0, nodeMap = 0, values = 0;
  std::uint32_t valueRecordCount = 0;
};

inline auto layoutNodeId(const ProgramLayout &layout, std::uint32_t index) noexcept
    -> const std::uint8_t * {
  return layout.bytes + layout.nodeIds + std::size_t{index} * 16;
}

inline auto layoutNode(const ProgramLayout &layout, std::uint32_t index) noexcept -> NodeRecord {
  return readNode(layout.bytes, layout.nodeMap, index);
}

// The node's first output value; type 0 when it has none.
inline auto layoutFirstValue(const ProgramLayout &layout, std::uint32_t index) noexcept -> ValueRecord {
  auto node = layoutNode(layout, index);
  if (node.valueCount == 0 || node.firstValue >= layout.valueRecordCount) return {};
  return readValue(layout.bytes, layout.values, node.firstValue);
}

inline auto findNode(const ProgramLayout &layout, const std::uint8_t *nodeId,
                     std::uint32_t &out) noexcept -> bool {
  for (auto index = 0u; index < layout.nodeCount; ++index) {
    if (std::memcmp(layoutNodeId(layout, index), nodeId, 16) == 0) {
      out = index;
      return true;
    }
  }
  return false;
}

inline auto isEnumSource(NodeKind kind) noexcept -> bool {
  return kind == NodeKind::EnumValue || kind == NodeKind::CurrentPhase;
}

inline auto isSignalNode(NodeKind kind) noexcept -> bool {
  return kind == NodeKind::CustomSignal || kind == NodeKind::Logical;
}
} // namespace liberafx::vfx_runtime_detail
