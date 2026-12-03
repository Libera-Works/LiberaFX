#include "liberafx/LbSpawnablePackage.h"
#include "liberafx/LbCpuParticles.h"
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"
#include "liberafx/internal/LbCpuRibbonParticleProfileInternal.h"
#include "liberafx/internal/LbCpuSpriteTopologyPackageInternal.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

namespace liberafx {
namespace spawnable_package_detail {
constexpr auto headerSize = std::size_t{24};
constexpr auto maximumPackageBytes = std::size_t{512} * 1024 * 1024;
constexpr auto maximumBlobBytes = std::size_t{256} * 1024 * 1024;
constexpr auto maximumItems = std::uint32_t{100000};

auto validUtf8(const std::uint8_t* bytes, std::size_t length) noexcept -> bool
{
    auto index = std::size_t{};
    while (index < length) {
        const auto first = bytes[index++];
        if (first <= 0x7f) continue;
        if (first >= 0xc2 && first <= 0xdf) {
            if (index >= length || (bytes[index++] & 0xc0) != 0x80) return false;
            continue;
        }
        if (first >= 0xe0 && first <= 0xef) {
            if (length - index < 2) return false;
            const auto second = bytes[index++];
            const auto third = bytes[index++];
            if ((third & 0xc0) != 0x80 ||
                (first == 0xe0 ? second < 0xa0 || second > 0xbf :
                 first == 0xed ? second < 0x80 || second > 0x9f :
                     (second & 0xc0) != 0x80))
                return false;
            continue;
        }
        if (first >= 0xf0 && first <= 0xf4) {
            if (length - index < 3) return false;
            const auto second = bytes[index++];
            const auto third = bytes[index++];
            const auto fourth = bytes[index++];
            if ((third & 0xc0) != 0x80 || (fourth & 0xc0) != 0x80 ||
                (first == 0xf0 ? second < 0x90 || second > 0xbf :
                 first == 0xf4 ? second < 0x80 || second > 0x8f :
                     (second & 0xc0) != 0x80))
                return false;
            continue;
        }
        return false;
    }
    return true;
}

class Reader final {
public:
    Reader(const std::uint8_t* bytes, std::size_t size) noexcept : bytes_(bytes), size_(size) {}

    auto remaining() const noexcept -> std::size_t { return size_ - offset_; }

    auto readU8(std::uint8_t& out) noexcept -> bool
    {
        if (remaining() < 1) return false;
        out = bytes_[offset_++];
        return true;
    }

    auto readU16(std::uint16_t& out) noexcept -> bool
    {
        if (remaining() < 2) return false;
        out = static_cast<std::uint16_t>(bytes_[offset_]) |
            static_cast<std::uint16_t>(bytes_[offset_ + 1] << 8);
        offset_ += 2;
        return true;
    }

    auto readU32(std::uint32_t& out) noexcept -> bool
    {
        if (remaining() < 4) return false;
        out = std::uint32_t{bytes_[offset_]} |
            (std::uint32_t{bytes_[offset_ + 1]} << 8) |
            (std::uint32_t{bytes_[offset_ + 2]} << 16) |
            (std::uint32_t{bytes_[offset_ + 3]} << 24);
        offset_ += 4;
        return true;
    }

    auto readI32(std::int32_t& out) noexcept -> bool
    {
        auto value = std::uint32_t{};
        if (!readU32(value)) return false;
        std::memcpy(&out, &value, sizeof(out));
        return true;
    }

    auto readU64(std::uint64_t& out) noexcept -> bool
    {
        if (remaining() < 8) return false;
        out = 0;
        for (auto index = 0u; index < 8; ++index)
            out |= std::uint64_t{bytes_[offset_ + index]} << (index * 8);
        offset_ += 8;
        return true;
    }

    auto readBoolean(bool& out) noexcept -> bool
    {
        auto value = std::uint8_t{};
        if (!readU8(value) || value > 1) return false;
        out = value != 0;
        return true;
    }

    auto readGuid(std::array<std::uint8_t, 16>& out) noexcept -> bool
    {
        if (remaining() < out.size()) return false;
        std::memcpy(out.data(), bytes_ + offset_, out.size());
        offset_ += out.size();
        return true;
    }

    auto readOptionalGuid(std::optional<std::array<std::uint8_t, 16>>& out) noexcept -> bool
    {
        auto present = false;
        if (!readBoolean(present)) return false;
        if (!present) {
            out.reset();
            return true;
        }
        auto value = std::array<std::uint8_t, 16>{};
        if (!readGuid(value)) return false;
        out = value;
        return true;
    }

    auto readCount(std::uint32_t& out) noexcept -> bool
    {
        return readU32(out) && out <= maximumItems;
    }

    auto readBlob(std::vector<std::uint8_t>& out, std::size_t limit = maximumBlobBytes) -> bool
    {
        auto length = std::uint32_t{};
        if (!readU32(length) || length > limit || length > remaining()) return false;
        out.assign(bytes_ + offset_, bytes_ + offset_ + length);
        offset_ += length;
        return true;
    }

    auto readString(std::string& out) -> bool
    {
        auto blob = std::vector<std::uint8_t>{};
        if (!readBlob(blob) || !validUtf8(blob.data(), blob.size())) return false;
        if (blob.empty()) out.clear();
        else out.assign(reinterpret_cast<const char*>(blob.data()), blob.size());
        return true;
    }

    auto readShortString(std::string& out, std::uint32_t maximum) -> bool
    {
        auto length = std::uint32_t{};
        if (!readU32(length) || !length || length > maximum || length > remaining() ||
            !validUtf8(bytes_ + offset_, length) ||
            std::memchr(bytes_ + offset_, 0, length))
            return false;
        out.assign(reinterpret_cast<const char*>(bytes_ + offset_), length);
        offset_ += length;
        return true;
    }

private:
    const std::uint8_t* bytes_ = nullptr;
    std::size_t size_ = 0;
    std::size_t offset_ = 0;
};

auto readCapture(Reader& reader, SpawnablePackageCapture& out) -> bool
{
    auto width = std::int32_t{};
    auto hasSourceContainer = std::optional<std::array<std::uint8_t, 16>>{};
    auto component = std::int32_t{};
    if (!reader.readGuid(out.targetNodeId) || !reader.readI32(width) ||
        width < 1 || width > 4 || !reader.readOptionalGuid(hasSourceContainer) ||
        !reader.readGuid(out.sourceNodeId) || !reader.readI32(component) ||
        component < 0 || component > 3 || component + width > 4)
        return false;
    out.width = static_cast<std::uint32_t>(width);
    out.sourceContainerId = hasSourceContainer;
    out.sourceComponent = static_cast<std::uint32_t>(component);
    return true;
}

template<class T, class ReadItem>
auto readList(Reader& reader, std::vector<T>& out, ReadItem readItem) -> bool
{
    auto count = std::uint32_t{};
    if (!reader.readCount(count)) return false;
    out.resize(count);
    for (auto& item : out)
        if (!readItem(item)) return false;
    return true;
}

template<class T, class ReadItem>
auto readOptionalList(Reader& reader, std::optional<std::vector<T>>& out, ReadItem readItem) -> bool
{
    auto present = false;
    if (!reader.readBoolean(present)) return false;
    if (!present) {
        out.reset();
        return true;
    }
    auto items = std::vector<T>{};
    if (!readList(reader, items, readItem)) return false;
    out = std::move(items);
    return true;
}

auto readTemplate(Reader& reader, SpawnablePackageTemplate& out) -> bool
{
    if (!reader.readGuid(out.containerId) || !reader.readGuid(out.signalTypeId) ||
        !reader.readBlob(out.bytecode) || !reader.readBlob(out.renderConfiguration) ||
        !reader.readBlob(out.gpuContainersJson) ||
        !validUtf8(out.gpuContainersJson.data(), out.gpuContainersJson.size()))
        return false;
    if (!readList(reader, out.inputs, [&](SpawnablePackageInput& input) {
        auto width = std::int32_t{};
        if (!reader.readString(input.portId) || !reader.readGuid(input.templateNodeId) ||
            !reader.readString(input.portType) || !reader.readI32(width) || width < 1 || width > 4 ||
            !reader.readBoolean(input.isColor) || !reader.readBoolean(input.isLive))
            return false;
        input.width = static_cast<std::uint32_t>(width);
        return true;
    }))
        return false;
    if (!readOptionalList(reader, out.outputs, [&](SpawnablePackageOutput& output) {
        return reader.readString(output.portId) && reader.readGuid(output.templateNodeId) &&
            reader.readString(output.portType);
    }) ||
        !readOptionalList(reader, out.liveInputs, [&](SpawnablePackageCapture& capture) {
            return readCapture(reader, capture);
        }) ||
        !readOptionalList(reader, out.capturedInputs, [&](SpawnablePackageCapture& capture) {
            return readCapture(reader, capture);
        }) ||
        !readOptionalList(reader, out.signalInputs, [&](SpawnablePackageSignalPort& signal) {
            return reader.readString(signal.portId) && reader.readGuid(signal.templateNodeId) &&
                reader.readGuid(signal.proxyNodeId);
        }) ||
        !readOptionalList(reader, out.signalOutputs, [&](SpawnablePackageSignalPort& signal) {
            return reader.readString(signal.portId) && reader.readGuid(signal.templateNodeId) &&
                reader.readGuid(signal.proxyNodeId);
        }))
        return false;

    auto hasLifecycle = false;
    if (!reader.readBoolean(hasLifecycle)) return false;
    if (hasLifecycle) {
        auto lifecycle = SpawnablePackageLifecycle{};
        if (!reader.readOptionalGuid(lifecycle.onStartNodeId) ||
            !reader.readOptionalGuid(lifecycle.lifeNodeId) ||
            !reader.readOptionalGuid(lifecycle.ownerDestroyNodeId))
            return false;
        out.lifecycle = std::move(lifecycle);
    }
    return true;
}
}

using namespace spawnable_package_detail;

auto loadSpawnablePackage(const std::uint8_t* bytes, std::size_t byteCount,
    SpawnablePackage& out) noexcept -> Result
{
    if (!bytes) return Result::InvalidArgument;
    if (byteCount < headerSize || byteCount > maximumPackageBytes)
        return Result::InvalidBinary;
    auto reader = Reader(bytes, byteCount);
    auto signature = std::uint32_t{};
    auto formatVersion = std::uint16_t{};
    auto encodedHeaderSize = std::uint16_t{};
    auto totalLength = std::uint64_t{};
    auto packageVersion = std::uint32_t{};
    auto reserved = std::uint32_t{};
    if (!reader.readU32(signature) || signature != 0x5058464c)
        return Result::InvalidBinary;
    if (!reader.readU16(formatVersion) || !reader.readU16(encodedHeaderSize) ||
        !reader.readU64(totalLength) || !reader.readU32(packageVersion) ||
        !reader.readU32(reserved) || encodedHeaderSize != headerSize ||
        totalLength != byteCount || reserved != 0)
        return Result::InvalidBinary;
    if ((formatVersion != 5 && formatVersion != 6 && formatVersion != 8 && formatVersion != 9) || packageVersion != 13)
        return Result::UnsupportedBinary;

    try {
        auto package = SpawnablePackage{};
        package.packageVersion = packageVersion;
        if (!reader.readBoolean(package.autoDestroyWhenIdle) ||
            !reader.readBoolean(package.hasDeferredSignals) ||
            !reader.readBoolean(package.hasChildDeferredSignals) ||
            !reader.readOptionalGuid(package.onStartNodeId) ||
            !reader.readOptionalGuid(package.onDestroyNodeId))
            return Result::InvalidBinary;

        if (!readList(reader, package.gameIoPorts, [&](SpawnablePackageGameIoPort& port) {
            auto kind = std::uint8_t{};
            auto width = std::int32_t{};
            if (!reader.readGuid(port.nodeId) || !reader.readString(port.name) ||
                !reader.readU8(kind) || kind > 4 || !reader.readI32(width) ||
                width < 0 || width > 16 || !reader.readBoolean(port.isColor))
                return false;
            port.kind = kind;
            port.width = static_cast<std::uint32_t>(width);
            auto runtimeCount = std::int32_t{};
            if (!reader.readI32(runtimeCount) || runtimeCount < -1 ||
                runtimeCount > static_cast<std::int32_t>(maximumItems))
                return false;
            if (runtimeCount < 0) return true;
            auto runtimeIds = std::vector<std::array<std::uint8_t, 16>>(
                static_cast<std::size_t>(runtimeCount));
            for (auto& nodeId : runtimeIds)
                if (!reader.readGuid(nodeId)) return false;
            port.runtimeNodeIds = std::move(runtimeIds);
            return true;
        }))
            return Result::InvalidBinary;

        if (!reader.readBlob(package.parentBytecode) ||
            !readList(reader, package.templates, [&](SpawnablePackageTemplate& item) {
                return readTemplate(reader, item);
            }) ||
            !readList(reader, package.destroyRoutes, [&](SpawnablePackageDestroyRoute& route) {
                return reader.readGuid(route.sourceContainerId) &&
                    reader.readGuid(route.targetContainerId) &&
                    reader.readOptionalGuid(route.delayNodeId) &&
                    readList(reader, route.captures, [&](SpawnablePackageCapture& capture) {
                        return readCapture(reader, capture);
                    });
            }) ||
            !readList(reader, package.signalRoutes, [&](SpawnablePackageSignalRoute& route) {
                return reader.readGuid(route.sourceContainerId) &&
                    reader.readGuid(route.sourceNodeId) &&
                    reader.readGuid(route.targetNodeId);
            }))
            return Result::InvalidBinary;
        if (!reader.readBlob(package.rootRenderConfiguration) ||
            !reader.readBlob(package.rootGpuContainersJson) ||
            !validUtf8(package.rootGpuContainersJson.data(), package.rootGpuContainersJson.size()) ||
            !reader.readBlob(package.rootGpuProgramsJson) ||
            !validUtf8(package.rootGpuProgramsJson.data(), package.rootGpuProgramsJson.size()))
        {
            return Result::InvalidBinary;
        }
        for (auto& item : package.templates)
        {
            if (!reader.readBlob(item.gpuProgramsJson) ||
                !validUtf8(item.gpuProgramsJson.data(), item.gpuProgramsJson.size()))
            {
                return Result::InvalidBinary;
            }
        }
        if (!reader.readBlob(package.cpuPrograms))
        {
            return Result::InvalidBinary;
        }
        for (auto& item : package.templates)
        {
            if (!reader.readOptionalGuid(item.parentContainerId) || !reader.readBlob(item.cpuPrograms))
            {
                return Result::InvalidBinary;
            }
        }
        if (formatVersion == 6 || formatVersion == 8 || formatVersion == 9)
        {
            if (!reader.readBoolean(package.dynamicEmissionKeepAlive))
                return Result::InvalidBinary;
            auto anyDynamic = package.dynamicEmissionKeepAlive;
            for (auto& item : package.templates)
            {
                if (!reader.readBoolean(item.dynamicEmissionKeepAlive))
                    return Result::InvalidBinary;
                anyDynamic = anyDynamic || item.dynamicEmissionKeepAlive;
            }
            if (formatVersion == 6 && !anyDynamic) return Result::InvalidBinary;
        }
        if (formatVersion == 8 || formatVersion == 9)
        {
            const auto readDouble = [&](double& value) {
                auto bits = std::uint64_t{};
                if (!reader.readU64(bits)) return false;
                std::memcpy(&value, &bits, sizeof(value));
                return std::isfinite(value);
            };
            if (!readList(reader, package.ribbonEntries, [&](SpawnablePackageRibbonEntry& entry) {
                if (!reader.readGuid(entry.topologyId) ||
                    !reader.readGuid(entry.systemId) ||
                    !reader.readGuid(entry.rendererId) ||
                    !reader.readGuid(entry.templateContainerId) ||
                    !reader.readU8(entry.kind) || entry.kind > 4 ||
                    !reader.readU8(entry.ribbonMode) || entry.ribbonMode > 1 ||
                    !readDouble(entry.widthScale) || entry.widthScale < 0.0 || entry.widthScale > 10000.0 ||
                    !reader.readU32(entry.trailMaxParticles) ||
                    !reader.readU32(entry.trailMaxPoints) ||
                    !readDouble(entry.trailMinDistance) ||
                    !reader.readBoolean(entry.waveEnabled) ||
                    !readDouble(entry.waveAmplitude) ||
                    !readDouble(entry.waveDistanceCycles) ||
                    !readDouble(entry.waveCyclesPerSecond) ||
                    !readDouble(entry.wavePhaseCycles))
                    return false;
                if (!readList(reader, entry.profileKeys, [&](SpawnablePackageRibbonProfileKey& key) {
                    return readDouble(key.distance) && readDouble(key.value) &&
                        readDouble(key.inSlope) && readDouble(key.outSlope) &&
                        readDouble(key.inWeight) && readDouble(key.outWeight) &&
                        reader.readU32(key.interpolation) && key.interpolation <= 2;
                }))
                    return false;
                if (!reader.readGuid(entry.materialResourceId) ||
                    !reader.readString(entry.materialBinding) ||
                    entry.materialBinding.size() > 2048)
                    return false;
                if (formatVersion >= 9)
                {
                    if (!reader.readU8(entry.uvMode) || entry.uvMode > 3 ||
                        !readDouble(entry.uvTileLength) || entry.uvTileLength <= 0.0 ||
                        !readDouble(entry.uvHeadLength) || entry.uvHeadLength < 0.0 ||
                        !readDouble(entry.uvHeadEnd) || entry.uvHeadEnd < 0.0 || entry.uvHeadEnd > 1.0 ||
                        !readDouble(entry.uvTailLength) || entry.uvTailLength < 0.0 ||
                        !readDouble(entry.uvTailStart) || entry.uvTailStart < 0.0 || entry.uvTailStart > 1.0 ||
                        entry.uvHeadEnd > entry.uvTailStart ||
                        !reader.readBoolean(entry.curveEnabled) ||
                        !reader.readU32(entry.curveSubdivisions) ||
                        entry.curveSubdivisions < 1 || entry.curveSubdivisions > 16)
                        return false;
                }
                return true;
            }))
                return Result::InvalidBinary;
        }
        if (reader.remaining() != 0)
        {
            return Result::InvalidBinary;
        }
        {
            for (auto index = std::size_t{}; index < package.templates.size(); ++index)
            {
                for (auto previous = std::size_t{}; previous < index; ++previous)
                {
                    if (package.templates[index].containerId ==
                        package.templates[previous].containerId)
                    {
                        return Result::InvalidBinary;
                    }
                }
            }
            for (auto index = std::size_t{}; index < package.templates.size(); ++index)
            {
                auto cursor = index;
                auto depth = std::uint8_t{1};
                auto visited = std::vector<bool>(package.templates.size(), false);
                visited[cursor] = true;
                while (package.templates[cursor].parentContainerId)
                {
                    const auto parentId =
                        *package.templates[cursor].parentContainerId;
                    auto parent = std::size_t{};
                    while (parent < package.templates.size() &&
                           package.templates[parent].containerId != parentId)
                    {
                        ++parent;
                    }
                    if (parent == package.templates.size() || visited[parent])
                    {
                        return Result::InvalidBinary;
                    }
                    visited[parent] = true;
                    ++depth;
                    if (depth > 12)
                    {
                        return Result::InvalidBinary;
                    }
                    cursor = parent;
                }
            }
        }
        out = std::move(package);
        return Result::Ok;
    } catch (const std::bad_alloc&) {
        return Result::InsufficientWork;
    }
}

namespace topology::internal {
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);

auto parseCpuSpriteTopologyPackage(const std::uint8_t* bytes, std::size_t byteCount,
    SpawnablePackage& outPackage, CpuSpriteTopologyDescriptor& outDescriptor) noexcept -> Result
{
    if (!bytes)
    {
        return Result::InvalidArgument;
    }
    if (byteCount < headerSize || byteCount > maximumPackageBytes)
    {
        return Result::InvalidBinary;
    }
    try
    {
        auto reader = Reader(bytes, byteCount);
        auto magic = std::uint32_t{}, metadata = std::uint32_t{}, reserved = std::uint32_t{};
        auto version = std::uint16_t{}, header = std::uint16_t{};
        auto length = std::uint64_t{};
        if (!reader.readU32(magic) || magic != 0x5058464c ||
            !reader.readU16(version) || !reader.readU16(header) || header != headerSize ||
            !reader.readU64(length) || length != byteCount ||
            !reader.readU32(metadata) || !reader.readU32(reserved) || reserved)
        {
            return Result::InvalidBinary;
        }
        if (version != 16 || metadata != 1)
        {
            return Result::UnsupportedBinary;
        }
        auto base = std::vector<std::uint8_t>{};
        auto section = std::vector<std::uint8_t>{};
        if (!reader.readBlob(base) || base.empty() || !reader.readBlob(section, 108) ||
            (section.size() != 60 && section.size() != 108) || reader.remaining())
        {
            return Result::InvalidBinary;
        }
        auto descriptor = CpuSpriteTopologyDescriptor{};
        auto descriptorReader = Reader(section.data(), section.size());
        auto sectionMagic = std::uint32_t{}, relation = std::uint32_t{};
        auto schema = std::uint16_t{}, sectionReserved = std::uint16_t{}, tailReserved = std::uint16_t{};
        auto source = std::uint8_t{}, destination = std::uint8_t{}, direction = std::uint8_t{};
        auto aggregate = std::uint8_t{}, empty = std::uint8_t{}, self = std::uint8_t{};
        auto budget = std::uint64_t{};
        if (!descriptorReader.readU32(sectionMagic) || sectionMagic != 0x4153464c ||
            !descriptorReader.readU16(schema) ||
            !((schema == 1 && section.size() == 60) ||
              (schema == 2 && section.size() == 108)) ||
            !descriptorReader.readU16(sectionReserved) || sectionReserved ||
            !descriptorReader.readGuid(descriptor.systemId) ||
            !descriptorReader.readGuid(descriptor.rendererId) ||
            !descriptorReader.readU32(relation) ||
            !descriptorReader.readU8(source) || !descriptorReader.readU8(destination) ||
            !descriptorReader.readU8(direction) || !descriptorReader.readU8(aggregate) ||
            !descriptorReader.readU8(empty) || !descriptorReader.readU8(self) ||
            !descriptorReader.readU16(tailReserved) || tailReserved ||
            !descriptorReader.readU64(budget))
        {
            return Result::InvalidBinary;
        }
        descriptor.schemaVersion = schema;
        if (schema == 2 &&
            (!descriptorReader.readGuid(descriptor.projectId) ||
             !descriptorReader.readGuid(descriptor.textureResourceId) ||
             !descriptorReader.readGuid(descriptor.materialResourceId)))
        {
            return Result::InvalidBinary;
        }
        if (descriptorReader.remaining())
        {
            return Result::InvalidBinary;
        }
        const auto nonzero = [](const auto& id) {
            return std::any_of(id.begin(), id.end(), [](auto value) { return value != 0; });
        };
        if (!nonzero(descriptor.systemId) || !nonzero(descriptor.rendererId) ||
            relation != 1 || source != 1 || destination != 1 || direction > 2 ||
            aggregate > 3 || empty > 2 || self > 1 || budget == 0 ||
            budget > cpuTopologyAlphaMaxBudget ||
            (schema == 2 && (!nonzero(descriptor.projectId) ||
                !nonzero(descriptor.textureResourceId) || !nonzero(descriptor.materialResourceId) ||
                descriptor.textureResourceId == descriptor.materialResourceId)))
        {
            return Result::UnsupportedBinary;
        }
        descriptor.operation = {CpuTopologyScalarSource::ParticleAlpha, CpuTopologyScalarDestination::SpriteAlpha,
            static_cast<Direction>(direction), static_cast<Aggregate>(aggregate),
            static_cast<EmptyNeighbors>(empty), relation, static_cast<std::size_t>(budget),
            self ? CpuTopologySelf::Include : CpuTopologySelf::Exclude};
        auto package = SpawnablePackage{};
        auto result = loadSpawnablePackage(base.data(), base.size(), package);
        if (result != Result::Ok)
        {
            return result;
        }
        constexpr auto emptyGpu = "{\"version\":4,\"programs\":[]}";
        const auto equals = [](const auto& value, const char* text) {
            const auto size = std::strlen(text);
            return value.size() == size && std::equal(value.begin(), value.end(), text);
        };
        if (!package.templates.empty() || !package.destroyRoutes.empty() || !package.signalRoutes.empty() ||
            !package.gameIoPorts.empty() || package.onStartNodeId || package.onDestroyNodeId ||
            package.hasDeferredSignals || package.hasChildDeferredSignals ||
            !equals(package.rootGpuContainersJson, "[]") ||
            (!package.rootGpuProgramsJson.empty() && !equals(package.rootGpuProgramsJson, emptyGpu)) ||
            package.cpuPrograms.size() < 28)
        {
            return Result::InvalidBinary;
        }
        auto cpu = Reader(package.cpuPrograms.data(), package.cpuPrograms.size());
        auto cpuVersion = std::uint32_t{}, systems = std::uint32_t{}, capacity = std::uint32_t{};
        auto systemId = std::array<std::uint8_t, 16>{};
        if (!cpu.readU32(cpuVersion) || (cpuVersion != 2 && cpuVersion != 3) ||
            !cpu.readU32(systems) || systems != 1 || !cpu.readGuid(systemId) ||
            systemId != descriptor.systemId || !cpu.readU32(capacity) || capacity == 0 || capacity > 256)
        {
            return Result::InvalidBinary;
        }
        // A system warmup performs multiple simulation steps inside one Host
        // advance. This private profile budgets a single bounded journal per
        // advance and does not admit warmup; reject it before constructing a
        // playback owner instead of losing lifecycle history on overflow.
        auto seed = std::uint32_t{}, queueCapacity = std::uint32_t{}, burst = std::uint32_t{};
        auto rateBits = std::uint64_t{}, warmupBits = std::uint64_t{};
        if (!cpu.readU32(seed) || !cpu.readU32(queueCapacity) || !cpu.readU64(rateBits) ||
            !cpu.readU32(burst) || !cpu.readU64(warmupBits))
        {
            return Result::InvalidBinary;
        }
        if ((warmupBits & std::uint64_t{0x7fffffffffffffffULL}) != 0)
        {
            return Result::UnsupportedBinary;
        }
        auto world = std::unique_ptr<CpuParticleWorld>{};
        result = CpuParticleWorld::create(package.cpuPrograms.data(), package.cpuPrograms.size(), nullptr, 0, world);
        if (result != Result::Ok)
        {
            return result;
        }
        if (!world || world->systemCount() != 1 || world->reservedCapacity() != capacity ||
            world->systemIdAt(0, systemId.data()) != Result::Ok || systemId != descriptor.systemId)
        {
            return Result::InvalidBinary;
        }
        result = validateCpuRibbonParticleProfile(*world);
        if (result != Result::Ok)
        {
            return result;
        }
        auto parent = Program{};
        result = Program::load(package.parentBytecode.data(), package.parentBytecode.size(), parent);
        if (result != Result::Ok || parent.nodeCount() != 0 || parent.gameIoPortCount() != 0)
        {
            return Result::InvalidBinary;
        }
        outPackage = std::move(package);
        outDescriptor = descriptor;
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
}

enum class CpuRibbonReaderKind { UnrealMaterial, UnrealArtifact, UnrealDiagnostic, EngineMaterial, EngineDiagnostic };
static auto loadCpuRibbonPrivatePackageImpl(const std::uint8_t* bytes, std::size_t byteCount,
    const char* expectedEngine, const char* expectedBindingFormat,
    const std::uint8_t expectedProjectId[16], SpawnablePackage& outPackage,
    CpuRibbonPackageDescriptor& outDescriptor, CpuRibbonReaderKind readerKind) noexcept -> Result
{
    const auto colorPreview = readerKind == CpuRibbonReaderKind::UnrealDiagnostic;
    const auto engineMaterial = readerKind == CpuRibbonReaderKind::EngineMaterial;
    const auto engineDiagnostic = readerKind == CpuRibbonReaderKind::EngineDiagnostic;
    const auto engineExtended = engineMaterial || engineDiagnostic;
    const auto unrealArtifact = readerKind == CpuRibbonReaderKind::UnrealArtifact;
    if (!bytes || !expectedEngine || !expectedBindingFormat || !expectedProjectId)
        return Result::InvalidArgument;
    if (byteCount < headerSize || byteCount > maximumPackageBytes)
        return Result::InvalidBinary;
    try {
        auto reader = Reader(bytes, byteCount);
        auto signature = std::uint32_t{};
        auto version = std::uint16_t{}, header = std::uint16_t{};
        auto length = std::uint64_t{};
        auto metadata = std::uint32_t{}, reserved = std::uint32_t{};
        if (!reader.readU32(signature) || signature != 0x5058464c ||
            !reader.readU16(version) || !reader.readU16(header) || header != headerSize ||
            !reader.readU64(length) || length != byteCount || !reader.readU32(metadata) ||
            !reader.readU32(reserved) || reserved)
            return Result::InvalidBinary;
        if (version != 7 || metadata != 13) return Result::UnsupportedBinary;
        auto base = std::vector<std::uint8_t>{};
        auto section = std::vector<std::uint8_t>{};
        if (!reader.readBlob(base) || base.empty() || !reader.readBlob(section, unrealArtifact ? 8192 : 4096) ||
            section.empty() || reader.remaining())
            return Result::InvalidBinary;
        auto package = SpawnablePackage{};
        auto status = loadSpawnablePackage(base.data(), base.size(), package);
        if (status != Result::Ok) return status;
        auto descriptorReader = Reader(section.data(), section.size());
        auto descriptor = CpuRibbonPackageDescriptor{};
        auto magic = std::uint32_t{}, policy = std::uint32_t{}, flags = std::uint32_t{};
        auto schema = std::uint16_t{}, sectionReserved = std::uint16_t{};
        auto widthBits = std::uint64_t{};
        if (!descriptorReader.readU32(magic) || magic != 0x4452464c ||
            !descriptorReader.readU16(schema) || !descriptorReader.readU16(sectionReserved) ||
            sectionReserved || !descriptorReader.readU32(policy) || !descriptorReader.readU32(flags) ||
            !descriptorReader.readGuid(descriptor.systemId) ||
            !descriptorReader.readGuid(descriptor.rendererId) ||
            !descriptorReader.readGuid(descriptor.materialResourceId) ||
            !descriptorReader.readGuid(descriptor.projectId) ||
            !descriptorReader.readU32(descriptor.relation) || !descriptorReader.readU64(widthBits) ||
            !descriptorReader.readShortString(descriptor.engine, 32) ||
            !descriptorReader.readShortString(descriptor.bindingFormat, 128) ||
            !descriptorReader.readShortString(descriptor.materialBinding, 512))
            return Result::InvalidBinary;
        const auto childScope = unrealArtifact && schema == 17;
        // Schema 17 selects Trail exactly like the root Trail schemas: by the
        // topology policy (2 = Trail, 1 = Chain), never by a flag bit.
        const auto childTrail = childScope && policy == 2;
        // Root shared Sprite (schema 16) selects Trail by policy and the shape
        // by flag bits exactly like schema 17; the Sprite reads particles, not
        // Ribbon geometry, so every Ribbon shape is allowed with it.
        const auto rootShared = unrealArtifact && schema == 16;
        const auto sharedTrail = rootShared && policy == 2;
        const auto flaggedShape = childScope || rootShared;
        const auto trail = schema == 10 || schema == 11 || (engineMaterial && schema == 13) ||
            (engineDiagnostic && schema == 15) || childTrail || sharedTrail;
        const auto extendedFlags = trail || engineExtended;
        const auto waveEnabled = schema == 8 || schema == 9 || ((extendedFlags || flaggedShape) && (flags & 4u));
        const auto profiled = schema == 6 || schema == 7 || schema == 8 || schema == 9 ||
            ((extendedFlags || flaggedShape) && (flags & 2u));
        if ((engineMaterial ? (schema != 12 && schema != 13) :
            engineDiagnostic ? (schema != 14 && schema != 15) :
            colorPreview ? (schema != 3 && schema != 5 && schema != 7 && schema != 9 && schema != 11) :
            (schema != 1 && schema != 2 && schema != 4 && schema != 6 && schema != 8 && schema != 10 &&
                !(unrealArtifact && (schema == 16 || schema == 17)))) ||
            policy != (trail ? 2u : 1u))
            return Result::UnsupportedBinary;
        // Schema 17 bit 3 selects the same shared Sprite consumer as root
        // schema 16. Both combine with Chain or Trail, Single/Cross, profile
        // and wave.
        const auto childSharedSprite = childScope && (flags & 8u);
        const auto sharedSprite = rootShared || childSharedSprite;
        // Schema 16 flags: bit 0 Cross, bit 1 profile, bit 2 wave (only with a
        // profile). Schema 17 adds bit 3 shared Sprite. Same meaning as the
        // root Trail/engine schemas.
        if (flaggedShape && ((flags & (childScope ? ~15u : ~7u)) || ((flags & 4u) && !(flags & 2u))))
        {
            return Result::InvalidBinary;
        }
        if (!flaggedShape &&
            ((extendedFlags && ((flags & ~7u) || (waveEnabled && !profiled))) ||
             (!extendedFlags && profiled && flags > 1) ||
             (!extendedFlags && !profiled && (section.size() > 1024 || flags != ((schema == 4 || schema == 5) ? 1u : 0u)))))
        {
            return Result::InvalidBinary;
        }
        descriptor.schemaVersion = schema;
        descriptor.mode = (flags & 1u) ? RibbonMode::Cross : RibbonMode::Single;
        if (schema == 1)
        {
            descriptor.materialContract = "cpu-ribbon-translucent-vertex-rgba-uv-v1";
        }
        else if (!descriptorReader.readShortString(descriptor.materialContract, 128))
        {
            return Result::InvalidBinary;
        }
        if (colorPreview && (descriptor.materialContract != "unreal.cpu-pie-vertex-color-diagnostic-v1" ||
            descriptor.engine != "Unreal" || descriptor.bindingFormat != "unreal.object-path"))
        {
            return Result::UnsupportedBinary;
        }
        if ((schema == 4 || schema == 6 || schema == 8 || schema == 10 || schema == 16 || schema == 17) &&
            (descriptor.materialContract != "unreal.cpu-unlit-translucent-rgba-uv0-v1" ||
            descriptor.engine != "Unreal" || descriptor.bindingFormat != "unreal.object-path"))
        {
            return Result::UnsupportedBinary;
        }
        if (engineMaterial)
        {
            const auto unity = descriptor.engine == "Unity" &&
                descriptor.bindingFormat == "unity.asset-guid-local-id.v1" &&
                descriptor.materialContract == "unity.cpu-unlit-translucent-rgba-uv0-v1";
            const auto godot = descriptor.engine == "Godot" &&
                descriptor.bindingFormat == "godot.res-path.v1" &&
                descriptor.materialContract == "godot.cpu-unlit-translucent-rgba-uv0-v1";
            if (!unity && !godot)
            {
                return Result::UnsupportedBinary;
            }
        }
        if (engineDiagnostic)
        {
            const auto unity = descriptor.engine == "Unity" &&
                descriptor.bindingFormat == "unity.asset-guid-local-id.v1" &&
                descriptor.materialContract == "unity.cpu-vertex-color-diagnostic-v1";
            const auto godot = descriptor.engine == "Godot" &&
                descriptor.bindingFormat == "godot.res-path.v1" &&
                descriptor.materialContract == "godot.cpu-vertex-color-diagnostic-v1";
            if (!unity && !godot)
            {
                return Result::UnsupportedBinary;
            }
        }
        if (profiled)
        {
            auto keyCount = std::uint32_t{};
            if (!descriptorReader.readU32(keyCount) || keyCount == 0 || keyCount > cpuRibbonProfileMaxKeys)
            {
                return Result::InvalidBinary;
            }
            descriptor.profileKeys.resize(keyCount);
            const auto readDouble = [&](double& value) {
                auto bits = std::uint64_t{};
                if (!descriptorReader.readU64(bits))
                {
                    return false;
                }
                std::memcpy(&value, &bits, sizeof(value));
                return true;
            };
            for (auto& key : descriptor.profileKeys)
            {
                auto interpolation = std::uint32_t{};
                if (!readDouble(key.distance) || !readDouble(key.value) ||
                    !readDouble(key.inSlope) || !readDouble(key.outSlope) ||
                    !readDouble(key.inWeight) || !readDouble(key.outWeight) ||
                    !descriptorReader.readU32(interpolation) || interpolation > 2)
                {
                    return Result::InvalidBinary;
                }
                key.interpolation = static_cast<RibbonProfileInterpolation>(interpolation);
            }
            auto profileDiagnostic = RibbonProfileDiagnostic{};
            if (validateRibbonProfile({descriptor.profileKeys.data(), descriptor.profileKeys.size()},
                cpuRibbonProfileSampling, profileDiagnostic) != Result::Ok)
            {
                return Result::InvalidBinary;
            }
            if (waveEnabled)
            {
                if (!readDouble(descriptor.wave.amplitude) || !readDouble(descriptor.wave.distanceCycles) ||
                    !readDouble(descriptor.wave.cyclesPerSecond) || !readDouble(descriptor.wave.phaseCycles) ||
                    validateRibbonWidthWave(descriptor.wave) != Result::Ok)
                {
                    return Result::InvalidBinary;
                }
                descriptor.waveEnabled = true;
            }
        }
        if (trail)
        {
            auto distanceBits = std::uint64_t{};
            if (!descriptorReader.readU32(descriptor.trailMaxParticles) ||
                !descriptorReader.readU32(descriptor.trailMaxPoints) ||
                !descriptorReader.readU64(distanceBits))
            {
                return Result::InvalidBinary;
            }
            std::memcpy(&descriptor.trailMinDistance, &distanceBits, sizeof(distanceBits));
            if (descriptor.trailMaxParticles == 0 || descriptor.trailMaxParticles > 64 ||
                descriptor.trailMaxPoints < 2 || descriptor.trailMaxPoints > 4096 ||
                !std::isfinite(descriptor.trailMinDistance) ||
                descriptor.trailMinDistance < 0.0001 || descriptor.trailMinDistance > 10000)
            {
                return Result::InvalidBinary;
            }
            descriptor.trailEnabled = true;
        }
        if (sharedSprite)
        {
            if (!descriptorReader.readGuid(descriptor.spriteRendererId) ||
                !descriptorReader.readShortString(descriptor.spriteScene,
                    static_cast<std::uint32_t>(cpuRibbonSharedSpriteSceneMaxBytes)))
            {
                return Result::InvalidBinary;
            }
            descriptor.sharedSprite = true;
        }
        if (childScope)
        {
            if (!descriptorReader.readGuid(descriptor.templateContainerId))
            {
                return Result::InvalidBinary;
            }
            descriptor.childScope = true;
        }
        if (descriptorReader.remaining()) return Result::InvalidBinary;
        std::memcpy(&descriptor.widthScale, &widthBits, sizeof(widthBits));
        if ((colorPreview && (descriptor.relation != 1 || (!profiled && !trail && descriptor.widthScale != 1.0))) ||
            ((trail || engineExtended) && descriptor.relation != 1))
        {
            return Result::UnsupportedBinary;
        }
        const auto nonzero = [](const auto& id) {
            return std::any_of(id.begin(), id.end(), [](auto value) { return value != 0; });
        };
        if (!nonzero(descriptor.systemId) || !nonzero(descriptor.rendererId) ||
            !nonzero(descriptor.materialResourceId) || !nonzero(descriptor.projectId) ||
            !descriptor.relation || !std::isfinite(descriptor.widthScale) ||
            descriptor.widthScale < 0 || descriptor.widthScale > 10000)
            return Result::InvalidBinary;
        if (childScope &&
            (descriptor.relation != 1 || !nonzero(descriptor.templateContainerId) ||
             descriptor.templateContainerId == descriptor.systemId ||
             descriptor.templateContainerId == descriptor.rendererId))
        {
            return Result::InvalidBinary;
        }
        if (sharedSprite &&
            (descriptor.relation != 1 || !nonzero(descriptor.spriteRendererId) ||
             descriptor.spriteRendererId == descriptor.rendererId ||
             descriptor.spriteRendererId == descriptor.systemId ||
             descriptor.spriteRendererId == descriptor.materialResourceId))
        {
            return Result::InvalidBinary;
        }
        if (descriptor.engine != expectedEngine || descriptor.bindingFormat != expectedBindingFormat ||
            !std::equal(descriptor.projectId.begin(), descriptor.projectId.end(), expectedProjectId))
            return Result::UnsupportedBinary;
        constexpr auto emptyScene = "{\"type\":\"render_config\",\"programSequence\":0,\"nodes\":[]}";
        constexpr auto emptyGpu = "{\"version\":4,\"programs\":[]}";
        const auto equals = [](const auto& value, const char* text) {
            const auto size = std::strlen(text);
            return value.size() == size && std::equal(value.begin(), value.end(), text);
        };
        // Schema 17 keeps the ordinary Spawnable semantics (destroy/signal
        // routes, root On Destroy, child Delay, nested templates) because the
        // Host retires every scope through the same synchronous CPU Ribbon
        // barrier. Game I/O stays excluded from every private Ribbon package.
        const auto rootOnlyViolation = !package.destroyRoutes.empty() || !package.signalRoutes.empty() ||
            package.onDestroyNodeId || package.hasChildDeferredSignals ||
            !package.templates.empty() || package.onStartNodeId || package.hasDeferredSignals;
        if (!package.gameIoPorts.empty() || (!childScope && rootOnlyViolation) ||
            !equals(package.rootRenderConfiguration, emptyScene) ||
            !equals(package.rootGpuContainersJson, "[]") || !equals(package.rootGpuProgramsJson, emptyGpu))
            return Result::InvalidBinary;
        // Schema 17: the only CPU system is in the descriptor's template, at
        // any Spawnable depth; each live instance of it gets its own owner in
        // the consumer. Every other scope must be render- and particle-free so
        // nothing is simulated without being drawn.
        const auto* cpuPrograms = &package.cpuPrograms;
        if (childScope)
        {
            if (package.templates.empty() || !package.cpuPrograms.empty())
            {
                return Result::InvalidBinary;
            }
            const auto* ribbonTemplate = static_cast<const SpawnablePackageTemplate*>(nullptr);
            for (const auto& child : package.templates)
            {
                if (!equals(child.renderConfiguration, emptyScene) || !equals(child.gpuContainersJson, "[]") ||
                    (!child.gpuProgramsJson.empty() && !equals(child.gpuProgramsJson, emptyGpu)))
                {
                    return Result::InvalidBinary;
                }
                // Template named I/O ports are Spawnable signal ports (Host
                // routes them); engine Game I/O exists only at the root.
                if (child.containerId == descriptor.templateContainerId)
                {
                    if (ribbonTemplate)
                    {
                        return Result::InvalidBinary;
                    }
                    ribbonTemplate = &child;
                }
                else if (!child.cpuPrograms.empty())
                {
                    return Result::InvalidBinary;
                }
            }
            if (!ribbonTemplate)
            {
                return Result::InvalidBinary;
            }
            cpuPrograms = &ribbonTemplate->cpuPrograms;
        }
        if (cpuPrograms->size() < 24)
            return Result::InvalidBinary;
        auto cpu = Reader(cpuPrograms->data(), cpuPrograms->size());
        auto cpuVersion = std::uint32_t{}, systems = std::uint32_t{};
        auto systemId = std::array<std::uint8_t, 16>{};
        if (!cpu.readU32(cpuVersion) || (cpuVersion != 2 && cpuVersion != 3) ||
            !cpu.readU32(systems) || systems != 1 || !cpu.readGuid(systemId) ||
            systemId != descriptor.systemId)
            return Result::InvalidBinary;
        auto world = std::unique_ptr<CpuParticleWorld>{};
        status = CpuParticleWorld::create(cpuPrograms->data(), cpuPrograms->size(),
            nullptr, 0, world);
        if (status != Result::Ok) return status;
        if (!world || world->systemCount() != 1 ||
            world->systemIdAt(0, systemId.data()) != Result::Ok || systemId != descriptor.systemId)
            return Result::InvalidBinary;
        // Child scopes may read Capture/Live values of their own instance
        // through stage value inputs; the root profile stays input-free.
        status = childScope ? validateCpuRibbonChildParticleProfile(*world) : validateCpuRibbonParticleProfile(*world);
        if (status != Result::Ok) return status;
        auto parent = Program{};
        status = Program::load(package.parentBytecode.data(), package.parentBytecode.size(), parent);
        if (status != Result::Ok || (!childScope && parent.nodeCount() != 0) || parent.gameIoPortCount() != 0)
            return Result::InvalidBinary;
        outPackage = std::move(package);
        outDescriptor = std::move(descriptor);
        return Result::Ok;
    } catch (const std::bad_alloc&) {
        return Result::InsufficientWork;
    }
}

// Schema 19 scope scene: the canonical C# form
// {"type":"render_config","programSequence":0,"nodes":[] then optionally,
// in this order and at most once each, the GPU binding keys below}. CPU draw
// keys, ordinary draw nodes and non-empty procedural resources are rejected;
// the GPU values themselves are validated by the engine GPU consumer.
static auto mixedGpuSceneValid(const std::vector<std::uint8_t>& scene) noexcept -> bool
{
    constexpr auto prefix = "{\"type\":\"render_config\",\"programSequence\":0,\"nodes\":[]";
    constexpr const char* keys[] = {
        "gpuDrawTransforms", "gpuEmitterTransforms", "gpuEmitterPositions", "gpuBurstTriggers", "gpuSpawnRates",
        "proceduralVersion", "proceduralResources"
    };
    constexpr auto keyCount = sizeof(keys) / sizeof(keys[0]);
    const auto prefixSize = std::strlen(prefix);
    if (scene.size() > 16u * 1024u * 1024u || scene.size() < prefixSize + 1 ||
        !std::equal(prefix, prefix + prefixSize, scene.begin()))
    {
        return false;
    }
    auto position = prefixSize;
    auto nextKey = std::size_t{};
    // Skips one JSON value (no whitespace in the canonical form); returns
    // false on malformed or excessively nested input.
    const auto skipValue = [&]() -> bool {
        auto depth = std::size_t{};
        auto inString = false;
        auto start = position;
        while (position < scene.size())
        {
            const auto c = static_cast<char>(scene[position]);
            if (inString)
            {
                if (c == '\\')
                {
                    position += 2;
                    continue;
                }
                if (c == '"')
                {
                    inString = false;
                }
                ++position;
                if (depth == 0 && !inString)
                {
                    return true;
                }
                continue;
            }
            if (c == '"')
            {
                inString = true;
                ++position;
                continue;
            }
            if (c == '[' || c == '{')
            {
                if (++depth > 64)
                {
                    return false;
                }
                ++position;
                continue;
            }
            if (c == ']' || c == '}')
            {
                if (depth == 0)
                {
                    return position != start;
                }
                --depth;
                ++position;
                if (depth == 0)
                {
                    return true;
                }
                continue;
            }
            if (c == ',' && depth == 0)
            {
                return position != start;
            }
            if (c == ' ' || c == '\n' || c == '\r' || c == '\t' || (c == ':' && depth == 0))
            {
                return false;
            }
            ++position;
        }
        return false;
    };
    while (position < scene.size())
    {
        const auto c = static_cast<char>(scene[position]);
        if (c == '}')
        {
            return position + 1 == scene.size();
        }
        if (c != ',' || position + 1 >= scene.size() || scene[position + 1] != '"')
        {
            return false;
        }
        position += 2;
        auto matched = false;
        while (nextKey < keyCount && !matched)
        {
            const auto key = keys[nextKey++];
            const auto keySize = std::strlen(key);
            if (scene.size() - position > keySize + 1 &&
                std::equal(key, key + keySize, scene.begin() + static_cast<std::ptrdiff_t>(position)) &&
                scene[position + keySize] == '"' && scene[position + keySize + 1] == ':')
            {
                position += keySize + 2;
                matched = true;
                if (nextKey == keyCount)
                {
                    // proceduralResources: absent or exactly [].
                    if (scene.size() - position < 2 || scene[position] != '[' || scene[position + 1] != ']')
                    {
                        return false;
                    }
                    position += 2;
                }
                else if (!skipValue())
                {
                    return false;
                }
            }
        }
        if (!matched)
        {
            return false;
        }
    }
    return false;
}

static auto loadCpuRibbonEffectEntries(const std::uint8_t* bytes, std::size_t byteCount,
    const char* expectedEngine, const char* expectedBindingFormat,
    const std::uint8_t expectedProjectId[16], SpawnablePackage& outPackage,
    std::vector<CpuRibbonPackageDescriptor>& outEntries) noexcept -> Result
{
    if (!bytes || !expectedEngine || !expectedBindingFormat)
    {
        return Result::InvalidArgument;
    }
    if (byteCount < headerSize || byteCount > maximumPackageBytes)
    {
        return Result::InvalidBinary;
    }
    try
    {
        auto reader = Reader(bytes, byteCount);
        auto signature = std::uint32_t{};
        auto version = std::uint16_t{}, header = std::uint16_t{};
        auto length = std::uint64_t{};
        auto metadata = std::uint32_t{}, reserved = std::uint32_t{};
        if (!reader.readU32(signature) || signature != 0x5058464c ||
            !reader.readU16(version) || !reader.readU16(header) || header != headerSize ||
            !reader.readU64(length) || length != byteCount || !reader.readU32(metadata) ||
            !reader.readU32(reserved) || reserved)
        {
            return Result::InvalidBinary;
        }
        if (version != 7 || metadata != 13)
        {
            return Result::UnsupportedBinary;
        }
        auto base = std::vector<std::uint8_t>{};
        auto section = std::vector<std::uint8_t>{};
        if (!reader.readBlob(base) || base.empty() ||
            !reader.readBlob(section, cpuRibbonEffectSectionMaxBytes) || section.empty() || reader.remaining())
        {
            return Result::InvalidBinary;
        }
        auto descriptorReader = Reader(section.data(), section.size());
        auto magic = std::uint32_t{};
        auto schema = std::uint16_t{}, sectionReserved = std::uint16_t{};
        if (!descriptorReader.readU32(magic) || magic != 0x4452464c ||
            !descriptorReader.readU16(schema) || !descriptorReader.readU16(sectionReserved) || sectionReserved)
        {
            return Result::InvalidBinary;
        }
        if (schema != 18 && schema != 19)
        {
            return Result::UnsupportedBinary;
        }
        // Schema 19 (experimental Unreal): the listed CPU Ribbons exactly as in
        // 18, plus GPU systems run by the same effect Host. Scope scenes then
        // carry GPU bindings only (see mixedGpuSceneValid).
        const auto mixed = schema == 19;
        auto package = SpawnablePackage{};
        auto status = loadSpawnablePackage(base.data(), base.size(), package);
        if (status != Result::Ok)
        {
            return status;
        }
        auto projectId = std::array<std::uint8_t, 16>{};
        auto engine = std::string{}, bindingFormat = std::string{};
        auto entryCount = std::uint32_t{};
        if (!descriptorReader.readGuid(projectId) ||
            !descriptorReader.readShortString(engine, 32) ||
            !descriptorReader.readShortString(bindingFormat, 128) ||
            !descriptorReader.readU32(entryCount))
        {
            return Result::InvalidBinary;
        }
        if (entryCount == 0 || entryCount > cpuRibbonEffectMaxEntries)
        {
            return Result::InvalidBinary;
        }
        if (engine != "Unreal" || bindingFormat != "unreal.object-path")
        {
            return Result::UnsupportedBinary;
        }
        if (engine != expectedEngine || bindingFormat != expectedBindingFormat ||
            (expectedProjectId && !std::equal(projectId.begin(), projectId.end(), expectedProjectId)))
        {
            return Result::UnsupportedBinary;
        }
        const auto nonzero = [](const auto& id) {
            return std::any_of(id.begin(), id.end(), [](auto value) { return value != 0; });
        };
        const auto readDouble = [&](double& value) {
            auto bits = std::uint64_t{};
            if (!descriptorReader.readU64(bits))
            {
                return false;
            }
            std::memcpy(&value, &bits, sizeof(value));
            return true;
        };
        auto entries = std::vector<CpuRibbonPackageDescriptor>{};
        entries.reserve(entryCount);
        for (auto entryIndex = std::uint32_t{}; entryIndex < entryCount; ++entryIndex)
        {
            auto descriptor = CpuRibbonPackageDescriptor{};
            auto policy = std::uint32_t{}, flags = std::uint32_t{};
            if (!descriptorReader.readGuid(descriptor.topologyId) ||
                !descriptorReader.readU32(policy) || !descriptorReader.readU32(flags) ||
                !descriptorReader.readGuid(descriptor.systemId) ||
                !descriptorReader.readGuid(descriptor.rendererId) ||
                !descriptorReader.readGuid(descriptor.materialResourceId) ||
                !descriptorReader.readU32(descriptor.relation) ||
                !readDouble(descriptor.widthScale) ||
                !descriptorReader.readShortString(descriptor.materialBinding, 512) ||
                !descriptorReader.readShortString(descriptor.materialContract, 128))
            {
                return Result::InvalidBinary;
            }
            // Flags: bit 0 Cross, bit 1 profile, bit 2 wave (requires
            // profile), bit 3 shared Sprite, bit 4 Spawnable template owner.
            if ((flags & ~63u) || ((flags & 4u) && !(flags & 2u)) ||
                (policy != 1 && policy != 2 && policy != 3 && policy != 4 && policy != 5))
            {
                return Result::InvalidBinary;
            }
            if (descriptor.materialContract != "unreal.cpu-unlit-translucent-rgba-uv0-v1" &&
                descriptor.materialContract != "unreal.cpu-procedural-material-v1")
            {
                return Result::UnsupportedBinary;
            }
            descriptor.schemaVersion = schema;
            descriptor.projectId = projectId;
            descriptor.engine = engine;
            descriptor.bindingFormat = bindingFormat;
            descriptor.mode = (flags & 1u) ? RibbonMode::Cross : RibbonMode::Single;
            if (flags & 2u)
            {
                auto keyCount = std::uint32_t{};
                if (!descriptorReader.readU32(keyCount) || keyCount == 0 || keyCount > cpuRibbonProfileMaxKeys)
                {
                    return Result::InvalidBinary;
                }
                descriptor.profileKeys.resize(keyCount);
                for (auto& key : descriptor.profileKeys)
                {
                    auto interpolation = std::uint32_t{};
                    if (!readDouble(key.distance) || !readDouble(key.value) ||
                        !readDouble(key.inSlope) || !readDouble(key.outSlope) ||
                        !readDouble(key.inWeight) || !readDouble(key.outWeight) ||
                        !descriptorReader.readU32(interpolation) || interpolation > 2)
                    {
                        return Result::InvalidBinary;
                    }
                    key.interpolation = static_cast<RibbonProfileInterpolation>(interpolation);
                }
                auto profileDiagnostic = RibbonProfileDiagnostic{};
                if (validateRibbonProfile({descriptor.profileKeys.data(), descriptor.profileKeys.size()},
                    cpuRibbonProfileSampling, profileDiagnostic) != Result::Ok)
                {
                    return Result::InvalidBinary;
                }
            }
            if (flags & 4u)
            {
                if (!readDouble(descriptor.wave.amplitude) || !readDouble(descriptor.wave.distanceCycles) ||
                    !readDouble(descriptor.wave.cyclesPerSecond) || !readDouble(descriptor.wave.phaseCycles) ||
                    validateRibbonWidthWave(descriptor.wave) != Result::Ok)
                {
                    return Result::InvalidBinary;
                }
                descriptor.waveEnabled = true;
            }
            if (policy == 2)
            {
                auto distanceBits = std::uint64_t{};
                if (!descriptorReader.readU32(descriptor.trailMaxParticles) ||
                    !descriptorReader.readU32(descriptor.trailMaxPoints) ||
                    !descriptorReader.readU64(distanceBits))
                {
                    return Result::InvalidBinary;
                }
                std::memcpy(&descriptor.trailMinDistance, &distanceBits, sizeof(distanceBits));
                if (descriptor.trailMaxParticles == 0 || descriptor.trailMaxParticles > 64 ||
                    descriptor.trailMaxPoints < 2 || descriptor.trailMaxPoints > 4096 ||
                    !std::isfinite(descriptor.trailMinDistance) ||
                    descriptor.trailMinDistance < 0.0001 || descriptor.trailMinDistance > 10000)
                {
                    return Result::InvalidBinary;
                }
                descriptor.trailEnabled = true;
            }
            if (flags & 8u)
            {
                if (!descriptorReader.readGuid(descriptor.spriteRendererId) ||
                    !descriptorReader.readShortString(descriptor.spriteScene,
                        static_cast<std::uint32_t>(cpuRibbonSharedSpriteSceneMaxBytes)))
                {
                    return Result::InvalidBinary;
                }
                descriptor.sharedSprite = true;
            }
            if (flags & 16u)
            {
                if (!descriptorReader.readGuid(descriptor.templateContainerId) ||
                    !nonzero(descriptor.templateContainerId))
                {
                    return Result::InvalidBinary;
                }
                descriptor.childScope = true;
            }
            if (policy == 3 || policy == 4 || policy == 5)
            {
                if (!readDouble(descriptor.spatialRadius) ||
                    !descriptorReader.readU32(descriptor.spatialMaxNeighbors) ||
                    !descriptorReader.readU32(descriptor.spatialBudget) ||
                    !std::isfinite(descriptor.spatialRadius) ||
                    descriptor.spatialRadius <= 0 || descriptor.spatialRadius > 1e15 ||
                    descriptor.spatialMaxNeighbors < 1 || descriptor.spatialMaxNeighbors > 64 ||
                    descriptor.spatialBudget < 1 || descriptor.spatialBudget > 65536)
                {
                    return Result::InvalidBinary;
                }
                if (policy == 5)
                {
                    auto includeSelf = std::uint32_t{};
                    if (!descriptorReader.readU32(descriptor.neighborPropAggregate) ||
                        !descriptorReader.readU32(includeSelf) ||
                        !descriptorReader.readU32(descriptor.neighborPropPasses) ||
                        !readDouble(descriptor.neighborPropBlendWeight) ||
                        descriptor.neighborPropAggregate > 3 || includeSelf > 1 ||
                        descriptor.neighborPropPasses < 1 || descriptor.neighborPropPasses > 4 ||
                        !std::isfinite(descriptor.neighborPropBlendWeight) ||
                        descriptor.neighborPropBlendWeight < 0.0 || descriptor.neighborPropBlendWeight > 1.0)
                    {
                        return Result::InvalidBinary;
                    }
                    descriptor.neighborPropIncludeSelf = includeSelf != 0;
                    descriptor.neighborPropEnabled = true;
                }
                else if (policy == 4)
                {
                    if (!readDouble(descriptor.shortestPathMaxDistance) ||
                        !descriptorReader.readU32(descriptor.shortestPathMetric) ||
                        !descriptorReader.readU32(descriptor.shortestPathFalloff) ||
                        !std::isfinite(descriptor.shortestPathMaxDistance) ||
                        descriptor.shortestPathMaxDistance < 0 || descriptor.shortestPathMaxDistance > 1e15 ||
                        descriptor.shortestPathMetric > 1 || descriptor.shortestPathFalloff > 2)
                    {
                        return Result::InvalidBinary;
                    }
                    descriptor.shortestPathEnabled = true;
                }
                else
                {
                    descriptor.spatialEnabled = true;
                }
            }
            if (flags & 32u)
            {
                for (auto& slot : descriptor.materialCustomSlots)
                {
                    if (!descriptorReader.readU32(slot))
                    {
                        return Result::InvalidBinary;
                    }
                }
                descriptor.hasProceduralMaterial = true;
            }
            if (!nonzero(descriptor.topologyId) || !nonzero(descriptor.systemId) ||
                !nonzero(descriptor.rendererId) || !nonzero(descriptor.materialResourceId) ||
                descriptor.relation != 1 || !std::isfinite(descriptor.widthScale) ||
                descriptor.widthScale < 0 || descriptor.widthScale > 10000 ||
                (descriptor.sharedSprite && !nonzero(descriptor.spriteRendererId)))
            {
                return Result::InvalidBinary;
            }
            entries.push_back(std::move(descriptor));
        }
        if (descriptorReader.remaining())
        {
            return Result::InvalidBinary;
        }
        // Identity: every Topology, system, renderer and template-owner UUID
        // is distinct from every other identity role in the effect; only the
        // template UUID may repeat (several systems in one template).
        auto identities = std::vector<std::array<std::uint8_t, 16>>{};
        auto templates = std::vector<std::array<std::uint8_t, 16>>{};
        for (const auto& entry : entries)
        {
            identities.push_back(entry.topologyId);
            identities.push_back(entry.systemId);
            identities.push_back(entry.rendererId);
            if (entry.sharedSprite)
            {
                identities.push_back(entry.spriteRendererId);
            }
            if (entry.childScope &&
                std::find(templates.begin(), templates.end(), entry.templateContainerId) == templates.end())
            {
                templates.push_back(entry.templateContainerId);
            }
        }
        auto sortedIdentities = identities;
        std::sort(sortedIdentities.begin(), sortedIdentities.end());
        if (std::adjacent_find(sortedIdentities.begin(), sortedIdentities.end()) != sortedIdentities.end())
        {
            return Result::InvalidBinary;
        }
        for (const auto& id : templates)
        {
            if (std::find(identities.begin(), identities.end(), id) != identities.end())
            {
                return Result::InvalidBinary;
            }
        }
        constexpr auto emptyScene = "{\"type\":\"render_config\",\"programSequence\":0,\"nodes\":[]}";
        constexpr auto emptyGpu = "{\"version\":4,\"programs\":[]}";
        const auto equals = [](const auto& value, const char* text) {
            const auto size = std::strlen(text);
            return value.size() == size && std::equal(value.begin(), value.end(), text);
        };
        // Nothing may be simulated or drawn outside the listed entries: no
        // ordinary scene, GPU program or unlisted CPU system anywhere, and no
        // engine Game I/O. Renderers outside the list are rejected, not
        // dropped.
        // Schema 19 keeps that rule for CPU work and ordinary draws, while each
        // scope may carry GPU containers/programs and GPU-only scene bindings;
        // at least one scope must actually have a GPU program.
        const auto sceneValid = [&](const std::vector<std::uint8_t>& scene) {
            return mixed ? mixedGpuSceneValid(scene) : equals(scene, emptyScene);
        };
        const auto hasGpu = [&](const std::vector<std::uint8_t>& containers,
            const std::vector<std::uint8_t>& programs) {
            return !programs.empty() && !equals(programs, emptyGpu) && !equals(containers, "[]");
        };
        const auto gpuValid = [&](const std::vector<std::uint8_t>& containers,
            const std::vector<std::uint8_t>& programs) {
            return mixed || (equals(containers, "[]") && (programs.empty() || equals(programs, emptyGpu)));
        };
        if (!package.gameIoPorts.empty() || !sceneValid(package.rootRenderConfiguration) ||
            !gpuValid(package.rootGpuContainersJson, package.rootGpuProgramsJson) ||
            (!mixed && package.rootGpuProgramsJson.empty()))
        {
            return Result::InvalidBinary;
        }
        if (mixed)
        {
            auto anyGpu = hasGpu(package.rootGpuContainersJson, package.rootGpuProgramsJson);
            for (const auto& child : package.templates)
            {
                if (hasGpu(child.gpuContainersJson, child.gpuProgramsJson))
                {
                    anyGpu = true;
                }
            }
            if (!anyGpu)
            {
                return Result::InvalidBinary;
            }
        }
        const auto anyChild = !templates.empty();
        const auto rootOnlyViolation = !package.destroyRoutes.empty() || !package.signalRoutes.empty() ||
            package.onDestroyNodeId || package.hasChildDeferredSignals ||
            !package.templates.empty() || package.onStartNodeId || package.hasDeferredSignals;
        if (!mixed && !anyChild && rootOnlyViolation)
        {
            return Result::InvalidBinary;
        }
        // Each CPU program set must contain exactly the entries of its owner.
        const auto validateOwner = [&](const std::vector<std::uint8_t>& programs, bool child,
            const std::array<std::uint8_t, 16>& owner) -> Result {
            auto expected = std::size_t{};
            for (const auto& entry : entries)
            {
                if (entry.childScope == child && (!child || entry.templateContainerId == owner))
                {
                    ++expected;
                }
            }
            if (programs.empty())
            {
                return expected == 0 ? Result::Ok : Result::InvalidBinary;
            }
            if (expected == 0)
            {
                return Result::InvalidBinary;
            }
            auto world = std::unique_ptr<CpuParticleWorld>{};
            auto result = CpuParticleWorld::create(programs.data(), programs.size(), nullptr, 0, world);
            if (result != Result::Ok)
            {
                return result;
            }
            if (!world || world->systemCount() != expected)
            {
                return Result::InvalidBinary;
            }
            for (auto index = std::size_t{}; index < world->systemCount(); ++index)
            {
                auto systemId = std::array<std::uint8_t, 16>{};
                if (world->systemIdAt(index, systemId.data()) != Result::Ok)
                {
                    return Result::InvalidBinary;
                }
                const auto found = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) {
                    return entry.systemId == systemId && entry.childScope == child &&
                        (!child || entry.templateContainerId == owner);
                });
                if (found == entries.end())
                {
                    return Result::InvalidBinary;
                }
            }
            return child ? validateCpuRibbonChildParticleProfile(*world) : validateCpuRibbonParticleProfile(*world);
        };
        status = validateOwner(package.cpuPrograms, false, {});
        if (status != Result::Ok)
        {
            return status;
        }
        for (const auto& child : package.templates)
        {
            if (!sceneValid(child.renderConfiguration) || !gpuValid(child.gpuContainersJson, child.gpuProgramsJson))
            {
                return Result::InvalidBinary;
            }
            status = validateOwner(child.cpuPrograms, true, child.containerId);
            if (status != Result::Ok)
            {
                return status;
            }
        }
        for (const auto& id : templates)
        {
            const auto found = std::find_if(package.templates.begin(), package.templates.end(),
                [&](const auto& child) { return child.containerId == id; });
            if (found == package.templates.end())
            {
                return Result::InvalidBinary;
            }
        }
        auto parent = Program{};
        status = Program::load(package.parentBytecode.data(), package.parentBytecode.size(), parent);
        if (status != Result::Ok || (!mixed && !anyChild && parent.nodeCount() != 0) || parent.gameIoPortCount() != 0)
        {
            return Result::InvalidBinary;
        }
        outPackage = std::move(package);
        outEntries = std::move(entries);
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        return Result::InsufficientWork;
    }
    catch (const std::length_error&)
    {
        return Result::InsufficientWork;
    }
}

auto loadCpuRibbonUnrealEffectPackage(const std::uint8_t* bytes, std::size_t byteCount,
    const char* expectedEngine, const char* expectedBindingFormat,
    const std::uint8_t expectedProjectId[16], SpawnablePackage& outPackage,
    std::vector<CpuRibbonPackageDescriptor>& outEntries) noexcept -> Result
{
    if (!expectedProjectId)
    {
        return Result::InvalidArgument;
    }
    auto package = SpawnablePackage{};
    auto entries = std::vector<CpuRibbonPackageDescriptor>{};
    auto result = loadCpuRibbonEffectEntries(bytes, byteCount, expectedEngine, expectedBindingFormat,
        expectedProjectId, package, entries);
    if (result == Result::UnsupportedBinary)
    {
        // Not schema 18 (or a rejected tuple): the single-entry artifact
        // reader decides, so 16/17 keep their exact existing validation.
        auto single = CpuRibbonPackageDescriptor{};
        result = loadCpuRibbonPrivatePackageImpl(bytes, byteCount, expectedEngine, expectedBindingFormat,
            expectedProjectId, package, single, CpuRibbonReaderKind::UnrealArtifact);
        if (result != Result::Ok)
        {
            return result;
        }
        try
        {
            entries.clear();
            entries.push_back(std::move(single));
        }
        catch (const std::bad_alloc&)
        {
            return Result::InsufficientWork;
        }
    }
    else if (result != Result::Ok)
    {
        return result;
    }
    outPackage = std::move(package);
    outEntries = std::move(entries);
    return Result::Ok;
}

auto loadCpuRibbonEditorPreviewEffectPackage(const std::uint8_t* bytes, std::size_t byteCount,
    SpawnablePackage& outPackage, std::vector<CpuRibbonPackageDescriptor>& outEntries) noexcept -> Result
{
    auto package = SpawnablePackage{};
    auto entries = std::vector<CpuRibbonPackageDescriptor>{};
    const auto result = loadCpuRibbonEffectEntries(bytes, byteCount, "Unreal", "unreal.object-path",
        nullptr, package, entries);
    if (result != Result::Ok)
    {
        return result;
    }
    if (entries.empty() || entries.front().schemaVersion != 18)
    {
        return Result::UnsupportedBinary;
    }
    outPackage = std::move(package);
    outEntries = std::move(entries);
    return Result::Ok;
}

auto loadCpuRibbonPrivatePackage(const std::uint8_t* bytes, std::size_t byteCount,
        const char* expectedEngine, const char* expectedBindingFormat,
        const std::uint8_t expectedProjectId[16], SpawnablePackage& outPackage,
        CpuRibbonPackageDescriptor& outDescriptor) noexcept -> Result
    {
        return loadCpuRibbonPrivatePackageImpl(bytes, byteCount, expectedEngine, expectedBindingFormat,
            expectedProjectId, outPackage, outDescriptor, CpuRibbonReaderKind::UnrealMaterial);
    }

auto loadCpuRibbonUnrealArtifactPackage(const std::uint8_t* bytes, std::size_t byteCount,
    const char* expectedEngine, const char* expectedBindingFormat,
    const std::uint8_t expectedProjectId[16], SpawnablePackage& outPackage,
    CpuRibbonPackageDescriptor& outDescriptor) noexcept -> Result
{
    return loadCpuRibbonPrivatePackageImpl(bytes, byteCount, expectedEngine, expectedBindingFormat,
        expectedProjectId, outPackage, outDescriptor, CpuRibbonReaderKind::UnrealArtifact);
}

auto loadCpuRibbonColorPreviewPackage(const std::uint8_t* bytes, std::size_t byteCount,
        const char* expectedEngine, const char* expectedBindingFormat,
        const std::uint8_t expectedProjectId[16], SpawnablePackage& outPackage,
        CpuRibbonPackageDescriptor& outDescriptor) noexcept -> Result
    {
        return loadCpuRibbonPrivatePackageImpl(bytes, byteCount, expectedEngine, expectedBindingFormat,
            expectedProjectId, outPackage, outDescriptor, CpuRibbonReaderKind::UnrealDiagnostic);
    }

auto loadCpuRibbonEngineMaterialPackage(const std::uint8_t* bytes, std::size_t byteCount,
    const char* expectedEngine, const char* expectedBindingFormat,
    const std::uint8_t expectedProjectId[16], SpawnablePackage& outPackage,
    CpuRibbonPackageDescriptor& outDescriptor) noexcept -> Result
{
    return loadCpuRibbonPrivatePackageImpl(bytes, byteCount, expectedEngine, expectedBindingFormat,
        expectedProjectId, outPackage, outDescriptor, CpuRibbonReaderKind::EngineMaterial);
}

auto loadCpuRibbonEngineDiagnosticPackage(const std::uint8_t* bytes, std::size_t byteCount,
    const char* expectedEngine, const char* expectedBindingFormat,
    const std::uint8_t expectedProjectId[16], SpawnablePackage& outPackage,
    CpuRibbonPackageDescriptor& outDescriptor) noexcept -> Result
{
    return loadCpuRibbonPrivatePackageImpl(bytes, byteCount, expectedEngine, expectedBindingFormat,
        expectedProjectId, outPackage, outDescriptor, CpuRibbonReaderKind::EngineDiagnostic);
}
}
}
