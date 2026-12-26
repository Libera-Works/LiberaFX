#include "LbPointSetNodes.h"
#include "LbCpuParticlesInternal.h"
#include "../Vm/LbValueNoteTexts.h"
#include "../Math/LbRandomMath.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace liberafx::cpu_particle_detail
{
// Inputs are four-lane slots.
auto pointSetSample(const PointSetLibrary* library, std::uint32_t seed, double stream, CustomNodeInvocation& call) noexcept -> Result
{
    const auto setIndex = call.inputs[0], domainIndex = call.inputs[4];
    if (!std::isfinite(setIndex) || !std::isfinite(domainIndex) || setIndex < 0 ||
        !library || setIndex >= static_cast<double>(library->sources.size()) || domainIndex < 0 || domainIndex >= point_set::kLbDomainCount)
        return Result::InvalidArgument;
    const auto& source = *library->sources[static_cast<std::size_t>(setIndex)];
    if (!source.set) return Result::NotReady;
    const auto domain = static_cast<point_set::Domain>(static_cast<std::uint32_t>(domainIndex));
    // #581: a stream that there is not is the nearest one.
    const auto wrong = !(stream >= 0 && stream <= 1000);
    // #213: the seed with the reserved Point Set sample, as the GPU's LiberaPointSetSample.
    const auto channel = static_cast<std::uint32_t>(wrong ? (stream > 1000 ? 1000.0 : 0.0) : stream) * 3u;
    auto location = point_set::Location{};
    const auto status = source.set->sample(static_cast<std::uint32_t>(setIndex), domain, call.inputs[8],
        math::randomUnit(seed, math::kLbRandomPointSetSample, channel),
        math::randomUnit(seed, math::kLbRandomPointSetSample, channel + 1),
        math::randomUnit(seed, math::kLbRandomPointSetSample, channel + 2), location);
    if (status != Result::Ok) return status;
    point_set::encode(location, call.outputs);
    if (!wrong) return Result::Ok;
    call.note = &value_notes::kLbStream;
    return Result::ValueReplaced;
}

auto pointSetCount(const PointSetLibrary* library, CustomNodeInvocation& call) noexcept -> Result
{
    const auto setIndex = call.inputs[0], domainIndex = call.inputs[4];
    if (!std::isfinite(setIndex) || !std::isfinite(domainIndex) || setIndex < 0 ||
        !library || setIndex >= static_cast<double>(library->sources.size()) || domainIndex < 0 || domainIndex >= point_set::kLbDomainCount)
        return Result::InvalidArgument;
    const auto& source = *library->sources[static_cast<std::size_t>(setIndex)];
    if (!source.set) return Result::NotReady;
    // #101: a weighted set counts its selected part.
    call.outputs[0] = source.set->pickCount(static_cast<point_set::Domain>(static_cast<std::uint32_t>(domainIndex)));
    return Result::Ok;
}

// Curve Location (#105): a curve set, a value, a mode (0 u as given, 1 Sweep: effect time / duration,
// 2 Uniform: spread over the particles spawned in this step) and the Sweep duration. 0x9b (#116) also names the curve of a
// set of several; numbers past the last one begin again.
auto curveLocation(const PointSetLibrary* library, bool numbered, const SpawnedPlace* spawned, CustomNodeInvocation& call) noexcept -> Result
{
    const auto setIndex = call.inputs[0], mode = call.inputs[8];
    if (!std::isfinite(setIndex) || setIndex < 0 || !library || setIndex >= static_cast<double>(library->sources.size()) ||
        !(mode == 0 || mode == 1 || (mode == 2 && spawned)))
        return Result::InvalidArgument;
    const auto& source = *library->sources[static_cast<std::size_t>(setIndex)];
    if (!source.set) return Result::NotReady;
    if (!source.set->curve()) {
        // An Engine Spline the host has not sent yet is empty: an empty Location (reads give zeros).
        if (source.set->count(point_set::Domain::Primitive) != 0) return Result::InvalidValueType;
        auto empty = point_set::Location{};
        empty.set = static_cast<std::uint32_t>(setIndex);
        empty.domain = point_set::Domain::Primitive;
        point_set::encode(empty, call.outputs);
        return Result::Ok;
    }
    auto strip = 0u;
    if (numbered) {
        if (!std::isfinite(call.inputs[16])) return Result::InvalidArgument;
        const auto number = std::floor(call.inputs[16]);
        const auto strips = static_cast<double>(source.set->stripCount());
        strip = static_cast<std::uint32_t>(std::clamp(number - std::floor(number / strips) * strips, 0.0, strips - 1));
    }
    auto u = call.inputs[4];
    auto wrong = false;
    if (mode == 1) {
        const auto duration = call.inputs[12];
        wrong = !std::isfinite(duration) || duration <= 0; // #581: it stays at the start of the curve
        u = wrong ? 0.0f : (call.hasTimeContext ? call.effectTime : call.time) / duration;
    } else if (mode == 2) {
        const auto index = spawned->index, count = spawned->count;
        const auto spans = source.set->curveClosed(strip) ? count : count - 1;
        u = spans > 0 && index >= 0 && index < count ? index / spans : 0;
    }
    auto location = point_set::Location{};
    const auto status = source.set->curveLocation(static_cast<std::uint32_t>(setIndex), u, location, strip);
    if (status != Result::Ok) return status;
    point_set::encode(location, call.outputs);
    if (!wrong) return Result::Ok;
    call.note = &value_notes::kLbSweep;
    return Result::ValueReplaced;
}

auto pointSetRead(const PointSetLibrary* library, std::uint32_t width, CustomNodeInvocation& call) noexcept -> Result
{
    auto location = point_set::Location{};
    const auto attribute = call.inputs[4];
    // #581: a Location that no node made (a number wired into it) is a place in no set, which reads 0 as one past its end.
    if (library && (point_set::decode(call.inputs, location) != Result::Ok || location.set >= library->sources.size())) {
        for (auto lane = 0u; lane < width; ++lane) call.outputs[lane] = 0;
        call.note = &value_notes::kLbLocation;
        return Result::ValueReplaced;
    }
    if (!library || !std::isfinite(attribute) || attribute < 0) return Result::InvalidArgument;
    const auto& source = *library->sources[location.set];
    if (!source.set) return Result::NotReady;
    const auto column = static_cast<std::uint32_t>(attribute);
    if (point_set::isUserColumn(column) || column == point_set::kLbBoneIndicesAttribute || column == point_set::kLbBoneWeightsAttribute) {
        // #107 user columns hold 4 lanes; a reader takes the lanes of its declared type.
        double lanes[4] = {};
        if (const auto readStatus = source.set->read(location, column, lanes); readStatus != Result::Ok) return readStatus;
        for (auto lane = 0u; lane < width; ++lane) call.outputs[lane] = static_cast<float>(lanes[lane]);
        return Result::Ok;
    }
    if (source.set->width(column) != width) return Result::InvalidValueType;
    double lanes[4] = {};
    if (const auto readStatus = source.set->read(location, column, lanes); readStatus != Result::Ok) return readStatus;
    for (auto lane = 0u; lane < width; ++lane) call.outputs[lane] = static_cast<float>(lanes[lane]);
    return Result::Ok;
}

// The built-in nodes of the programs that the host evaluates.
auto hostSample(CustomNodeInvocation& call) noexcept -> Result
{
    // #416: the converter writes whose seed a pick of an Emission follows above the stream, as in a Random node's Node Seed.
    const auto packed = call.inputs[12];
    if (!std::isfinite(packed) || packed < 0 || packed >= 3.0 * math::kLbNodeSeedSourceUnit) return Result::InvalidArgument;
    const auto source = static_cast<std::uint32_t>(packed) / math::kLbNodeSeedSourceUnit;
    const auto stream = packed - static_cast<double>(source) * math::kLbNodeSeedSourceUnit;
    const auto seed = call.instanceSeed == nullptr ? 0u
        : math::instanceSystemSeed(0, math::receivedSeed(static_cast<math::SystemSeedSource>(source), *call.instanceSeed, call.trulyRandomSeed));
    return pointSetSample(call.pointSets, seed, stream, call);
}
auto hostCount(CustomNodeInvocation& call) noexcept -> Result { return pointSetCount(call.pointSets, call); }
auto hostCurve(CustomNodeInvocation& call) noexcept -> Result { return curveLocation(call.pointSets, false, nullptr, call); }
auto hostNumberedCurve(CustomNodeInvocation& call) noexcept -> Result { return curveLocation(call.pointSets, true, nullptr, call); }
template <std::uint32_t width>
auto hostRead(CustomNodeInvocation& call) noexcept -> Result { return pointSetRead(call.pointSets, width, call); }

auto hostPointSetNodeDescriptors() noexcept -> const std::array<CustomNodeDescriptor, kLbHostPointSetNodeCount>&
{
    static const auto descriptors = []
    {
        // Curve sweep also follows the time of the effect.
        const auto make = [](std::uint8_t operation, std::initializer_list<std::uint8_t> inputs, std::uint8_t width,
                             CustomNodeFunction function, CustomNodeReads reads = CustomNodeReads::Step)
        {
            auto descriptor = CustomNodeDescriptor{};
            const auto id = typeId(operation);
            std::copy(id.begin(), id.end(), descriptor.typeId);
            descriptor.abiVersion = 1;
            descriptor.reads = reads;
            descriptor.execution = CustomExecution::Parameter;
            descriptor.inputCount = static_cast<std::uint8_t>(inputs.size());
            std::copy(inputs.begin(), inputs.end(), descriptor.inputTypes);
            descriptor.outputCount = 1;
            descriptor.outputTypes[0] = width;
            descriptor.outputIsColor[0] = operation == kLbPointSetReadColor ? 1 : 0;
            descriptor.function = function;
            return descriptor;
        };
        return std::array<CustomNodeDescriptor, kLbHostPointSetNodeCount>{
            make(kLbPointSetSample, {1, 1, 1, 1}, 4, hostSample), make(kLbPointSetRead1, {4, 1}, 1, hostRead<1>),
            make(kLbPointSetRead2, {4, 1}, 2, hostRead<2>), make(kLbPointSetRead3, {4, 1}, 3, hostRead<3>),
            make(kLbPointSetRead4, {4, 1}, 4, hostRead<4>), make(kLbPointSetReadColor, {4, 1}, 4, hostRead<4>),
            make(kLbPointSetCount, {1, 1}, 1, hostCount),
            make(kLbCurveLocation, {1, 1, 1, 1}, 4, hostCurve, CustomNodeReads::Time),
            make(kLbCurveNumberLocation, {1, 1, 1, 1, 1}, 4, hostNumberedCurve, CustomNodeReads::Time)};
    }();
    return descriptors;
}

auto isHostPointSetNode(const CustomNodeDescriptor* descriptor) noexcept -> bool
{
    const auto& nodes = hostPointSetNodeDescriptors();
    return descriptor && std::any_of(nodes.begin(), nodes.end(), [&](const auto& node) { return node.function == descriptor->function; });
}
}
