#pragma once

#include "LbVfxRuntimeBinaryInternal.h"
#include "liberafx/engine/Math/LbNameId.h"

#include <array>
#include <string_view>

namespace liberafx::vfx_runtime_detail {
inline auto validUtf8(const std::uint8_t *text, std::size_t length) noexcept
    -> bool {
  for (auto index = std::size_t{}; index < length;) {
    auto first = text[index++];
    auto codePoint = std::uint32_t{};
    auto continuationCount = 0u;
    if (first < 0x80) {
      codePoint = first;
    } else if (first >= 0xc2 && first <= 0xdf) {
      codePoint = first & 0x1f;
      continuationCount = 1;
    } else if (first >= 0xe0 && first <= 0xef) {
      codePoint = first & 0x0f;
      continuationCount = 2;
    } else if (first >= 0xf0 && first <= 0xf4) {
      codePoint = first & 0x07;
      continuationCount = 3;
    } else {
      return false;
    }
    if (continuationCount > length - index) {
      return false;
    }
    for (auto count = 0u; count < continuationCount; ++count) {
      auto next = text[index++];
      if ((next & 0xc0) != 0x80) {
        return false;
      }
      codePoint = (codePoint << 6) | (next & 0x3f);
    }
    if ((continuationCount == 1 && codePoint < 0x80) ||
        (continuationCount == 2 && codePoint < 0x800) ||
        (continuationCount == 3 && codePoint < 0x10000) ||
        codePoint > 0x10ffff || (codePoint >= 0xd800 && codePoint <= 0xdfff) ||
        codePoint <= 0x1f || (codePoint >= 0x7f && codePoint <= 0x9f)) {
      return false;
    }
  }
  return true;
}

inline auto validGameIoMetadata(const ProgramLayout &layout, std::size_t size,
                                std::size_t offset,
                                std::size_t &metadataEnd) noexcept -> bool {
  const auto data = layout.bytes;
  constexpr auto headerSize = std::size_t{8};
  constexpr auto currentRecordSize = std::size_t{72};
  if (offset > size || size - offset < headerSize ||
      std::memcmp(data + offset, "LFIO", 4) != 0 ||
      read16(data + offset + 6) != 0) {
    return false;
  }
  auto portCount = read16(data + offset + 4);
  if (portCount == 0 || portCount > 256) {
    return false;
  }
  auto cursor = offset + headerSize;
  auto names = std::array<NameId, 256>{}; // of the ports so far
  auto signalRecord = static_cast<const std::uint8_t *>(nullptr);
  auto placedRecord = static_cast<const std::uint8_t *>(nullptr);
  for (auto port = std::uint16_t{}; port < portCount; ++port) {
    if (cursor > size || size - cursor < currentRecordSize) {
      return false;
    }
    auto record = data + cursor;
    auto kind = record[64];
    auto width = record[65];
    // Flags: bit 0 Color, bit 1 world (#144 stage 5: a World Position Float3 or a world transform Matrix property),
    // bit 2 signal value (#196: the value of the Input / Output Signal record right before it, with the same name),
    // bit 3 signal position (#290: of the Output Signal, after its value; same name, a World Position), bit 4 with
    // bit 3: only for Signals that bring one, bit 5 Bool (#424: a number that is 0 or 1).
    auto flags = record[66];
    auto isColor = flags & 1u;
    auto isWorld = (flags >> 1) & 1u;
    auto signalValue = (flags >> 2) & 1u;
    auto signalPosition = (flags >> 3) & 3u;
    auto bindingCount = record[67];
    auto nameLength = read16(record + 68);
    auto matrix = width == 16;
    if (kind > 4 || flags > 63 || signalPosition == 2 || nameLength == 0 ||
        ((flags & 32u) && ((kind != 0 && kind != 2) || width != 1 || signalPosition)) ||
        (isWorld && ((kind != 0 && kind != 2) || (width != 3 && width != 16))) ||
        nameLength > 128 || read16(record + 70) != 0 ||
        bindingCount != (matrix ? 4 : 1) ||
        (kind == 1 || kind == 3
             ? width != 0 || isColor != 0 || bindingCount != 1
             : (matrix ? kind == 1 || kind == 3 || isColor != 0
                       : width < 1 || width > 4 || (isColor && width != 4)) ||
                   (kind == 4 && !matrix))) {
      return false;
    }
    auto nameOffset = cursor + currentRecordSize;
    if (nameOffset > size || size - nameOffset < std::size_t{nameLength} + 1 ||
        data[nameOffset + nameLength] != 0 || data[nameOffset] == ' ' ||
        data[nameOffset + nameLength - 1] == ' ' ||
        !validUtf8(data + nameOffset, nameLength)) {
      return false;
    }
    // #196: a signal value follows its signal (Input Property after Input Signal, Output Property after Output
    // Signal) and has its name.
    if (signalValue &&
        (!signalRecord || (kind != 0 && kind != 2) || signalRecord[64] != kind + 1 ||
         read16(signalRecord + 68) != nameLength ||
         std::memcmp(signalRecord + currentRecordSize, data + nameOffset, nameLength) != 0)) {
      return false;
    }
    if (signalPosition &&
        (!placedRecord || kind != 2 || width != 3 || !isWorld || signalValue || isColor ||
         read16(placedRecord + 68) != nameLength ||
         std::memcmp(placedRecord + currentRecordSize, data + nameOffset, nameLength) != 0)) {
      return false;
    }
    // The Output Signal that a position may follow: right after it, or after its value.
    placedRecord = kind == 3 ? record : signalValue && kind == 2 ? signalRecord : nullptr;
    for (auto row = 0u; row < bindingCount; ++row) {
      auto nodeId = record + row * 16;
      auto emptyId = true;
      for (auto byte = 0u; byte < 16; ++byte) {
        emptyId = emptyId && nodeId[byte] == 0;
      }
      if (emptyId) {
        return false;
      }
      auto nodeIndex = std::uint32_t{};
      if (!findNode(layout, nodeId, nodeIndex)) {
        return false;
      }
      auto node = layoutNode(layout, nodeIndex);
      auto value = layoutFirstValue(layout, nodeIndex);
      auto rowWidth = matrix ? std::uint8_t{4} : width;
      if ((kind == 1 || kind == 3)
              ? (node.kind != NodeKind::CustomSignal &&
                 (node.kind != NodeKind::Logical || node.branchCount == 0))
              : vmTypeWords(value.type) != rowWidth ||
                    ((value.flags & kLbValueFlagColor) != 0) != (isColor != 0)) {
        return false;
      }
      for (auto earlierRow = 0u; earlierRow < row; ++earlierRow) {
        if (std::memcmp(nodeId, record + earlierRow * 16, 16) == 0) {
          return false;
        }
      }
    }
    names[port] = NameId(std::string_view(reinterpret_cast<const char *>(data) + nameOffset, nameLength));
    auto previousPort = std::size_t{};
    for (auto previous = offset + headerSize; previous < cursor; ++previousPort) {
      auto previousRecord = data + previous;
      auto previousKind = previousRecord[64];
      auto previousBindingCount = previousRecord[67];
      auto previousNameLength = read16(previousRecord + 68);
      auto duplicateName = previousNameLength == nameLength &&
                           std::memcmp(data + previous + currentRecordSize,
                                       data + nameOffset, nameLength) == 0;
      // #593: names are found by their number, so two names must not share one.
      if (!duplicateName && names[previousPort] == names[port]) {
        return false;
      }
      // A position was compared with its Signal above, and the Signal's name with every earlier one.
      const auto signalPair = signalPosition || (signalValue && previous + currentRecordSize + previousNameLength + 1 == cursor);
      if (duplicateName && kind != 4 && previousKind != 4 && !signalPair) {
        return false;
      }
      for (auto row = 0u; row < bindingCount; ++row) {
        for (auto previousRow = 0u; previousRow < previousBindingCount;
             ++previousRow) {
          if (std::memcmp(record + row * 16,
                          previousRecord + previousRow * 16, 16) == 0 &&
              kind != 2 && previousKind != 2) {
            return false;
          }
        }
      }
      previous += currentRecordSize + previousNameLength + 1;
    }
    signalRecord = record;
    cursor = nameOffset + nameLength + 1;
  }
  metadataEnd = cursor;
  return cursor <= size;
}

inline auto validEnumBranchMetadata(
    const ProgramLayout &layout, std::size_t size, std::size_t offset,
    std::size_t &metadataEnd, std::size_t &selectRecordsOffset,
    std::size_t &guardRecordsOffset, std::size_t &guardValuesOffset,
    std::uint16_t &enumValueCount, std::uint16_t &enumSelectCount,
    std::uint16_t &guardCount) noexcept -> bool {
  const auto data = layout.bytes;
  const auto instructionCount = layout.nodeCount;
  if (offset > size || size - offset < kLbEnumBranchHeaderSize ||
      std::memcmp(data + offset, "LFEB", 4) != 0 ||
      read16(data + offset + 4) != 1) {
    return false;
  }
  guardCount = read16(data + offset + 6);
  enumValueCount = read16(data + offset + 8);
  enumSelectCount = read16(data + offset + 10);
  auto declaredSize = read32(data + offset + 12);
  if (declaredSize < kLbEnumBranchHeaderSize || declaredSize > size - offset ||
      guardCount > 255) {
    return false;
  }
  metadataEnd = offset + declaredSize;
  auto valuesOffset = offset + kLbEnumBranchHeaderSize;
  if (std::size_t{enumValueCount} >
      (declaredSize - kLbEnumBranchHeaderSize) / kLbEnumValueRecordSize) {
    return false;
  }
  selectRecordsOffset =
      valuesOffset + std::size_t{enumValueCount} * kLbEnumValueRecordSize;
  if (std::size_t{enumSelectCount} >
      (metadataEnd - selectRecordsOffset) / kLbEnumSelectRecordSize) {
    return false;
  }
  guardRecordsOffset =
      selectRecordsOffset + std::size_t{enumSelectCount} * kLbEnumSelectRecordSize;
  if (std::size_t{guardCount} >
      (metadataEnd - guardRecordsOffset) / kLbEnumGuardRecordSize) {
    return false;
  }
  guardValuesOffset =
      guardRecordsOffset + std::size_t{guardCount} * kLbEnumGuardRecordSize;
  auto caseCursor = guardValuesOffset;
  for (auto index = 0u; index < enumValueCount; ++index) {
    auto record =
        data + valuesOffset + std::size_t{index} * kLbEnumValueRecordSize;
    auto nodeIndex = read32(record);
    if (nodeIndex >= instructionCount) {
      return false;
    }
    if (!isEnumSource(layoutNode(layout, nodeIndex).kind) ||
        layoutFirstValue(layout, nodeIndex).type != kLbTypeInt32) {
      return false;
    }
    for (auto prior = 0u; prior < index; ++prior) {
      if (read32(data + valuesOffset +
                 std::size_t{prior} * kLbEnumValueRecordSize) == nodeIndex) {
        return false;
      }
    }
  }
  for (auto index = 0u; index < enumSelectCount; ++index) {
    auto record =
        data + selectRecordsOffset + std::size_t{index} * kLbEnumSelectRecordSize;
    auto nodeIndex = read32(record);
    auto selectorIndex = read32(record + 4);
    auto defaultSource = read32(record + 8);
    auto outputWidth = record[28];
    auto caseCount = record[29];
    auto casesOffset = read32(record + 32);
    if (nodeIndex >= instructionCount || selectorIndex >= nodeIndex ||
        (defaultSource != kLbNoInput &&
         (defaultSource >= nodeIndex ||
          vmTypeWords(layoutFirstValue(layout, defaultSource).type) != outputWidth)) ||
        outputWidth < 1 || outputWidth > 4 || caseCount > 32 ||
        offset + casesOffset != caseCursor ||
        std::size_t{caseCount} >
            (metadataEnd - caseCursor) / kLbEnumCaseRecordSize) {
      return false;
    }
    if (layoutNode(layout, nodeIndex).kind != NodeKind::EnumSelect ||
        vmTypeWords(layoutFirstValue(layout, nodeIndex).type) != outputWidth ||
        !isEnumSource(layoutNode(layout, selectorIndex).kind)) {
      return false;
    }
    for (auto prior = 0u; prior < index; ++prior) {
      if (read32(data + selectRecordsOffset +
                 std::size_t{prior} * kLbEnumSelectRecordSize) == nodeIndex) {
        return false;
      }
    }
    for (auto lane = 0u; lane < outputWidth; ++lane) {
      if (!std::isfinite(readDouble(record + 36 + lane * 8))) {
        return false;
      }
    }
    for (auto caseIndex = 0u; caseIndex < caseCount; ++caseIndex) {
      auto branch =
          data + caseCursor + std::size_t{caseIndex} * kLbEnumCaseRecordSize;
      auto source = read32(branch + 4);
      for (auto lane = 0u; lane < outputWidth; ++lane) {
        if (!std::isfinite(readDouble(branch + 8 + lane * 8))) {
          return false;
        }
      }
      if (source != kLbNoInput &&
          (source >= nodeIndex ||
           vmTypeWords(layoutFirstValue(layout, source).type) != outputWidth)) {
        return false;
      }
      for (auto prior = 0u; prior < caseIndex; ++prior) {
        if (read32(data + caseCursor +
                   std::size_t{prior} * kLbEnumCaseRecordSize) == read32(branch)) {
          return false;
        }
      }
    }
    caseCursor += std::size_t{caseCount} * kLbEnumCaseRecordSize;
  }
  auto guardDataCursor = caseCursor;
  for (auto index = 0u; index < guardCount; ++index) {
    auto record =
        data + guardRecordsOffset + std::size_t{index} * kLbEnumGuardRecordSize;
    auto selectorIndex = read32(record);
    auto parent = read32(record + 20);
    auto flags = read32(record + 24);
    auto caseCount = read16(record + 28);
    auto excludedCount = read16(record + 30);
    auto guardCaseListOffset = read32(record + 32);
    auto excludedOffset = read32(record + 36);
    if (selectorIndex >= instructionCount ||
        (parent != kLbNoInput && parent >= index) || flags > 1 ||
        offset + guardCaseListOffset != guardDataCursor ||
        std::size_t{caseCount} > (metadataEnd - guardDataCursor) / 4 ||
        offset + excludedOffset !=
            guardDataCursor + std::size_t{caseCount} * 4 ||
        std::size_t{excludedCount} >
            (metadataEnd - (offset + excludedOffset)) / 4) {
      return false;
    }
    if (!isEnumSource(layoutNode(layout, selectorIndex).kind)) {
      return false;
    }
    for (auto caseIndex = 0u; caseIndex < caseCount; ++caseIndex) {
      for (auto prior = 0u; prior < caseIndex; ++prior) {
        if (read32(data + offset + guardCaseListOffset +
                   std::size_t{caseIndex} * 4) ==
            read32(data + offset + guardCaseListOffset +
                   std::size_t{prior} * 4)) {
          return false;
        }
      }
    }
    for (auto caseIndex = 0u; caseIndex < excludedCount; ++caseIndex) {
      for (auto prior = 0u; prior < caseIndex; ++prior) {
        if (read32(data + offset + excludedOffset +
                   std::size_t{caseIndex} * 4) ==
            read32(data + offset + excludedOffset + std::size_t{prior} * 4)) {
          return false;
        }
      }
    }
    guardDataCursor = offset + excludedOffset + std::size_t{excludedCount} * 4;
    auto ancestor = read32(record + 20);
    auto depth = 1u;
    while (ancestor != kLbNoInput) {
      if (++depth > 64 || ancestor >= index) {
        return false;
      }
      ancestor = read32(data + guardRecordsOffset +
                        std::size_t{ancestor} * kLbEnumGuardRecordSize + 20);
    }
  }
  if (guardDataCursor != metadataEnd) {
    return false;
  }
  auto observedEnumValues = std::uint16_t{0};
  auto observedEnumSelects = std::uint16_t{0};
  for (auto index = 0u; index < instructionCount; ++index) {
    auto node = layoutNode(layout, index);
    if (isEnumSource(node.kind)) {
      ++observedEnumValues;
    }
    if (node.kind == NodeKind::EnumSelect) {
      ++observedEnumSelects;
    }
    if (node.guard != kLbNoInput && node.guard >= guardCount) {
      return false;
    }
  }
  return observedEnumValues == enumValueCount &&
         observedEnumSelects == enumSelectCount;
}

inline auto findLogicalDescriptor(const std::uint8_t *typeId,
                                  std::uint32_t abiVersion,
                                  bool &registeredType) noexcept
    -> const LogicalNodeDescriptor * {
  registeredType = false;
  auto count = std::size_t{0};
  auto descriptors = logicalNodes(count);
  for (auto index = std::size_t{0}; index < count; ++index) {
    if (std::memcmp(descriptors[index].typeId, typeId, 16) != 0) {
      continue;
    }
    registeredType = true;
    if (descriptors[index].abiVersion == abiVersion) {
      return &descriptors[index];
    }
  }
  return nullptr;
}

inline auto
validLogicalDescriptor(const LogicalNodeDescriptor &descriptor) noexcept
    -> bool {
  if (descriptor.abiVersion == 0 || descriptor.inputCount > kLbCustomMaxPorts ||
      descriptor.parameterCount > kLbCustomMaxPorts ||
      descriptor.signalInputCount > kLbCustomMaxPorts ||
      descriptor.outputWidth < 1 || descriptor.outputWidth > 4 ||
      descriptor.signalBranchCount > kLbCustomMaxPorts ||
      descriptor.update == nullptr ||
      !validStateAlignment(descriptor.stateAlignment) ||
      descriptor.stateBytes > (std::numeric_limits<std::size_t>::max() -
                               descriptor.stateAlignment + 1) ||
      (descriptor.signalInputCount != 0 && descriptor.onSignal == nullptr)) {
    return false;
  }
  for (auto input = 0u; input < descriptor.inputCount; ++input) {
    if (descriptor.inputWidths[input] < 1 ||
        descriptor.inputWidths[input] > 4) {
      return false;
    }
  }
  return true;
}

inline auto validLogicalConfiguration(const std::uint8_t *typeId,
                                      std::uint32_t configuration) noexcept
    -> bool {
  if (std::memcmp(typeId, kLbLogicalCompareTypeId.data(), 16) == 0) {
    auto operation = configuration & 0xffu;
    auto mode = (configuration >> 8u) & 0xffu;
    return (configuration & 0xffff0000u) == 0 && operation <= 5 && mode <= 1;
  }
  if (std::memcmp(typeId, kLbLogicalAndTypeId.data(), 16) == 0) {
    return (configuration & 0xffffff00u) == 0 && (configuration & 0xffu) <= 1;
  }
  if (std::memcmp(typeId, kLbLogicalOrTypeId.data(), 16) == 0) {
    return configuration == 0;
  }
  if (std::memcmp(typeId, kLbLogicalSignalToNumberTypeId.data(), 16) == 0) {
    return (configuration & 0xffffff00u) == 0 && (configuration & 0xffu) <= 2;
  }
  if (std::memcmp(typeId, kLbLogicalLoopClockTypeId.data(), 16) == 0) {
    return configuration == 0;
  }
  if (std::memcmp(typeId, kLbLogicalQualityBranchTypeId.data(), 16) == 0) {
    return (configuration & 0xffff0000u) == 0 && (configuration & 0xffu) <= 5 &&
           ((configuration >> 8u) & 0xffu) <= 4;
  }
  if (std::memcmp(typeId, kLbLogicalSignalCaptureTypeId.data(), 16) == 0 ||
      std::memcmp(typeId, kLbLogicalVariableValueTypeId.data(), 16) == 0 ||
      std::memcmp(typeId, kLbLogicalEmissionBurstTypeId.data(), 16) == 0) {
    return configuration == 0;
  }
  if (std::memcmp(typeId, kLbLogicalVariableSetTypeId.data(), 16) == 0) {
    return configuration < kLbMaxNodes; // Program::load checks which node it is
  }
  if (std::memcmp(typeId, kLbLogicalTemporal1TypeId.data(), 16) == 0 ||
      std::memcmp(typeId, kLbLogicalTemporal2TypeId.data(), 16) == 0 ||
      std::memcmp(typeId, kLbLogicalTemporal3TypeId.data(), 16) == 0 ||
      std::memcmp(typeId, kLbLogicalTemporal4TypeId.data(), 16) == 0) return configuration <= 1;
  if (std::memcmp(typeId, kLbLogicalTemporal5TypeId.data(), 16) == 0) return configuration == 0;
  return false;
}

inline auto logicalIsCompare(const std::uint8_t *data, std::size_t recordsOffset,
                             std::uint16_t count, std::uint32_t nodeIndex) noexcept -> bool {
  for (auto index = 0u; index < count; ++index) {
    auto record = data + recordsOffset + std::size_t{index} * kLbLogicalInstructionRecordSize;
    if (read32(record) == nodeIndex) {
      return std::memcmp(record + 4, kLbLogicalCompareTypeId.data(), 16) == 0;
    }
  }
  return false;
}

inline auto validLogicalEventMetadata(
    const ProgramLayout &layout, std::size_t size, std::size_t offset,
    std::size_t &metadataEnd,
    std::size_t &instructionRecordsOffset, std::size_t &signalRoutesOffset,
    std::uint16_t &logicalInstructionCount, std::uint32_t &signalRouteCount,
    std::size_t &logicalQueueCapacity) noexcept -> bool {
  const auto data = layout.bytes;
  const auto instructionCount = layout.nodeCount;
  if (offset > size || size - offset < kLbLogicalEventHeaderSize ||
      std::memcmp(data + offset, "LFLE", 4) != 0 ||
      read16(data + offset + 4) != 1) {
    return false;
  }
  logicalInstructionCount = read16(data + offset + 6);
  signalRouteCount = read32(data + offset + 8);
  auto declaredSize = read32(data + offset + 12);
  if (declaredSize < kLbLogicalEventHeaderSize || declaredSize > size - offset ||
      signalRouteCount > kLbMaxSignalRoutes ||
      std::size_t{logicalInstructionCount} >
          (declaredSize - kLbLogicalEventHeaderSize) /
              kLbLogicalInstructionRecordSize) {
    return false;
  }
  auto routesBytesOffset =
      kLbLogicalEventHeaderSize +
      std::size_t{logicalInstructionCount} * kLbLogicalInstructionRecordSize;
  if (std::size_t{signalRouteCount} >
          (declaredSize - routesBytesOffset) / kLbLogicalSignalRouteRecordSize ||
      routesBytesOffset +
              std::size_t{signalRouteCount} * kLbLogicalSignalRouteRecordSize !=
          declaredSize) {
    return false;
  }
  metadataEnd = offset + declaredSize;
  instructionRecordsOffset = offset + kLbLogicalEventHeaderSize;
  signalRoutesOffset =
      instructionRecordsOffset +
      std::size_t{logicalInstructionCount} * kLbLogicalInstructionRecordSize;

  auto signalInputCounts = std::array<std::uint8_t, kLbMaxNodes>{};
  signalInputCounts.fill(0xff);
  auto observedLogicalInstructions = std::uint16_t{0};
  for (auto index = std::uint32_t{0}; index < instructionCount; ++index) {
    observedLogicalInstructions +=
        layoutNode(layout, index).kind == NodeKind::Logical ? 1 : 0;
  }
  if (observedLogicalInstructions != logicalInstructionCount) {
    return false;
  }

  for (auto index = 0u; index < logicalInstructionCount; ++index) {
    auto record = data + instructionRecordsOffset +
                  std::size_t{index} * kLbLogicalInstructionRecordSize;
    auto nodeIndex = read32(record);
    auto abiVersion = read32(record + 20);
    auto configuration = read32(record + 24);
    if (nodeIndex >= instructionCount || signalInputCounts[nodeIndex] != 0xff) {
      return false;
    }
    auto current = layoutNode(layout, nodeIndex);
    if (current.kind != NodeKind::Logical || current.branchCount != record[31] ||
        vmTypeWords(layoutFirstValue(layout, nodeIndex).type) != record[30] ||
        record[28] > kLbCustomMaxPorts || record[29] > kLbCustomMaxPorts ||
        record[30] < 1 || record[30] > 4 || record[31] > kLbCustomMaxPorts) {
      return false;
    }
    auto registeredType = false;
    auto descriptor =
        findLogicalDescriptor(record + 4, abiVersion, registeredType);
    auto expectedParameterCount =
        std::memcmp(record + 4, kLbLogicalCompareTypeId.data(), 16) == 0 ||
                std::memcmp(record + 4, kLbLogicalQualityBranchTypeId.data(),
                            16) == 0
            ? 2
        : std::memcmp(record + 4, kLbLogicalOrTypeId.data(), 16) == 0 ||
                std::memcmp(record + 4, kLbLogicalLoopClockTypeId.data(), 16) ==
                    0 ||
                std::memcmp(record + 4, kLbLogicalTemporal5TypeId.data(), 16) == 0 ||
                std::memcmp(record + 4, kLbLogicalEmissionBurstTypeId.data(), 16) == 0 ||
                std::memcmp(record + 4, kLbLogicalVariableValueTypeId.data(), 16) == 0 ||
                std::memcmp(record + 4, kLbLogicalVariableSetTypeId.data(), 16) == 0 ||
                std::memcmp(record + 4, kLbLogicalSignalCaptureTypeId.data(),
                            16) == 0
            ? 0
        : std::memcmp(record + 4, kLbLogicalTemporal1TypeId.data(), 16) == 0 ||
                std::memcmp(record + 4, kLbLogicalTemporal2TypeId.data(), 16) == 0 ||
                std::memcmp(record + 4, kLbLogicalTemporal3TypeId.data(), 16) == 0 ||
                std::memcmp(record + 4, kLbLogicalTemporal4TypeId.data(), 16) == 0 ||
                std::memcmp(record + 4, kLbLogicalAndTypeId.data(), 16) == 0 ||
                std::memcmp(record + 4, kLbLogicalSignalToNumberTypeId.data(),
                            16) == 0
            ? 1
            : 0xff;
    if (descriptor == nullptr || !validLogicalDescriptor(*descriptor) ||
        descriptor->inputCount != record[28] ||
        descriptor->parameterCount != expectedParameterCount ||
        descriptor->signalInputCount != record[29] ||
        descriptor->outputWidth != record[30] ||
        descriptor->signalBranchCount != record[31] ||
        !validLogicalConfiguration(record + 4, configuration)) {
      return false;
    }
    auto emptyId = true;
    for (auto byte = 0u; byte < 16; ++byte) {
      emptyId = emptyId && record[4 + byte] == 0;
    }
    if (emptyId) {
      return false;
    }
    signalInputCounts[nodeIndex] = record[29];
    for (auto prior = 0u; prior < index; ++prior) {
      if (read32(data + instructionRecordsOffset +
                 std::size_t{prior} * kLbLogicalInstructionRecordSize) ==
          nodeIndex) {
        return false;
      }
    }
  }

  auto previousSource = std::uint32_t{0};
  auto previousBranch = std::uint8_t{0};
  auto hasPrevious = false;
  for (auto index = 0u; index < signalRouteCount; ++index) {
    auto record = data + signalRoutesOffset +
                  std::size_t{index} * kLbLogicalSignalRouteRecordSize;
    auto sourceIndex = read32(record);
    auto branch = record[4];
    auto inputSlot = record[5];
    auto targetIndex = read32(record + 8);
    if (read16(record + 6) != 0 || sourceIndex >= instructionCount ||
        targetIndex >= instructionCount || targetIndex <= sourceIndex) {
      return false;
    }
    auto source = layoutNode(layout, sourceIndex);
    auto target = layoutNode(layout, targetIndex);
    if (!isSignalNode(source.kind) || branch >= source.branchCount ||
        !isSignalNode(target.kind)) {
      return false;
    }
    if (target.kind == NodeKind::Logical) {
      if (signalInputCounts[targetIndex] == 0xff ||
          inputSlot >= signalInputCounts[targetIndex]) {
        return false;
      }
    } else if (inputSlot != 0) {
      return false;
    }
    if (hasPrevious &&
        (sourceIndex < previousSource ||
         (sourceIndex == previousSource && branch < previousBranch))) {
      return false;
    }
    previousSource = sourceIndex;
    previousBranch = branch;
    hasPrevious = true;
  }
  auto eventCounts = std::array<std::uint64_t, kLbMaxNodes>{};
  auto maximumManualEvents = std::uint64_t{0};
  auto generatedEvents = std::uint64_t{0};
  auto routeCursor = std::size_t{signalRouteCount};
  for (auto sourceIndex = instructionCount; sourceIndex > 0; --sourceIndex) {
    auto nodeIndex = sourceIndex - 1;
    auto source = layoutNode(layout, nodeIndex);
    if (!isSignalNode(source.kind)) {
      continue;
    }
    auto branchCount = source.branchCount;
    auto maximumBranchEvents = std::uint64_t{0};
    auto allBranchEvents = std::uint64_t{0};
    auto branchEventCounts = std::array<std::uint64_t, kLbCustomMaxBranches>{};
    while (routeCursor != 0) {
      auto route = data + signalRoutesOffset +
                   (routeCursor - 1) * kLbLogicalSignalRouteRecordSize;
      auto routeSource = read32(route);
      if (routeSource < nodeIndex) {
        break;
      }
      if (routeSource != nodeIndex) {
        return false;
      }
      auto branch = route[4];
      auto targetIndex = read32(route + 8);
      if (branch >= branchCount ||
          eventCounts[targetIndex] >
              kLbMaxLogicalQueueEvents - branchEventCounts[branch]) {
        return false;
      }
      branchEventCounts[branch] += eventCounts[targetIndex];
      --routeCursor;
    }
    for (auto branch = 0u; branch < branchCount; ++branch) {
      auto branchEvents = branchEventCounts[branch];
      maximumBranchEvents = std::max(maximumBranchEvents, branchEvents);
      if (branchEvents > kLbMaxLogicalQueueEvents - allBranchEvents) {
        return false;
      }
      allBranchEvents += branchEvents;
    }
    auto childEvents =
        source.kind == NodeKind::CustomSignal ? maximumBranchEvents : allBranchEvents;
    if (childEvents >= kLbMaxLogicalQueueEvents) {
      return false;
    }
    eventCounts[nodeIndex] = childEvents + 1;
    if (source.kind == NodeKind::CustomSignal) {
      maximumManualEvents =
          std::max(maximumManualEvents, eventCounts[nodeIndex]);
    }
    if (source.kind == NodeKind::Logical &&
        logicalIsCompare(data, instructionRecordsOffset, logicalInstructionCount, nodeIndex)) {
      generatedEvents += allBranchEvents;
    }
    if (generatedEvents > kLbMaxLogicalQueueEvents) {
      return false;
    }
  }
  if (routeCursor != 0) {
    return false;
  }
  auto requiredQueueCapacity = std::max(maximumManualEvents, generatedEvents);
  if (requiredQueueCapacity == 0) {
    requiredQueueCapacity = 1;
  }
  if (requiredQueueCapacity > kLbMaxLogicalQueueEvents) {
    return false;
  }
  logicalQueueCapacity = static_cast<std::size_t>(requiredQueueCapacity);
  return true;
}
} // namespace liberafx::vfx_runtime_detail
