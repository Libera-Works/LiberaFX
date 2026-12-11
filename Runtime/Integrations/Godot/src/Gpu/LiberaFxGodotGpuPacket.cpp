// Validation of LGPK simulation packets and the sprite Render Graph packet.
#include "LiberaFxGodotGpuManifestDetail.h"
#include "LiberaFxGodotCoordinates.h"
#include "liberafx/LbField.h"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/marshalls.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;
using liberafx::gpu::Fluid2DSettings;

auto validatePacket(const Kernel& kernel, std::uint32_t stage, std::uint32_t customStride,
    std::array<bool, kLbMaxFlowResources>& flowUsed, std::array<bool, kLbMaxFlowResources>& fieldUsed,
    std::array<bool, kLbMaxFlowResources>& depthUsed, String& error) -> Result
{
    const auto& packet = kernel.packet;
    const auto* bytes = packet.ptr();
    if (packet.size() < kLbBlockBytes || std::memcmp(bytes, "LGPK", 4) != 0) {
        return fail(error, "Missing LGPK packet header");
    }
    if (word(bytes + 4) != liberafx::gpu::kLbGpuPacketVersion) {
        return fail(error, "Godot GPU requires LGPK version 1", Result::UnsupportedBinary);
    }
    const auto count = word(bytes + 12);
    const auto registers = word(bytes + 16);
    if (word(bytes + 8) != kLbBlockBytes || word(bytes + 20) != stage ||
        word(bytes + 24) != kLbParticleStride || word(bytes + 28) != 48 ||
        word(bytes + 48) > 1 || word(bytes + 52) != customStride || word(bytes + 56) || word(bytes + 60) ||
        count < registers || count - registers > std::uint64_t{customStride} + liberafx::gpu::kLbGpuAttributeTypes.size() ||
        (std::uint64_t(count) + 1) * kLbBlockBytes != static_cast<std::uint64_t>(packet.size())) {
        return fail(error, "Invalid LGPK layout or stage");
    }
    if (registers > kLbMaxRegisters) {
        return fail(error, "Godot GPU supports at most 128 registers per LGPK kernel",
            Result::UnsupportedBinary);
    }
    auto key = std::array<std::uint8_t, 16>{};
    if (!guid(kernel.id, key)) {
        const auto digest = kernel.id.sha256_buffer();
        if (digest.size() != 32) {
            return fail(error, "Cannot verify LGPK kernel identity");
        }
        std::copy_n(digest.ptr(), key.size(), key.begin());
    }
    if (std::memcmp(key.data(), bytes + 32, key.size()) != 0) {
        return fail(error, "LGPK kernel identity does not match its declared ID");
    }

    constexpr auto attributeTypes = liberafx::gpu::kLbGpuAttributeTypes;
    constexpr auto uniformTypes = std::array{0u, 0u, 5u, 6u, 6u, 6u, 6u};
    auto types = std::array<std::uint32_t, kLbMaxRegisters>{};
    auto writes = 0u;
    auto customWrites = std::unordered_set<std::uint32_t>{};
    for (auto i = 0u; i < count; ++i) {
        const auto* instruction = bytes + kLbBlockBytes * (i + 1);
        const auto op = word(instruction);
        const auto dst = word(instruction + 4);
        const auto args = std::array{word(instruction + 8), word(instruction + 12),
            word(instruction + 16), word(instruction + 28)};
        const auto type = word(instruction + 20);
        const auto aux = word(instruction + 24);
        const auto invalid = [&](const String& detail, Result code = Result::InvalidBinary) {
            return fail(error, "LGPK instruction " + String::num_uint64(i) + ": " + detail, code);
        };
        if ((op > 43 && (op < 52 || op > 59)) || type > 6) {
            return invalid("unsupported opcode " + String::num_uint64(op) +
                " or type " + String::num_uint64(type), Result::UnsupportedBinary);
        }
        const auto basicMath = (op >= 3 && op <= 6) || (op >= 9 && op <= 11);
        auto arity = 0u;
        if (op == 14) {
            arity = lanes(type);
        } else if (op == 9 || op == 15) {
            arity = 3;
        } else if (basicMath) {
            arity = 2;
        } else if (op == 24 || op == 26 || (op >= 33 && op <= 35) || op == 37 || op == 42 || op == 43) {
            arity = 2;
        } else if (op >= 30 && op <= 32) {
            arity = 3;
        } else if (op >= 38 && op <= 40) {
            arity = 4;
        } else if (op == 54 || op == 52 || op == 53 || op == 55 || op == 57 || op == 58) {
            arity = 1;
        } else if (op == 59) {
            arity = 0;
        } else if (op == 56) {
            arity = 3;
        } else if (op >= 7) {
            arity = 1;
        }
        for (auto j = 0u; j < args.size(); ++j) {
            if (op == 41 && type == 5 && j == 3) {
                continue;
            }
            if ((j < arity && args[j] >= std::min(i, registers)) ||
                (j >= arity && args[j] != kLbMissing)) {
                return invalid("invalid or forward register reference");
            }
        }
        if ((i < registers && (op == 18 || dst != i)) ||
            (i >= registers && (op != 18 || dst != kLbMissing))) {
            return invalid("expected SSA instructions followed by stores");
        }
        const auto argType = [&](auto j) { return types[args[j]]; };
        auto valid = false;
        if (op == 0) {
            valid = aux == 0 && (type != 3 || word(instruction + 48) <= 1);
        } else if (op == 1 || op == 18) {
            valid = liberafx::gpu::validGpuAttribute(aux, type, customStride);
            if (valid && op == 18) {
                valid = argType(0) == type && (aux < attributeTypes.size() ? (writes & (1u << aux)) == 0 : customWrites.count(aux) == 0);
                if (aux < attributeTypes.size()) writes |= 1u << aux; else customWrites.insert(aux);
            }
        } else if (op == 2) {
            // 12 particle index, 22 quality tier (#109): Float.
            // #128 Owner Discontinuity (FieldMappings rows 16-21): 24-26 Float, 27 Offset Float3, 28-31 Delta Matrix rows Float4.
            valid = aux == 12 || aux == 22 || (aux >= 24 && aux <= 26) ? type == 0 : aux == 27 ? type == 5 :
                aux >= 28 && aux <= 31 ? type == 6 : aux < uniformTypes.size() && type == uniformTypes[aux];
        } else if (basicMath || op == 24 || op == 26 || op == 30 || op == 31) {
            valid = aux == 0 && ((op == 26 || op == 30 || op == 31) ? isFloat(type) : type != 3);
            auto exact = false;
            for (auto j = 0u; j < arity; ++j) {
                exact |= argType(j) == type;
                valid &= argType(j) == type || (argType(j) == 0 && isFloat(type));
            }
            valid &= exact;
        } else if (op == 7 || op == 8) {
            valid = aux == 0 && isFloat(type) && argType(0) == type;
        } else if (op == 12) {
            valid = aux == 0 && type >= 4 && argType(0) == type;
        } else if (op == 13) {
            valid = aux == 0 && type == 0 && argType(0) >= 4;
        } else if (op == 14) {
            valid = aux == 0 && type >= 4;
            for (auto j = 0u; j < arity; ++j) {
                valid &= argType(j) == 0;
            }
        } else if (op == 15) {
            valid = aux == 0 && argType(0) == 3 && argType(1) == type && argType(2) == type;
        } else if (op == 16) {
            valid = aux == 0 && type == 0 && argType(0) == 2;
        } else if (op == 17) {
            valid = type == 0 && argType(0) >= 4 && aux < lanes(argType(0));
        } else if (op == 19 || op == 25) {
            valid = aux == 0 && type != 3 && argType(0) == type;
        } else if ((op >= 20 && op <= 23) || (op >= 27 && op <= 29) || op == 36) {
            valid = aux == 0 && isFloat(type) && argType(0) == type;
        } else if (op == 32) {
            valid = aux == 0 && isFloat(type) && argType(0) == type &&
                argType(1) == 4 && argType(2) == 4;
        } else if (op == 33) {
            valid = aux == 0 && type == 0 && argType(0) >= 4 && argType(0) == argType(1);
        } else if (op == 34) {
            valid = aux == 0 && type == 5 && argType(0) == 5 && argType(1) == 5;
        } else if (op == 35) {
            valid = aux == 0 && type == 0 && isFloat(argType(0)) && argType(0) == argType(1);
        } else if (op == 37) {
            valid = aux == 0 && type == 0 && argType(0) == 5 && argType(1) == 2;
        } else if (op == 41) {
            valid = (type == 4 || type == 5) && argType(0) == type && aux < flowUsed.size();
            if (valid && type == 5) {
                auto axes = args[3];
                auto u = axes & 3u;
                auto v = (axes >> 2) & 3u;
                valid = (axes & ~0xfu) == 0 && u < 3 && v < 3 && u != v;
            }
            if (valid) {
                flowUsed[aux] = true;
            }
        } else if (op == 42 || op == 43) {
            valid = aux == 0 && type == 3 && argType(0) == 0 && argType(1) == 0;
        } else if (op == 52 || op == 53) {
            // Sample Field / Field Inside (#82): a Float3 simulation-space position into a Field2D slot.
            // Integer0 = channel | outOfBounds << 4 | nearest << 8 | Fluid 3D volume << 9.
            const auto encoding = word(instruction + 48);
            valid = aux < fieldUsed.size() && argType(0) == 5 && (op == 53 ? type == 3 : isFloat(type)) &&
                (encoding & ~0x3ffu) == 0 && (encoding & 15u) != 1u && (encoding & 15u) <= 3u && ((encoding >> 4) & 15u) <= 2u;
            if (valid) fieldUsed[aux] = true;
        } else if (op == 54) {
            // World Field (W6-1): a Float3 effect-space position; aux = Field index, Integer0 = output selector.
            const auto selector = word(instruction + 48);
            // 4, 7, 10, 14, 20 are Float3; 23 (#103 carried colour) is Float4.
            const auto vector = selector == 4 || selector == 7 || selector == 10 || selector == 14 || selector == 20;
            valid = aux < 4096u && argType(0) == 5 && type == (selector == 23 ? 6u : vector ? 5u : 0u) &&
                (selector <= 4 || selector == 7 || selector == 10 || selector == 13 || selector == 14 ||
                 (selector >= 17 && selector <= 20) || selector == 23);
        } else if (op >= 57 && op <= 59) {
            // Point Sets: aux = set index (Sample, Count), Integer0 = domain or attribute, Float0 = random stream.
            const auto selector = word(instruction + 48);
            const auto stream = floatWord(instruction + 32);
            // #105 curve picks: 2 curve, 3 sweep (Float0 = duration), 4 uniform; reads 6 Binormal, 7 Scale.
            if (op == 57) valid = aux < 64u && selector <= 4 && type == 6 && argType(0) == 0 &&
                (selector <= 1 ? stream >= 0.0f && stream <= 1000.0f : selector == 3 ? stream > 0.0f && std::isfinite(stream) : stream == 0.0f);
            else if (op == 58) valid = aux == 0 && selector <= 7 && argType(0) == 6 &&
                type == (selector <= 1 || selector >= 6 ? 5u : selector == 3 || selector == 4 ? 4u : 6u);
            else valid = aux < 64u && selector <= 1 && type == 0;
        } else if (op == 55 || op == 56) {
            // Scene Depth (W7c): aux = the SceneDepth slot, Integer0 = output, Float0 = thickness.
            const auto selector = word(instruction + 48);
            const auto vector = op == 55 ? selector == 4 || selector == 7 : selector <= 1;
            const auto thickness = floatWord(instruction + 32);
            valid = aux < depthUsed.size() && argType(0) == 5 && (op == 55 || (argType(1) == 5 && argType(2) == 5)) &&
                (op == 55 ? selector == 1 || selector == 2 || selector == 4 || selector == 7 : selector <= 2) &&
                type == (vector ? 5u : 0u) && std::isfinite(thickness) && thickness > 0.0f;
            if (valid) depthUsed[aux] = true;
        } else if (op >= 38 && op <= 40) {
            valid = aux == 0 && type == (op == 40 ? 5u : 0u) && argType(0) == 5 &&
                argType(1) == 2 && argType(2) == 1 && argType(3) == 0;
            if (valid) {
                const auto* octaves = bytes + kLbBlockBytes * (args[2] + 1);
                const auto* gain = bytes + kLbBlockBytes * (args[3] + 1);
                if (word(octaves) == 0) {
                    const auto value = word(octaves + 48);
                    valid &= value >= 1 && value <= 8;
                }
                if (word(gain) == 0) {
                    const auto value = floatWord(gain + 32);
                    valid &= value >= 0.0f && value <= 1.0f;
                }
            }
        }
        if (!valid) {
            return invalid("invalid operand type, attribute/uniform slot, or store");
        }
        for (auto j = 0u; j < 4u; ++j) {
            const auto floatBits = word(instruction + 32 + j * 4);
            const auto integerBits = word(instruction + 48 + j * 4);
            if (op == 0 && isFloat(type) && j < lanes(type)) {
                if (integerBits || (floatBits & 0x7f800000u) == 0x7f800000u) {
                    return invalid("invalid float immediate");
                }
            } else if (op == 41 && type == 5) {
                auto value = floatWord(instruction + 32 + j * 4);
                if ((j == 0 ? integerBits > 2 : integerBits != 0) || !std::isfinite(value) || (j >= 2 && value <= 0.0f)) {
                    return invalid("invalid FlowMap world bounds");
                }
            } else if (op == 54) {
                if (floatBits || (j > 0 && integerBits)) return invalid("nonzero inactive immediate fields");
            } else if (op == 55 || op == 56) {
                if (j > 0 && (floatBits || integerBits)) return invalid("nonzero inactive immediate fields");
            } else if (op >= 57 && op <= 59) {
                if ((j > 0 && (floatBits || integerBits)) || (op != 57 && floatBits)) return invalid("nonzero inactive immediate fields");
            } else if (op == 52 || op == 53) {
                // The default value (outside the field) and the encoding, checked above.
                if ((floatBits & 0x7f800000u) == 0x7f800000u || (j > 0 && integerBits)) return invalid("invalid field default value");
            } else if (floatBits || (integerBits && !((op == 0 && !isFloat(type) && j == 0) || (op == 41 && j == 0 && integerBits <= 2)))) {
                return invalid("nonzero inactive immediate fields");
            }
        }
        if (i < registers) {
            types[i] = type;
        }
    }
    if (word(bytes + 48) != std::uint32_t(stage == 1 && (writes & (1u << 5)) == 0)) {
        return fail(error, "LGPK default age flag disagrees with stores");
    }
    return Result::Ok;
}

auto readRenderGraph(const Dictionary& renderer, EmitterConfig& emitter, String& error) -> Result
{
    auto graph = Dictionary{};
    auto outputs = Array{};
    if (!object(renderer.get("renderGraph", Variant{}), graph) || !array(graph, "outputs", outputs))
    {
        return fail(error, "A GPU sprite renderer requires its compiled Render Graph");
    }
    const auto encoded = text(graph, "base64");
    const auto stride = number(graph, "stride");
    auto* marshalls = Marshalls::get_singleton();
    if (encoded.is_empty() || encoded.length() > 1024 * 1024 || !std::isfinite(stride) || stride < 1 || stride > 64 ||
        stride != std::floor(stride) || !marshalls)
    {
        return fail(error, "A GPU sprite renderer requires its compiled Render Graph");
    }
    emitter.renderPacket = marshalls->base64_to_raw(encoded);
    if (marshalls->raw_to_base64(emitter.renderPacket) != encoded)
    {
        return fail(error, "Invalid Base64 GPU Render Graph packet");
    }
    emitter.renderStride = static_cast<std::uint32_t>(stride);
    const auto* bytes = emitter.renderPacket.ptr();
    const auto size = static_cast<std::uint64_t>(emitter.renderPacket.size());
    const auto count = size >= kLbBlockBytes ? word(bytes + 12) : 0u;
    const auto registers = size >= kLbBlockBytes ? word(bytes + 16) : 0u;
    if (size < kLbBlockBytes || std::memcmp(bytes, "LGPK", 4) != 0 || word(bytes + 8) != kLbBlockBytes || word(bytes + 20) != 2 ||
        count == 0 || count > 8192 || registers == 0 || registers > 8192 || size != kLbBlockBytes + std::uint64_t{count} * kLbBlockBytes)
    {
        return fail(error, "Invalid GPU Render Graph packet");
    }
    auto writes = 0u;
    for (auto n = 0u; n < count; ++n)
    {
        const auto* instruction = bytes + kLbBlockBytes * (n + 1);
        const auto op = word(instruction), dst = word(instruction + 4), type = word(instruction + 20), aux = word(instruction + 24);
        const auto knownOp = op <= 36 || op == 42 || op == 43;
        auto references = true;
        for (const auto offset : {8u, 12u, 16u, 28u})
        {
            const auto reference = word(instruction + offset);
            references &= reference == kLbMissing || reference < registers;
        }
        const auto width = type >= 4 && type <= 6 ? type - 2 : 1u;
        if (!knownOp || !references || type > 6 || (op != 18 && dst >= registers) ||
            (op == 1 && aux > 11) || (op == 2 && aux != 1 && (aux < 13 || aux > 23)) ||
            (op == 18 && aux + width > emitter.renderStride))
        {
            return fail(error, "GPU Render Graph packet contains an unsupported instruction", Result::UnsupportedBinary);
        }
        writes += op == 18 ? 1u : 0u;
    }
    if (emitter.metaball)
    {
        auto mbFound = std::array<bool, 4>{};
        const auto mbNames = std::array<const char*, 4>{"position", "radius", "weight", "color"};
        const auto mbWidths = std::array<std::uint32_t, 4>{3u, 1u, 1u, 4u};
        for (auto i = 0; i < outputs.size(); ++i)
        {
            auto output = Dictionary{};
            if (!object(outputs[i], output)) return fail(error, "Invalid GPU Render Graph output");
            const auto id = text(output, "id");
            const auto offset = number(output, "offset"), width = number(output, "width");
            if (!std::isfinite(offset) || offset < 0 || offset != std::floor(offset) ||
                !std::isfinite(width) || width < 1 || offset + width > emitter.renderStride)
                return fail(error, "Invalid GPU Render Graph output layout");
            auto matched = false;
            for (auto slot = 0; slot < 4; ++slot)
            {
                if (id != mbNames[slot]) continue;
                if (width != mbWidths[slot] || mbFound[slot])
                    return fail(error, "GPU metaball Render Graph output does not match its contract");
                emitter.renderSlots[slot] = static_cast<std::uint32_t>(offset);
                mbFound[slot] = true;
                matched = true;
                break;
            }
            if (!matched) return fail(error, "GPU metaball Render Graph output does not match its contract");
        }
        for (const auto ok : mbFound) if (!ok || writes == 0)
            return fail(error, "GPU metaball Render Graph lacks a required output");
        return Result::Ok;
    }
    if (emitter.model)
    {
        // Model contract: position, xAxis, yAxis, zAxis, scale (3 lanes) and color (4).
        auto modelFound = std::array<bool, 6>{};
        const auto modelNames = std::array<const char*, 6>{"position", "xAxis", "yAxis", "zAxis", "scale", "color"};
        for (auto index = 0; index < outputs.size(); ++index)
        {
            auto output = Dictionary{};
            if (!object(outputs[index], output)) return fail(error, "Invalid GPU Render Graph output layout");
            const auto id = text(output, "id");
            const auto offset = number(output, "offset");
            const auto lanes = number(output, "width");
            if (!std::isfinite(offset) || !std::isfinite(lanes) || offset < 0 || lanes < 1 ||
                offset != std::floor(offset) || offset + lanes > stride)
                return fail(error, "Invalid GPU Render Graph output layout");
            for (auto slot = 0u; slot < modelNames.size(); ++slot)
            {
                if (id != modelNames[slot]) continue;
                if (modelFound[slot] || lanes != (slot == 5 ? 4.0 : 3.0))
                    return fail(error, "GPU Render Graph output does not match the Model contract");
                modelFound[slot] = true;
                emitter.modelSlots[slot] = static_cast<std::uint32_t>(offset);
            }
        }
        if (writes == 0 || std::find(modelFound.begin(), modelFound.end(), false) != modelFound.end())
            return fail(error, "A GPU model Render Graph must declare position, xAxis, yAxis, zAxis, scale and color");
        return Result::Ok;
    }
    auto found = std::array<bool, 5>{};
    const auto names = std::array<const char*, 5>{"position", "right", "up", "size", "color"};
    for (auto index = 0; index < outputs.size(); ++index)
    {
        auto output = Dictionary{};
        if (!object(outputs[index], output))
        {
            return fail(error, "Invalid GPU Render Graph output layout");
        }
        const auto id = text(output, "id");
        const auto offset = number(output, "offset");
        const auto lanes = number(output, "width");
        if (!std::isfinite(offset) || !std::isfinite(lanes) || offset < 0 || lanes < 1 ||
            offset != std::floor(offset) || offset + lanes > stride)
        {
            return fail(error, "Invalid GPU Render Graph output layout");
        }
        for (auto slot = 0u; slot < names.size(); ++slot)
        {
            if (id != names[slot]) continue;
            if (found[slot] || lanes != (slot == 3 ? 2.0 : slot == 4 ? 4.0 : 3.0))
            {
                return fail(error, "GPU Render Graph output does not match the Sprite contract");
            }
            found[slot] = true;
            emitter.renderSlots[slot] = static_cast<std::uint32_t>(offset);
        }
    }
    if (writes == 0 || std::find(found.begin(), found.end(), false) != found.end())
    {
        return fail(error, "A GPU sprite Render Graph must declare position, right, up, size and color");
    }
    return Result::Ok;
}

auto readFieldContract(const Dictionary& resource, std::uint32_t& encoding, std::uint32_t& components, bool& volume, String& error) -> Result
{
    auto field = Dictionary{};
    auto provider = Dictionary{};
    if (!object(resource.get("field", Variant{}), field) || !object(field.get("provider", Variant{}), provider) ||
        text(field, "semantic").is_empty() || text(field, "valueType").is_empty() || text(field, "unit").is_empty() ||
        text(field, "backend").is_empty() || text(provider, "outputId").is_empty())
        return fail(error, "Field2D resources require a field contract with a provider");
    const auto index = [](const String& value, std::initializer_list<const char*> names, bool optional) {
        if (optional && value.is_empty()) return 0;
        auto position = 0;
        for (const auto* name : names) {
            if (value == name) return position;
            ++position;
        }
        return -1;
    };
    const auto semantic = index(text(field, "semantic"),
        {"Custom", "Velocity", "Density", "Temperature", "Distance", "Direction", "Tangent", "Influence"}, false);
    const auto type = index(text(field, "valueType"), {"Scalar", "Vector2", "Vector3", "Vector4"}, false);
    const auto unit = index(text(field, "unit"), {"None", "Normalized", "Metres", "MetresPerSecond", "Kelvin"}, false);
    const auto sampling = index(text(field, "sampling"), {"Linear", "Nearest"}, true);
    const auto policy = index(text(field, "outOfBounds"), {"Clamp", "Zero", "Default"}, true);
    // Fluid 3D volume outputs (VolumeVelocity / VolumeDensity / VolumeTemperature) read the Published grid.
    volume = text(provider, "outputId").begins_with("Volume");
    const auto output = volume ? text(provider, "outputId").substr(6) : text(provider, "outputId");
    const auto channel = output == "Velocity" ? 0 : output == "Density" ? 2 : output == "Temperature" ? 3 : -1;
    if (semantic < 0 || type < 0 || unit < 0 || sampling < 0 || policy < 0 || channel < 0)
        return fail(error, "Unknown field semantic, type, unit, policy or provider output");
    const auto time = text(field, "time");
    if (text(field, "backend") != "Gpu" || (!time.is_empty() && time != "CurrentFrame"))
        return fail(error, "GPU particles read current-frame GPU fields only; previous-frame and CPU fields are not supported here");
    auto descriptor = liberafx::field::Descriptor{};
    descriptor.semantic = static_cast<liberafx::field::Semantic>(semantic);
    descriptor.valueType = static_cast<liberafx::field::ValueType>(type + 1);
    descriptor.unit = static_cast<liberafx::field::Unit>(unit);
    descriptor.sampling = static_cast<liberafx::field::Sampling>(sampling);
    descriptor.outOfBounds = static_cast<liberafx::field::OutOfBounds>(policy);
    components = static_cast<std::uint32_t>(liberafx::field::components(descriptor.valueType));
    if (!liberafx::field::validDescriptor(descriptor) ||
        (channel == 0 ? (volume ? components != 3 : components != 2 && components != 3) : components != 1))
        return fail(error, "Field contract and provider output disagree");
    encoding = static_cast<std::uint32_t>(channel) | static_cast<std::uint32_t>(policy) << 4 | static_cast<std::uint32_t>(sampling) << 8 |
        (volume ? 1u << 9 : 0u);
    return Result::Ok;
}

} // namespace liberafx::godot_adapter::gpu_detail
