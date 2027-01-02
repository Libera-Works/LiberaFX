#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Package/LbPackageBlocks.generated.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "LbPackageLibraries.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>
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

    auto readF64(double& out) noexcept -> bool
    {
        auto bits = std::uint64_t{};
        if (!readU64(bits)) return false;
        std::memcpy(&out, &bits, sizeof(out));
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
        if (!readBlob(blob) || !blocks::validUtf8(blob.data(), blob.size())) return false;
        if (blob.empty()) out.clear();
        else out.assign(reinterpret_cast<const char*>(blob.data()), blob.size());
        return true;
    }

    auto readShortString(std::string& out, std::uint32_t maximum) -> bool
    {
        auto length = std::uint32_t{};
        if (!readU32(length) || !length || length > maximum || length > remaining() ||
            !blocks::validUtf8(bytes_ + offset_, length) ||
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

auto readDependencies(Reader& reader, std::vector<SpawnablePackageDependency>& out) -> bool
{
    auto count = std::uint32_t{};
    if (!reader.readU32(count) || count == 0 || count > kLbPackageMaxDependencies) return false;
    out.resize(count);
    for (auto& item : out)
    {
        auto reserved = std::uint8_t{};
        if (!reader.readU8(item.kind) || !reader.readU8(item.strength) || !reader.readU8(item.category) ||
            !reader.readU8(reserved) || reserved != 0 || item.kind < 1 || item.kind > 5 || item.strength > 2 ||
            item.category > 5 || !reader.readGuid(item.id) || !reader.readString(item.name) ||
            item.name.size() > kLbPackageMaxDependencyNameBytes)
            return false;
    }
    return true;
}

// #290: one global port. next: the first port it may be (the ports ascend, and the value of a Signal belongs to it).
auto readGlobal(Reader& reader, const std::vector<SpawnablePackageGameIoPort>& ports, std::uint32_t& next,
                SpawnablePackageGlobal& out) -> bool
{
    static constexpr std::uint32_t widths[]{1, 2, 3, 4, 4, 16, 1, 3}; // of the Property Value Types
    auto flags = std::uint8_t{};
    if (!reader.readU32(out.port) || out.port < next || out.port >= ports.size() || !reader.readGuid(out.id) ||
        out.id == std::array<std::uint8_t, 16>{} || !reader.readString(out.name) || out.name.empty() ||
        !reader.readU8(out.type) || (out.type != 255 && out.type >= std::size(widths)) || !reader.readU8(flags) || flags != 0)
        return false;
    const auto& port = ports[out.port];
    const auto width = out.type == 255 ? 0u : widths[out.type];
    next = out.port + 1;
    if (port.kind == 0) // Input Property
    {
        if (!width || port.width != width) return false;
        out.initial.resize(width);
        for (auto& lane : out.initial)
            if (!reader.readF64(lane) || !std::isfinite(lane)) return false;
        return true;
    }
    if (port.kind != 1 && port.kind != 3) return false; // Input Signal, Output Signal
    if (!width) return true;
    if (next >= ports.size() || ports[next].name != port.name || ports[next].width != width) return false;
    ++next;
    return true;
}

// A block of a scope, or nothing. result is why it was refused.
auto readBlock(Reader& reader, const blocks::BlockInfo& info, std::vector<std::uint8_t>& out, Result& result) -> bool
{
    if (!reader.readBlob(out)) return false;
    if (out.empty()) return true;
    auto message = std::string{};
    const auto fault = blocks::Block{}.open(info, out.data(), out.size(), message);
    if (fault == blocks::BlockFault::Unsupported) result = Result::UnsupportedBinary;
    return fault == blocks::BlockFault::None;
}

auto readTemplate(Reader& reader, SpawnablePackageTemplate& out, Result& result) -> bool
{
    if (!reader.readGuid(out.containerId) || !reader.readGuid(out.signalTypeId) ||
        !reader.readBlob(out.bytecode) || !readBlock(reader, blocks::kLbDrawBlock, out.renderConfiguration, result) ||
        !readBlock(reader, blocks::kLbGpuBlock, out.gpuBlock, result))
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

bool readPackageSeedSource(const std::uint8_t* bytes, std::size_t byteCount, PackageSeedSource& out) noexcept
{
    constexpr auto kLbFlagsOffset = std::size_t{20};
    if (!bytes || byteCount < headerSize) return false;
    auto reader = spawnable_package_detail::Reader(bytes, byteCount);
    auto signature = std::uint32_t{};
    auto flags = std::uint32_t{};
    auto flagReader = spawnable_package_detail::Reader(bytes + kLbFlagsOffset, sizeof(flags));
    if (!reader.readU32(signature) || signature != 0x5058464c || !flagReader.readU32(flags) || !seedFlagsValid(flags)) return false;
    out = seedSourceOf(flags);
    return true;
}

static std::atomic<std::uint64_t> readings{0};
auto packageReadings() noexcept -> std::uint64_t { return readings.load(std::memory_order_relaxed); }

static auto readPackage(const std::uint8_t* bytes, std::size_t byteCount, SpawnablePackage& out, bool checkKeys, const PackageReading& reading) noexcept -> Result
{
    if (reading.problem) reading.problem->clear();
    readings.fetch_add(1, std::memory_order_relaxed);
    if (!bytes) return Result::InvalidArgument;
    if (byteCount < headerSize || byteCount > maximumPackageBytes)
        return Result::InvalidBinary;
    auto reader = spawnable_package_detail::Reader(bytes, byteCount);
    auto signature = std::uint32_t{};
    auto formatVersion = std::uint16_t{};
    auto encodedHeaderSize = std::uint16_t{};
    auto totalLength = std::uint64_t{};
    auto packageVersion = std::uint32_t{};
    auto headerFlags = std::uint32_t{};
    if (!reader.readU32(signature) || signature != 0x5058464c)
        return Result::InvalidBinary;
    if (!reader.readU16(formatVersion) || !reader.readU16(encodedHeaderSize) ||
        !reader.readU64(totalLength) || !reader.readU32(packageVersion) ||
        !reader.readU32(headerFlags) || encodedHeaderSize != headerSize ||
        totalLength != byteCount || (headerFlags & ~kLbPackageHeaderKnown) != 0 || !seedFlagsValid(headerFlags))
        return Result::InvalidBinary;
    if (formatVersion != formatVersions::kLbSpawnablePackageBinary || packageVersion != formatVersions::kLbSpawnablePackage)
        return Result::UnsupportedBinary;

    try {
        auto package = SpawnablePackage{};
        package.packageVersion = packageVersion;
        if (!reader.readString(package.targetEngine) || package.targetEngine.size() > 64 ||
            !reader.readBoolean(package.autoDestroyWhenIdle) ||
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

        auto refused = Result::InvalidBinary;
        if (!reader.readBlob(package.parentBytecode) ||
            !readList(reader, package.templates, [&](SpawnablePackageTemplate& item) {
                return readTemplate(reader, item, refused);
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
            return refused;
        if (!readBlock(reader, blocks::kLbDrawBlock, package.rootRenderConfiguration, refused) ||
            !readBlock(reader, blocks::kLbGpuBlock, package.rootGpuBlock, refused))
        {
            return refused;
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
        if (!reader.readBoolean(package.dynamicEmissionKeepAlive))
            return Result::InvalidBinary;
        for (auto& item : package.templates)
        {
            if (!reader.readBoolean(item.dynamicEmissionKeepAlive))
                return Result::InvalidBinary;
        }
        // #147: the fixed-step block, present only with its header flag (and then never off).
        if (headerFlags & kLbPackageHeaderFixedStep)
        {
            if (!reader.readU16(package.fixedStepRate) || !reader.readU8(package.fixedStepMaxSteps) ||
                std::find(std::begin(kLbFixedStepRates), std::end(kLbFixedStepRates), package.fixedStepRate) ==
                    std::end(kLbFixedStepRates) ||
                package.fixedStepMaxSteps < 1 || package.fixedStepMaxSteps > kLbFixedStepMaxStepsLimit)
                return Result::InvalidBinary;
        }
        // #180: per-template end-when-idle flags, present only with their header flag (then at least one is set).
        if (headerFlags & kLbPackageHeaderTemplateEndWhenIdle)
        {
            auto any = false;
            for (auto& item : package.templates)
            {
                if (!reader.readBoolean(item.endWhenIdle))
                    return Result::InvalidBinary;
                any = any || item.endWhenIdle;
            }
            if (!any)
                return Result::InvalidBinary;
        }
        // #180: shared template bodies (Effect nodes of the same file), present only with their header flag.
        if (headerFlags & kLbPackageHeaderTemplateBodies)
        {
            auto bodies = std::vector<std::uint16_t>(package.templates.size());
            auto shared = false;
            for (auto& body : bodies)
            {
                if (!reader.readU16(body))
                    return Result::InvalidBinary;
                shared = shared || body != kLbTemplateOwnBody;
            }
            if (!shared)
                return Result::InvalidBinary;
            for (auto index = std::size_t{}; index < bodies.size(); ++index)
            {
                auto& item = package.templates[index];
                if (bodies[index] == kLbTemplateOwnBody)
                {
                    if (item.bytecode.empty())
                        return Result::InvalidBinary;
                    continue;
                }
                if (bodies[index] >= index || bodies[bodies[index]] != kLbTemplateOwnBody || !item.bytecode.empty() ||
                    !item.renderConfiguration.empty() || !item.gpuBlock.empty() || !item.cpuPrograms.empty())
                    return Result::InvalidBinary;
                const auto& body = package.templates[bodies[index]];
                item.bytecode = body.bytecode;
                item.renderConfiguration = body.renderConfiguration;
                item.gpuBlock = body.gpuBlock;
                item.cpuPrograms = body.cpuPrograms;
            }
        }
        // #203: the dependency table, present only with its header flag (never empty).
        if (headerFlags & kLbPackageHeaderDependencies)
        {
            if (!readDependencies(reader, package.dependencies))
                return Result::InvalidBinary;
        }
        // #215/#227: the library block, present only with its header flag (never empty); what a
        // block names by a key is put in place here, so nothing after loading sees a key, but for a Vertex Animation (#351).
        if (headerFlags & kLbPackageHeaderLibraries)
        {
            auto count = std::uint32_t{};
            if (!reader.readU32(count) || count == 0 || count > kLbPackageMaxLibraries)
                return Result::InvalidBinary;
            auto entries = std::vector<package_libraries::Entry>(count);
            for (auto& entry : entries)
            {
                auto reserved = std::array<std::uint8_t, 3>{};
                if (!reader.readU8(entry.kind) ||
                    (entry.kind != kLbPackageLibraryPointSet &&
                        entry.kind != kLbPackageLibraryVertexAnimation && entry.kind != kLbPackageLibrarySpriteValues) ||
                    !reader.readU8(reserved[0]) || !reader.readU8(reserved[1]) || !reader.readU8(reserved[2]) ||
                    reserved[1] != 0 || reserved[2] != 0 ||
                    reserved[0] > (entry.kind == kLbPackageLibraryPointSet ? kLbPackageLibrarySoft : 0u) ||
                    !reader.readGuid(entry.key) || !reader.readBlob(entry.payload, kLbPackageMaxLibraryPayloadBytes) ||
                    entry.payload.empty())
                    return Result::InvalidBinary;
                entry.soft = reserved[0] == kLbPackageLibrarySoft;
            }
            if (!package_libraries::validEntries(entries, checkKeys) || !package_libraries::expand(entries, package, reading))
                return Result::InvalidBinary;
        }
        // #416: the seeds typed in the effect, present only with their header flag.
        package.seedSource = seedSourceOf(headerFlags);
        if (headerFlags & kLbPackageHeaderSeeds)
        {
            if (!reader.readU32(package.seed)) return Result::InvalidBinary;
            auto any = package.seed != 0;
            for (auto& template_ : package.templates)
            {
                auto source = std::uint8_t{};
                if (!reader.readU8(source) || source > 2) return Result::InvalidBinary;
                template_.seed.source = static_cast<math::SystemSeedSource>(source);
                if (template_.seed.source == math::SystemSeedSource::Fixed && !reader.readU32(template_.seed.number)) return Result::InvalidBinary;
                if (template_.seed.source == math::SystemSeedSource::TrulyRandom && !package.seedSource.takesTrulyRandom) return Result::InvalidBinary;
                any = any || source != 0;
            }
            if (!any) return Result::InvalidBinary;
        }
        // #251: the compiler's cost weight, present only with its header flag (never 0).
        if (headerFlags & kLbPackageHeaderCostWeight)
        {
            if (!reader.readU64(package.costWeight) || package.costWeight == 0)
                return Result::InvalidBinary;
        }
        // #262: per template, its Instance Matrix's first input row (four consecutive width-4 inputs).
        if (headerFlags & kLbPackageHeaderInstanceMatrix)
        {
            for (auto& template_ : package.templates)
            {
                auto row = std::uint16_t{};
                if (!reader.readU16(row))
                    return Result::InvalidBinary;
                if (row == kLbNoInstanceMatrix)
                    continue;
                if (static_cast<std::size_t>(row) + 4 > template_.inputs.size())
                    return Result::InvalidBinary;
                for (std::size_t item = row; item < static_cast<std::size_t>(row) + 4; ++item)
                    if (template_.inputs[item].width != 4)
                        return Result::InvalidBinary;
                template_.instanceMatrixInput = row;
            }
        }
        // #290: how long the root's GPU particles can outlive emission.
        const auto readLifetime = [&](double& seconds, bool& known) {
            return reader.readF64(seconds) && std::isfinite(seconds) && seconds >= 0 && reader.readBoolean(known);
        };
        if (headerFlags & kLbPackageHeaderRootGpuLifetime)
        {
            if (!readLifetime(package.rootGpuLifetime, package.rootGpuLifetimeKnown) ||
                !readLifetime(package.rootGpuFinishLifetime, package.rootGpuFinishLifetimeKnown))
                return Result::InvalidBinary;
            package.rootGpu = true;
        }
        // #290: the global ports, present only with their header flag (never empty).
        if (headerFlags & kLbPackageHeaderGlobalGameIo)
        {
            auto next = std::uint32_t{};
            if (!readList(reader, package.globals, [&](SpawnablePackageGlobal& global) {
                    return readGlobal(reader, package.gameIoPorts, next, global);
                }) || package.globals.empty())
                return Result::InvalidBinary;
        }
        const auto readTrail = [&](double& seconds) { // #654
            return reader.readF64(seconds) && std::isfinite(seconds) && seconds > 0;
        };
        // #369: what the life of a template's instances needs, present only with its header flag.
        if (headerFlags & kLbPackageHeaderTemplateLife)
        {
            auto any = false;
            for (auto& item : package.templates)
            {
                auto fields = std::uint8_t{};
                if (!reader.readU8(fields) || (fields & ~kLbTemplateLifeBits) != 0 ||
                    (fields & (kLbTemplateLifeOwnFields | kLbTemplateLifeFieldsAtMatrix)) == kLbTemplateLifeFieldsAtMatrix)
                    return Result::InvalidBinary;
                any = any || fields != 0;
                item.ownFields = (fields & kLbTemplateLifeOwnFields) != 0;
                item.fieldsAtMatrix = (fields & kLbTemplateLifeFieldsAtMatrix) != 0;
                if (fields & kLbTemplateLifeGpuLifetime)
                {
                    auto gpu = SpawnablePackageGpuLifetime{};
                    if (!readLifetime(gpu.seconds, gpu.known) || !readLifetime(gpu.finishSeconds, gpu.finishKnown))
                        return Result::InvalidBinary;
                    item.gpuLifetime = gpu;
                }
                if (fields & kLbTemplateLifeOnDestroy)
                {
                    auto id = std::array<std::uint8_t, 16>{};
                    if (!reader.readGuid(id) || id == std::array<std::uint8_t, 16>{})
                        return Result::InvalidBinary;
                    item.onDestroyNodeId = id;
                }
                if ((fields & kLbTemplateLifeTrail) && !readTrail(item.trailSeconds))
                    return Result::InvalidBinary;
            }
            if (!any)
                return Result::InvalidBinary;
        }
        if (headerFlags & kLbPackageHeaderRootLife)
        {
            auto id = std::array<std::uint8_t, 16>{};
            if (!reader.readGuid(id) || id == std::array<std::uint8_t, 16>{})
                return Result::InvalidBinary;
            package.rootLifeNodeId = id;
        }
        if ((headerFlags & kLbPackageHeaderRootTrail) && !readTrail(package.rootTrailSeconds))
            return Result::InvalidBinary;
        // #369: values that go from the instances up into their parent scope.
        if (headerFlags & kLbPackageHeaderValueRoutes)
        {
            const auto none = std::array<std::uint8_t, 16>{};
            if (!readList(reader, package.valueRoutes, [&](SpawnablePackageValueRoute& route) {
                    auto width = std::int32_t{};
                    if (!reader.readGuid(route.sourceContainerId) || !reader.readGuid(route.sourceNodeId) ||
                        !reader.readGuid(route.targetNodeId) || !reader.readI32(width) || width < 1 || width > 4 ||
                        !reader.readOptionalGuid(route.signalNodeId) || route.sourceNodeId == none ||
                        route.targetNodeId == none || (route.signalNodeId && *route.signalNodeId == none))
                        return false;
                    route.width = static_cast<std::uint32_t>(width);
                    return std::any_of(package.templates.begin(), package.templates.end(),
                        [&](const auto& item) { return item.containerId == route.sourceContainerId; });
                }) || package.valueRoutes.empty())
                return Result::InvalidBinary;
        }
        if (headerFlags & kLbPackageHeaderGroupNames)
        {
            auto name = std::array<std::uint8_t, 255>{};
            for (auto index = std::size_t{}; index < package.templates.size(); ++index)
            {
                auto length = std::uint8_t{};
                if (!reader.readU8(length)) return Result::InvalidBinary;
                for (auto at = std::size_t{}; at < length; ++at)
                    if (!reader.readU8(name[at]) || name[at] < 0x20) return Result::InvalidBinary;
                if (!blocks::validUtf8(name.data(), length)) return Result::InvalidBinary;
                package.groupNames.push_back(length);
                package.groupNames.insert(package.groupNames.end(), name.begin(), name.begin() + length);
            }
            if (package.groupNames.size() == package.templates.size()) return Result::InvalidBinary; // no name at all
            package.groupNames.shrink_to_fit();
        }
        // #419: the effect's warm-up, present only with its header flag (never 0 s).
        if (headerFlags & kLbPackageHeaderWarmup)
        {
            if (!reader.readF64(package.warmupTime) || !reader.readU16(package.warmupRate) ||
                !std::isfinite(package.warmupTime) || package.warmupTime <= 0 || package.warmupRate < 1 ||
                package.warmupRate > kLbWarmupMaxRate ||
                package.warmupTime * (package.fixedStepRate ? package.fixedStepRate : package.warmupRate) >
                    kLbWarmupMaxSteps + 1e-6)
                return Result::InvalidBinary;
        }
        if (headerFlags & kLbPackageHeaderSystemSeeds)
        {
            auto count = std::uint32_t{};
            if (!reader.readU32(count) || count == 0 || count > reader.remaining() / 17) return Result::InvalidBinary;
            package.systemSeeds.resize(count);
            for (auto index = std::size_t{}; index < count; ++index)
            {
                auto& system = package.systemSeeds[index];
                auto source = std::uint8_t{};
                if (!reader.readGuid(system.id) || !reader.readU8(source) || source < 1 || source > 2 ||
                    (index != 0 && !(package.systemSeeds[index - 1].id < system.id)))
                    return Result::InvalidBinary;
                system.source = static_cast<math::SystemSeedSource>(source);
                if (system.source == math::SystemSeedSource::TrulyRandom && !package.seedSource.takesTrulyRandom) return Result::InvalidBinary;
            }
        }
        if (headerFlags & kLbPackageHeaderPauses) // #515
        {
            auto count = std::uint32_t{};
            if (!reader.readU32(count) || count == 0 || count > package.templates.size()) return Result::InvalidBinary;
            auto next = std::uint32_t{};
            for (auto row = std::uint32_t{}; row < count; ++row)
            {
                auto index = std::uint32_t{};
                auto pause = SpawnablePackageTemplate::Pause{};
                if (!reader.readU32(index) || index < next || index >= package.templates.size() || !reader.readGuid(pause.nodeId) ||
                    !reader.readU8(pause.component) || pause.component > 3 || pause.nodeId == std::array<std::uint8_t, 16>{})
                    return Result::InvalidBinary;
                package.templates[index].pausedBy = pause;
                next = index + 1;
            }
        }
        // #141: the saved asset's identity closes the package when the header flag says so (never all zero).
        if (headerFlags & kLbPackageHeaderAssetId)
        {
            if (!reader.readGuid(package.assetId) ||
                std::all_of(package.assetId.begin(), package.assetId.end(), [](std::uint8_t b) { return b == 0; }))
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

auto loadSpawnablePackage(const std::uint8_t* bytes, std::size_t byteCount, SpawnablePackage& out) noexcept -> Result
{
    return readPackage(bytes, byteCount, out, true, {});
}

auto loadSpawnablePackage(const std::uint8_t* bytes, std::size_t byteCount, SpawnablePackage& out, const PackageReading& reading) noexcept -> Result
{
    return readPackage(bytes, byteCount, out, true, reading);
}

auto loadImportedPackage(const std::uint8_t* bytes, std::size_t byteCount, SpawnablePackage& out, const PackageReading& reading) noexcept -> Result
{
    return readPackage(bytes, byteCount, out, false, reading);
}

}
