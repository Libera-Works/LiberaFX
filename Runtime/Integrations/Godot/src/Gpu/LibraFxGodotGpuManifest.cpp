#include "LibraFxGodotGpuInternal.h"
#include "LibraFxGodotCoordinates.h"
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

auto fail(String& error, const String& detail, Result result) -> Result
{
    error = detail;
    return result;
}

auto text(const Dictionary& dictionary, const char* key) -> String
{
    const auto value = dictionary.get(key, Variant{});
    if (value.get_type() != Variant::STRING) {
        return {};
    }
    return value.operator String();
}

auto number(const Variant& value) -> double
{
    if (value.get_type() != Variant::FLOAT && value.get_type() != Variant::INT) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    return static_cast<double>(value);
}

auto number(const Dictionary& dictionary, const char* key) -> double
{
    return number(dictionary.get(key, Variant{}));
}

auto textKey(const String& name) -> std::string
{
    const auto utf8 = name.utf8();
    return {utf8.get_data(), static_cast<std::size_t>(utf8.length())};
}

auto noNul(const String& value) -> bool
{
    for (auto i = std::int64_t{}; i < value.length(); ++i) {
        if (value[i] == 0) {
            return false;
        }
    }
    return true;
}

auto token(const String& name) -> bool
{
    return !name.is_empty() && name.length() <= 128 && noNul(name);
}

auto object(const Variant& value, Dictionary& out) -> bool
{
    if (value.get_type() != Variant::DICTIONARY) {
        return false;
    }
    out = value;
    return true;
}

auto array(const Dictionary& dictionary, const char* key, Array& out) -> bool
{
    const auto value = dictionary.get(key, Variant{});
    if (value.get_type() != Variant::ARRAY) {
        return false;
    }
    out = value;
    return true;
}

auto parseJson(const Bytes& bytes) -> Variant
{
    return JSON::parse_string(String::utf8(reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::int64_t>(bytes.size())));
}

auto hexDigit(char32_t c) -> int
{
    if (c >= '0' && c <= '9') {
        return static_cast<int>(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return static_cast<int>(c - 'a') + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return static_cast<int>(c - 'A') + 10;
    }
    return -1;
}

auto guid(const String& name, std::array<std::uint8_t, 16>& out) -> bool
{
    // Exported node UUIDs are canonical D strings. The kernel ID may also be
    // a .NET N GUID, or an arbitrary named ID (encoded as SHA-256 prefix).
    const auto dashed = name.length() == 36;
    if (!dashed && name.length() != 32) {
        return false;
    }
    auto index = 0;
    for (auto lane = 0; lane < 16; ++lane) {
        if (dashed && (lane == 4 || lane == 6 || lane == 8 || lane == 10)) {
            if (name[index++] != '-') {
                return false;
            }
        }
        const auto high = hexDigit(name[index++]);
        const auto low = hexDigit(name[index++]);
        if (high < 0 || low < 0) {
            return false;
        }
        out[lane] = static_cast<std::uint8_t>((high << 4) | low);
    }
    return true;
}

auto nodeId(const String& value, std::array<std::uint8_t, 16>& out) -> bool
{
    return value.length() == 36 && guid(value, out) &&
        std::any_of(out.begin(), out.end(), [](auto byte) { return byte != 0; });
}

auto word(const std::uint8_t* bytes) -> std::uint32_t
{
    return std::uint32_t(bytes[0]) | (std::uint32_t(bytes[1]) << 8) |
        (std::uint32_t(bytes[2]) << 16) | (std::uint32_t(bytes[3]) << 24);
}

auto floatWord(const std::uint8_t* bytes) -> float
{
    const auto bits = word(bytes);
    auto value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void putWord(std::uint8_t* bytes, std::uint32_t value)
{
    for (auto i = 0u; i < 4u; ++i) {
        bytes[i] = static_cast<std::uint8_t>(value >> (i * 8));
    }
}

void putFloat(std::uint8_t* bytes, float value)
{
    auto bits = std::uint32_t{};
    std::memcpy(&bits, &value, sizeof(value));
    putWord(bytes, bits);
}

auto isFloat(std::uint32_t type) -> bool { return type == 0 || (type >= 4 && type <= 6); }
auto lanes(std::uint32_t type) -> std::uint32_t { return type >= 4 ? type - 2 : 1; }

auto validatePacket(const Kernel& kernel, std::uint32_t stage, std::uint32_t customStride,
    std::array<bool, maxFlowResources>& flowUsed, String& error) -> Result
{
    const auto& packet = kernel.packet;
    const auto* bytes = packet.ptr();
    if (packet.size() < blockBytes || std::memcmp(bytes, "LGPK", 4) != 0) {
        return fail(error, "Missing LGPK packet header");
    }
    if (word(bytes + 4) != 1 && word(bytes + 4) != 2) {
        return fail(error, "Godot GPU requires LGPK version 1 or 2", Result::UnsupportedBinary);
    }
    const auto count = word(bytes + 12);
    const auto registers = word(bytes + 16);
    if (word(bytes + 8) != blockBytes || word(bytes + 20) != stage ||
        word(bytes + 24) != particleStride || word(bytes + 28) != 48 ||
        word(bytes + 48) > 1 || word(bytes + 52) != customStride || (word(bytes + 4) == 1 && customStride) || word(bytes + 56) || word(bytes + 60) ||
        count < registers || count - registers > std::uint64_t{customStride} + liberafx::gpu::kGpuAttributeTypes.size() ||
        (std::uint64_t(count) + 1) * blockBytes != static_cast<std::uint64_t>(packet.size())) {
        return fail(error, "Invalid LGPK layout or stage");
    }
    if (registers > maxRegisters) {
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

    constexpr auto attributeTypes = liberafx::gpu::kGpuAttributeTypes;
    constexpr auto uniformTypes = std::array{0u, 0u, 5u, 6u, 6u, 6u, 6u};
    auto types = std::array<std::uint32_t, maxRegisters>{};
    auto writes = 0u;
    auto customWrites = std::unordered_set<std::uint32_t>{};
    for (auto i = 0u; i < count; ++i) {
        const auto* instruction = bytes + blockBytes * (i + 1);
        const auto op = word(instruction);
        const auto dst = word(instruction + 4);
        const auto args = std::array{word(instruction + 8), word(instruction + 12),
            word(instruction + 16), word(instruction + 28)};
        const auto type = word(instruction + 20);
        const auto aux = word(instruction + 24);
        const auto invalid = [&](const String& detail, Result code = Result::InvalidBinary) {
            return fail(error, "LGPK instruction " + String::num_uint64(i) + ": " + detail, code);
        };
        if (op == 52 || op == 53) {
            return fail(error, "Fields (Sample Field / Field Inside) run on the Unreal GPU backend first; Godot does not support them yet",
                Result::UnsupportedBinary);
        }
        if ((op > 43 && op != 54) || type > 6) {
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
        } else if (op == 54) {
            arity = 1;
        } else if (op >= 7) {
            arity = 1;
        }
        for (auto j = 0u; j < args.size(); ++j) {
            if (op == 41 && type == 5 && j == 3) {
                continue;
            }
            if ((j < arity && args[j] >= std::min(i, registers)) ||
                (j >= arity && args[j] != missing)) {
                return invalid("invalid or forward register reference");
            }
        }
        if ((i < registers && (op == 18 || dst != i)) ||
            (i >= registers && (op != 18 || dst != missing))) {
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
            valid = aux == 12 ? type == 0 : aux < uniformTypes.size() && type == uniformTypes[aux];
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
        } else if (op == 54) {
            // World Field (W6-1): a Float3 effect-space position; aux = Field index, Integer0 = output selector.
            const auto selector = word(instruction + 48);
            const auto vector = selector == 4 || selector == 7 || selector == 10 || selector == 14;
            valid = aux < 4096u && argType(0) == 5 && type == (vector ? 5u : 0u) &&
                (selector <= 4 || selector == 7 || selector == 10 || selector == 13 || selector == 14 ||
                 (selector >= 17 && selector <= 19));
        } else if (op >= 38 && op <= 40) {
            valid = aux == 0 && type == (op == 40 ? 5u : 0u) && argType(0) == 5 &&
                argType(1) == 2 && argType(2) == 1 && argType(3) == 0;
            if (valid) {
                const auto* octaves = bytes + blockBytes * (args[2] + 1);
                const auto* gain = bytes + blockBytes * (args[3] + 1);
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

auto readContainerManifest(const Bytes& containers, const Bytes& manifest,
    std::vector<std::array<std::uint8_t, 16>>& ids, Array& programs,
    Array& fluidPrograms, String& error) -> Result
{
    if (!containers.empty()) {
        const auto value = parseJson(containers);
        if (value.get_type() != Variant::ARRAY) {
            return fail(error, "Invalid GPU container snapshots");
        }
        const Array snapshots = value;
        if (snapshots.size() > 16) {
            return fail(error, "More than 16 GPU containers in one scope");
        }
        for (auto i = 0; i < snapshots.size(); ++i) {
            auto snapshot = Dictionary{};
            auto id = std::array<std::uint8_t, 16>{};
            if (!object(snapshots[i], snapshot) || !nodeId(text(snapshot, "id"), id) ||
                std::find(ids.begin(), ids.end(), id) != ids.end()) {
                return fail(error, "Invalid or duplicate GPU container ID");
            }
            ids.push_back(id);
        }
    }
    if (!manifest.empty()) {
        auto outer = Dictionary{};
        if (!object(parseJson(manifest), outer) || number(outer, "version") != 4 ||
            !array(outer, "programs", programs)) {
            return fail(error, "Invalid current GPU program manifest", Result::UnsupportedBinary);
        }
        if (outer.has("fluid3DPrograms")) {
            // Fluid 3D runs on Unreal first (docs/design/fluid-3d.md); Godot follows in W8.
            return fail(error, "Fluid 3D is not supported by the Godot SDK yet", Result::UnsupportedBinary);
        }
        if (outer.has("fluidPrograms") && !array(outer, "fluidPrograms", fluidPrograms)) {
            return fail(error, "GPU fluidPrograms must be an array");
        }
    }
    if (static_cast<std::size_t>(programs.size() + fluidPrograms.size()) != ids.size()) {
        return fail(error, "GPU program manifest does not match the container snapshots");
    }
    return Result::Ok;
}

auto readDrawMatrices(const Bytes& renderConfig, const std::vector<NodeId>& ids,
    std::vector<std::pair<NodeId, MatrixRows>>& bindings, String& error, const char* field = "gpuDrawTransforms") -> Result
{
    if (renderConfig.empty()) {
        return Result::Ok;
    }
    auto configuration = Dictionary{};
    if (!object(parseJson(renderConfig), configuration)) {
        return fail(error, "Invalid render configuration");
    }
    if (configuration.has(field)) {
        auto transforms = Array{};
        if (!array(configuration, field, transforms) ||
            static_cast<std::size_t>(transforms.size()) > ids.size()) {
            return fail(error, "Invalid GPU draw Matrix bindings");
        }
        for (auto i = 0; i < transforms.size(); ++i) {
            auto binding = Dictionary{};
            auto id = NodeId{};
            auto rows = Array{};
            if (!object(transforms[i], binding) || !nodeId(text(binding, "nodeId"), id) ||
                std::find(ids.begin(), ids.end(), id) == ids.end() ||
                std::any_of(bindings.begin(), bindings.end(), [&](const auto& entry) { return entry.first == id; }) ||
                !array(binding, "rowNodeIds", rows) || rows.size() != 4) {
                return fail(error, "Invalid GPU draw Matrix emitter or rows");
            }
            auto rowIds = MatrixRows{};
            for (auto row = 0; row < 4; ++row) {
                if (rows[row].get_type() != Variant::STRING || !nodeId(String(rows[row]), rowIds[row])) {
                    return fail(error, "Invalid GPU draw Matrix row identity");
                }
            }
            bindings.emplace_back(id, rowIds);
        }
    }
    return Result::Ok;
}

auto unsignedSetting(const Dictionary& settings, const char* key, std::uint32_t& output) -> bool
{
    const auto numeric = number(settings.get(key, Variant{}));
    if (!std::isfinite(numeric) || numeric < 0 ||
        numeric > std::numeric_limits<std::uint32_t>::max() || std::floor(numeric) != numeric) {
        return false;
    }
    output = static_cast<std::uint32_t>(numeric);
    return true;
}

auto floatSetting(const Dictionary& settings, const char* key, float& output) -> bool
{
    const auto value = number(settings, key);
    if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) {
        return false;
    }
    output = static_cast<float>(value);
    return true;
}

auto readFluid2DSettings(const Dictionary& values, Fluid2DSettings& settings,
    String& detail) -> bool
{
    auto optionalCount = values.has("vorticity") ? 1 : 0;
    for (const auto* key : {"model", "gravity", "initialWaterDepth", "maximumWaterSpeed", "fuelBurnRate",
        "ignitionTemperature", "heatYield", "coolingRate", "sourceTemperature", "forces"})
    {
        optionalCount += values.has(key) ? 1 : 0;
    }
    if (values.size() != 22 + optionalCount) {
        detail = "Fluid2D settings have missing or unknown properties";
        return false;
    }
    const auto invalid = [&](const char* key) {
        detail = "Invalid Fluid2D setting: " + String::utf8(key);
        return false;
    };
    auto sourceEnabled = values.get("sourceEnabled", Variant{});
    if (!unsignedSetting(values, "version", settings.version)) return invalid("version");
    if (!unsignedSetting(values, "width", settings.width)) return invalid("width");
    if (!unsignedSetting(values, "height", settings.height)) return invalid("height");
    if (!unsignedSetting(values, "pressureIterations", settings.pressureIterations))
        return invalid("pressureIterations");
    if (!unsignedSetting(values, "maximumSubsteps", settings.maximumSubsteps))
        return invalid("maximumSubsteps");
    if (!floatSetting(values, "domainWidth", settings.domainWidth)) return invalid("domainWidth");
    if (!floatSetting(values, "domainHeight", settings.domainHeight)) return invalid("domainHeight");
    if (!floatSetting(values, "maximumStep", settings.maximumStep)) return invalid("maximumStep");
    if (!floatSetting(values, "velocityDissipation", settings.velocityDissipation))
        return invalid("velocityDissipation");
    if (!floatSetting(values, "densityDissipation", settings.densityDissipation))
        return invalid("densityDissipation");
    if (sourceEnabled.get_type() != Variant::BOOL) return invalid("sourceEnabled");
    if (!floatSetting(values, "sourceX", settings.sourceX)) return invalid("sourceX");
    if (!floatSetting(values, "sourceY", settings.sourceY)) return invalid("sourceY");
    if (!floatSetting(values, "sourceRadius", settings.sourceRadius)) return invalid("sourceRadius");
    if (!floatSetting(values, "sourceDensity", settings.sourceDensity)) return invalid("sourceDensity");
    if (!floatSetting(values, "sourceVelocityX", settings.sourceVelocityX))
        return invalid("sourceVelocityX");
    if (!floatSetting(values, "sourceVelocityY", settings.sourceVelocityY))
        return invalid("sourceVelocityY");
    if (!floatSetting(values, "buoyancy", settings.buoyancy)) return invalid("buoyancy");
    if (!floatSetting(values, "colorR", settings.colorR)) return invalid("colorR");
    if (!floatSetting(values, "colorG", settings.colorG)) return invalid("colorG");
    if (!floatSetting(values, "colorB", settings.colorB)) return invalid("colorB");
    if (!floatSetting(values, "colorA", settings.colorA)) return invalid("colorA");
    settings.vorticity = 0;
    if (values.has("vorticity") && !floatSetting(values, "vorticity", settings.vorticity))
        return invalid("vorticity");
    if (values.has("model"))
    {
        const auto model = text(values, "model");
        if (model == "Smoke") settings.model = 0;
        else if (model == "FreeSurface") settings.model = 1;
        else if (model == "ShallowWater") settings.model = 2;
        else if (model == "Combustion") settings.model = 3;
        else return invalid("model");
    }
    for (auto [key, target] : {std::pair{"gravity", &settings.gravity},
        {"initialWaterDepth", &settings.initialWaterDepth}, {"maximumWaterSpeed", &settings.maximumWaterSpeed},
        {"fuelBurnRate", &settings.fuelBurnRate}, {"ignitionTemperature", &settings.ignitionTemperature},
        {"heatYield", &settings.heatYield}, {"coolingRate", &settings.coolingRate}, {"sourceTemperature", &settings.sourceTemperature}})
    {
        if (values.has(key) && !floatSetting(values, key, *target))
        {
            return invalid(key);
        }
    }
    settings.forceCount = 0;
    if (values.has("forces"))
    {
        auto forces = Array{};
        if (!array(values, "forces", forces) || forces.size() > 8)
        {
            return invalid("forces");
        }
        auto forceIds = std::vector<NodeId>{};
        for (auto index = 0; index < forces.size(); ++index)
        {
            auto force = Dictionary{};
            auto id = NodeId{};
            auto& node = settings.forces[index];
            if (!object(forces[index], force) || force.size() != 10 + (force.has("inputA") ? 1 : 0) + (force.has("inputB") ? 1 : 0) || !nodeId(text(force, "id"), id) ||
                std::find(forceIds.begin(), forceIds.end(), id) != forceIds.end())
            {
                return invalid("forces.id");
            }
            const auto kind = text(force, "kind");
            if (kind == "Acceleration") node.kind = 0;
            else if (kind == "Noise") node.kind = 1;
            else if (kind == "CurlNoise") node.kind = 2;
            else if (kind == "CellPosition") node.kind = 3;
            else if (kind == "Time") node.kind = 4;
            else if (kind == "Density") node.kind = 5;
            else if (kind == "Temperature") node.kind = 6;
            else if (kind == "Add") node.kind = 7;
            else if (kind == "Multiply") node.kind = 8;
            else if (kind == "Sine") node.kind = 9;
            else if (kind == "Smoothstep") node.kind = 10;
            else return invalid("forces.kind");
            for (auto [key, target] : {std::pair{"inputA", &node.inputA}, {"inputB", &node.inputB}})
            {
                if (!force.has(key))
                {
                    continue;
                }
                auto reference = NodeId{};
                if (!nodeId(text(force, key), reference))
                {
                    return invalid("forces.input");
                }
                const auto found = std::find(forceIds.begin(), forceIds.end(), reference);
                if (found == forceIds.end() || std::distance(forceIds.begin(), found) >= index)
                {
                    return invalid("forces.input must reference an earlier node");
                }
                *target = static_cast<std::uint32_t>(std::distance(forceIds.begin(), found) + 1);
            }
            forceIds.push_back(id);
            if (!floatSetting(force, "x", node.x) || !floatSetting(force, "y", node.y) ||
                !floatSetting(force, "strength", node.strength) || !floatSetting(force, "frequency", node.frequency) ||
                !floatSetting(force, "roughness", node.roughness) || !floatSetting(force, "animationSpeed", node.animationSpeed) ||
                !unsignedSetting(force, "seed", node.seed) || !unsignedSetting(force, "octaves", node.octaves))
            {
                return invalid("forces.parameters");
            }
        }
        settings.forceCount = static_cast<std::uint32_t>(forces.size());
    }
    if (!liberafx::gpu::validFluid2DSettings(settings)) {
        detail = "Fluid2D settings are outside supported limits";
        return false;
    }
    settings.sourceEnabled = static_cast<bool>(sourceEnabled);
    return true;
}

auto readFluid2DPrograms(const Array& entries, std::vector<NodeId>& ids,
    const std::vector<std::pair<NodeId, MatrixRows>>& bindings,
    std::vector<Fluid2DProgram>& programs, String& error) -> Result
{
    for (auto index = 0; index < entries.size(); ++index) {
        auto entry = Dictionary{};
        auto settingsValue = Dictionary{};
        auto renderer = Dictionary{};
        auto node = NodeId{};
        if (!object(entries[index], entry) || !nodeId(text(entry, "nodeId"), node) ||
            !object(entry.get("settings", Variant{}), settingsValue) ||
            !object(entry.get("renderer", Variant{}), renderer)) {
            return fail(error, "Invalid Fluid2D program entry");
        }
        const auto snapshot = std::find(ids.begin(), ids.end(), node);
        if (snapshot == ids.end()) {
            return fail(error, "Duplicate, overlapping or unmatched Fluid2D GPU container ID");
        }
        const auto material = text(renderer, "material");
        const auto size = number(renderer, "sizeScale");
        auto program = Fluid2DProgram{};
        if (entry.has("automaticPlane"))
        {
            const auto automatic = entry.get("automaticPlane", Variant{});
            if (automatic.get_type() != Variant::BOOL)
            {
                return fail(error, "Fluid automaticPlane must be a boolean");
            }
            program.automaticPlane = static_cast<bool>(automatic);
        }
        if (renderer.size() != 2) {
            return fail(error, "Fluid2D renderer must contain exactly material and sizeScale",
                Result::UnsupportedBinary);
        }
        auto settingsError = String{};
        if (!readFluid2DSettings(settingsValue, program.settings, settingsError)) {
            return fail(error, settingsError, Result::UnsupportedBinary);
        }
        const auto expectedMaterial = program.settings.model == 3 ? "builtin:fluid-fire"
            : program.settings.model == 1 || program.settings.model == 2 ? "builtin:fluid-water"
            : "builtin:fluid-alpha";
        if (material != expectedMaterial) {
            return fail(error, "Unsupported Fluid2D renderer material", Result::UnsupportedBinary);
        }
        if (!std::isfinite(size) || size <= 0 || size > 10000 ||
            size > std::numeric_limits<float>::max()) {
            return fail(error, "Fluid2D renderer sizeScale is invalid", Result::UnsupportedBinary);
        }
        program.nodeId = node;
        program.sizeScale = static_cast<float>(size);
        const auto binding = std::find_if(bindings.begin(), bindings.end(),
            [&](const auto& candidate) { return candidate.first == node; });
        if (binding != bindings.end()) {
            program.hasMatrix = true;
            program.matrixRows = binding->second;
        }
        ids.erase(snapshot);
        programs.push_back(std::move(program));
    }
    return Result::Ok;
}

// A Render-stage packet (stage 2) compiled from the sprite's Render Graph. It may only read
// particles, time, the size scale and the view/draw rows, and only write its output row.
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
    const auto count = size >= blockBytes ? word(bytes + 12) : 0u;
    const auto registers = size >= blockBytes ? word(bytes + 16) : 0u;
    if (size < blockBytes || std::memcmp(bytes, "LGPK", 4) != 0 || word(bytes + 8) != blockBytes || word(bytes + 20) != 2 ||
        count == 0 || count > 8192 || registers == 0 || registers > 8192 || size != blockBytes + std::uint64_t{count} * blockBytes)
    {
        return fail(error, "Invalid GPU Render Graph packet");
    }
    auto writes = 0u;
    for (auto n = 0u; n < count; ++n)
    {
        const auto* instruction = bytes + blockBytes * (n + 1);
        const auto op = word(instruction), dst = word(instruction + 4), type = word(instruction + 20), aux = word(instruction + 24);
        const auto knownOp = op <= 36 || op == 42 || op == 43;
        auto references = true;
        for (const auto offset : {8u, 12u, 16u, 28u})
        {
            const auto reference = word(instruction + offset);
            references &= reference == missing || reference < registers;
        }
        const auto width = type >= 4 && type <= 6 ? type - 2 : 1u;
        if (!knownOp || !references || type > 6 || (op != 18 && dst >= registers) ||
            (op == 1 && aux > 11) || (op == 2 && aux != 1 && (aux < 13 || aux > 21)) ||
            (op == 18 && aux + width > emitter.renderStride))
        {
            return fail(error, "GPU Render Graph packet contains an unsupported instruction", Result::UnsupportedBinary);
        }
        writes += op == 18 ? 1u : 0u;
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

auto stageIndex(const String& stage) -> int
{
    return stage == "Spawn" ? 0 : stage == "Update" ? 1 : -1;
}

auto readEmitter(const Dictionary& delivery, const Textures& textures, EmitterConfig& emitter,
    String& error) -> Result
{
    auto metadata = Dictionary{};
    auto paths = Dictionary{};
    auto generated = Dictionary{};
    if (delivery.has("generatedResources") && !object(delivery.get("generatedResources", Variant{}), generated))
    {
        return fail(error, "Generated GPU resources must be an object");
    }
    auto packetEntries = Array{};
    auto kernelEntries = Array{};
    auto resources = Array{};
    auto renderers = Array{};
    auto flow = Array{};
    if (!object(delivery.get("metadata", Variant{}), metadata) ||
        !object(delivery.get("resourceAssetPaths", Variant{}), paths) ||
        !array(delivery, "registerKernels", packetEntries) ||
        !array(delivery, "rendererBindings", renderers) ||
        !array(metadata, "kernels", kernelEntries) || !array(metadata, "flow", flow) ||
        !array(metadata, "resources", resources)) {
        return fail(error, "Missing packaged LGPK delivery fields");
    }
    const auto runtimeExecuted = metadata.get("runtimeExecuted", Variant{});
    const auto metadataVersion = number(metadata, "version");
    if ((metadataVersion != 1 && metadataVersion != 2 && metadataVersion != 3 && metadataVersion != 4 && metadataVersion != 5) ||
        text(metadata, "purpose") != "SourceExport" || runtimeExecuted.get_type() != Variant::BOOL ||
        static_cast<bool>(runtimeExecuted) || number(metadata, "particleStride") != particleStride ||
        number(delivery, "rendererBindingsVersion") != 5)
    {
        return fail(error, "Unsupported packaged LGPK metadata or renderer ABI", Result::UnsupportedBinary);
    }
    const auto dynamicRate = metadata.get("dynamicSpawnRate", false);
    if (dynamicRate.get_type() != Variant::BOOL || (metadataVersion == 5) != static_cast<bool>(dynamicRate))
        return fail(error, "Invalid dynamic GPU spawn rate metadata");
    emitter.dynamicSpawnRate = static_cast<bool>(dynamicRate);
    const auto canonical = text(delivery, "canonicalJson");
    if (metadataVersion == 3 || metadataVersion >= 4 && static_cast<bool>(metadata.get("hasSpawnRate", false))) {
        emitter.spawnRate = number(metadata, "spawnRate");
        if (!std::isfinite(emitter.spawnRate) || emitter.spawnRate < 0 || emitter.spawnRate > 1000000)
            return fail(error, "Invalid authored spawn rate");
    }
    if (canonical.is_empty() || canonical.sha256_text() != text(metadata, "contentHash")) {
        return fail(error, "Packaged LGPK canonical hash mismatch");
    }
    const auto capacity = number(metadata, "capacity");
    if (!std::isfinite(capacity) || capacity < 1 || capacity != std::floor(capacity)) {
        return fail(error, "Invalid LGPK capacity");
    }
    if (capacity > maxParticles || packetEntries.size() != 2 || kernelEntries.size() != 2 ||
        flow.size() != 3 || renderers.size() != 1 || resources.is_empty() || resources.size() > maxFlowResources) {
        return fail(error, "Godot GPU requires one Spawn, Update and RenderSprite, "
            "two kernels and at most 1000000 particles", Result::UnsupportedBinary);
    }
    emitter.capacity = static_cast<std::uint32_t>(capacity);
    if (metadataVersion >= 4)
    {
        const auto customStride = number(metadata, "customFloatStride");
        if (!std::isfinite(customStride) || customStride < 0 || customStride > UINT32_MAX || customStride != std::floor(customStride))
            return fail(error, "Invalid GPU custom attribute stride");
        emitter.customFloatStride = static_cast<std::uint32_t>(customStride);
    }
    if (liberafx::gpu::gpuParticleStorageBytes(emitter.capacity, emitter.customFloatStride) > liberafx::gpu::kGpuMaxWorkBytes)
        return fail(error, "GPU particle and custom attribute memory budget exceeded", Result::InsufficientWork);
    auto used = std::array<std::array<bool, maxFlowResources>, 2>{};
    for (auto i = 0; i < 2; ++i) {
        auto packet = Dictionary{};
        if (!object(packetEntries[i], packet)) {
            return fail(error, "Invalid LGPK kernel entry");
        }
        const auto stage = stageIndex(text(packet, "stage"));
        const auto id = text(packet, "id");
        const auto encoded = text(packet, "base64");
        // Decode only bounded, canonical Base64; malformed text may otherwise
        // be partially decoded by platform parsers.
        const auto maxEncodedBytes = 4 * (((std::uint64_t{maxRegisters} + emitter.customFloatStride + 13) * blockBytes + 2) / 3);
        if (stage < 0 || !token(id) || !emitter.kernels[stage].id.is_empty() || encoded.is_empty()) {
            return fail(error, "Invalid or duplicate LGPK kernel ID or stage");
        }
        if (encoded.length() > maxEncodedBytes) {
            return fail(error, "LGPK packet exceeds the Godot GPU kernel size limit",
                Result::UnsupportedBinary);
        }
        auto& kernel = emitter.kernels[stage];
        auto* marshalls = Marshalls::get_singleton();
        if (!marshalls) {
            return fail(error, "Godot Base64 decoder unavailable", Result::NotReady);
        }
        kernel.id = id;
        kernel.packet = marshalls->base64_to_raw(encoded);
        if (marshalls->raw_to_base64(kernel.packet) != encoded) {
            return fail(error, "Invalid Base64 LGPK packet");
        }
        const auto result = validatePacket(kernel, static_cast<std::uint32_t>(stage), emitter.customFloatStride, used[stage], error);
        if (result != Result::Ok) {
            error = "Kernel " + id + ": " + error;
            return result;
        }
    }
    if (emitter.kernels[0].id == emitter.kernels[1].id) {
        return fail(error, "Duplicate LGPK kernel ID");
    }
    auto seen = std::array<bool, 2>{};
    auto expectedFlowIds = std::array<Array, 2>{};
    for (auto i = 0; i < 2; ++i) {
        auto info = Dictionary{};
        if (!object(kernelEntries[i], info)) {
            return fail(error, "Invalid LGPK kernel metadata");
        }
        const auto stage = stageIndex(text(info, "stage"));
        auto flowMaps = Array{};
        if (stage < 0 || seen[stage] || text(info, "id") != emitter.kernels[stage].id ||
            number(info, "threadsX") != 64 || number(info, "dispatchGroupsX") != (emitter.capacity + 63) / 64 ||
            (info.has("flowMapResourceIds") && !array(info, "flowMapResourceIds", flowMaps))) {
            return fail(error, "LGPK kernels disagree with their metadata");
        }
        expectedFlowIds[stage] = flowMaps;
        seen[stage] = true;
    }

    auto flowIds = std::unordered_set<std::string>{};
    auto renderId = String{};
    auto textureId = String{};
    for (auto i = 0; i < 3; ++i) {
        auto step = Dictionary{};
        if (!object(flow[i], step)) {
            return fail(error, "Invalid LGPK flow entry");
        }
        const auto id = text(step, "id");
        const auto kind = text(step, "kind");
        if (!token(id) || !flowIds.insert(textKey(id)).second) {
            return fail(error, "Invalid or duplicate LGPK flow ID");
        }
        if (i < 2 && stageIndex(kind) == i && text(step, "kernelId") == emitter.kernels[i].id &&
            step.get("resourceId", Variant{}).get_type() == Variant::NIL) {
            continue;
        }
        if (i == 2 && kind == "RenderSprite" &&
            step.get("kernelId", Variant{}).get_type() == Variant::NIL) {
            renderId = id;
            textureId = text(step, "resourceId");
            if (token(textureId)) {
                continue;
            }
        }
        return fail(error, "Unsupported or invalid LGPK Spawn → Update → RenderSprite flow",
            Result::UnsupportedBinary);
    }
    auto resourceIds = std::unordered_set<std::string>{};
    auto actualFlowIds = std::array<std::unordered_set<std::string>, 2>{};
    if (paths.size() + generated.size() != resources.size()) {
        return fail(error, "Missing or unexpected GPU texture paths");
    }
    for (auto i = 0u; i < maxFlowResources; ++i) {
        auto sampled = used[0][i] || used[1][i];
        if (i >= resources.size()) {
            if (sampled) {
                return fail(error, "FlowMap instruction references an unknown texture slot");
            }
            continue;
        }
        auto resource = Dictionary{};
        if (!object(resources[i], resource) || number(resource, "register") != i) {
            return fail(error, "Invalid LGPK resource register");
        }
        auto id = text(resource, "id");
        auto kind = text(resource, "kind");
        if (kind == "Field2D")
            return fail(error, "Fields (Sample Field / Field Inside) run on the Unreal GPU backend first; Godot does not support them yet");
        auto billboard = id == textureId;
        if (!token(id) || !resourceIds.insert(textKey(id)).second ||
            (billboard ? kind != "Texture2D" || sampled : kind != "FlowMap2D")) {
            return fail(error, "Invalid LGPK billboard or FlowMap resource");
        }
        auto pathValue = paths.get(id, Variant{});
        auto path = pathValue.get_type() == Variant::STRING ? pathValue.operator String() : String{};
        if (kind == "FlowMap2D")
        {
            auto mapping = Dictionary{};
            if (!object(resource.get("flowMap", Variant{}), mapping)) return fail(error, "Missing field sampling settings");
            const auto encoded = text(mapping, "encoding");
            // Fluid data reaches particles through Field2D slots; Flow Maps are static signed-normalized textures.
            if (!encoded.is_empty() && encoded != "SignedNormalized") return fail(error, "Unknown flow map encoding");
            const auto coordinates = text(mapping, "coordinates");
            if (!coordinates.is_empty() && coordinates != "WorldBounds")
                return fail(error, "Unknown flow map coordinate mode");
        }
        if (generated.has(id))
        {
            auto reference = Dictionary{};
            auto producer = NodeId{};
            if (paths.has(id) || !object(generated[id], reference) || reference.size() != 2 ||
                !nodeId(text(reference, "producerNodeId"), producer))
            {
                return fail(error, "Invalid generated GPU texture binding");
            }
            const auto output = text(reference, "outputId");
            if (billboard)
            {
                if (output != "DyeOutput" && output != "ColorOutput" && output != "FieldOutput") return fail(error, "Invalid generated billboard output");
                emitter.generatedTexture = true; emitter.textureProducer = producer; emitter.textureOutput = output;
            }
            else
            {
                return fail(error, "Flow Maps are static textures; sample a generated fluid through a Field instead");
            }
        }
        else if (path.is_empty() || path.length() > 4096 || !noNul(path)) {
            return fail(error, "Missing explicit GPU texture binding for " + id);
        }
        if (!generated.has(id) && (!billboard || path != "builtin:white")) {
            auto binding = textures.find(textKey(path));
            if (binding == textures.end() || binding->second.is_null()) {
                return fail(error, "Missing GPU Texture2D binding for " + path, Result::InvalidArgument);
            }
            if (billboard) {
                emitter.texture = binding->second;
            } else if (sampled) {
                emitter.flowTextures[i] = binding->second;
            }
        }
        for (auto stage = 0u; stage < used.size(); ++stage) {
            if (used[stage][i]) {
                actualFlowIds[stage].insert(textKey(id));
            }
        }
    }
    if (generated.size() != (emitter.generatedTexture ? 1 : 0))
    {
        return fail(error, "Generated GPU texture binding is undeclared or duplicated");
    }
    if (resourceIds.count(textKey(textureId)) == 0) {
        return fail(error, "LGPK billboard texture is undeclared");
    }
    for (const auto& kernel : emitter.kernels)
    {
        const auto* bytes = kernel.packet.ptr();
        const auto count = word(bytes + 12);
        for (auto index = 0u; index < count; ++index)
        {
            const auto* instruction = bytes + blockBytes * (index + 1);
            if (word(instruction) != 41) continue;
            // Flow maps are signed normalized (encoding 0).
            if (word(instruction + 48) != 0)
                return fail(error, "Field packet and resource metadata disagree");
        }
    }
    for (auto stage = 0u; stage < used.size(); ++stage) {
        auto& actual = actualFlowIds[stage];
        for (auto i = 0; i < expectedFlowIds[stage].size(); ++i) {
            auto value = expectedFlowIds[stage][i];
            if (value.get_type() != Variant::STRING || actual.erase(textKey(value.operator String())) != 1) {
                return fail(error, "FlowMap packets disagree with kernel resource metadata");
            }
        }
        if (!actual.empty()) {
            return fail(error, "FlowMap kernel resource metadata is incomplete");
        }
    }

    auto renderer = Dictionary{};
    if (!object(renderers[0], renderer) || text(renderer, "flowId") != renderId) {
        return fail(error, "LGPK renderer binding does not match the sprite flow");
    }
    const auto material = text(renderer, "material");
    const auto size = renderer.has("sizeScale") ? number(renderer, "sizeScale") : 1.0;
    if (text(renderer, "renderer") != "builtin:sprite" ||
        (material != "builtin:unlit-alpha" && material != "builtin:unlit-additive") ||
        !std::isfinite(size) || size <= 0 || size > 10000) {
        return fail(error, "Unsupported LGPK sprite renderer, material or sizeScale",
            Result::UnsupportedBinary);
    }
    // Every sprite draws through its compiled Render Graph (renderer bindings v5); there is no fallback.
    const auto graphResult = readRenderGraph(renderer, emitter, error);
    if (graphResult != Result::Ok)
    {
        return graphResult;
    }
    emitter.additive = material == "builtin:unlit-additive";
    if (renderer.get("proceduralMaterial", Variant{}).get_type() == Variant::STRING)
    {
        auto id = NodeId{};
        const auto source = text(renderer, "proceduralMaterial");
        if (!nodeId(source, id))
        {
            return fail(error, "Invalid procedural material identity");
        }
        emitter.proceduralMaterial = source.utf8().get_data();
    }
    const auto spriteResult = readParticleSprite(renderer.get("spriteAnimation", Variant{}), emitter.hasSpriteAnimation,
                                                 emitter.spriteAnimation);
    if (spriteResult != Result::Ok || (emitter.hasSpriteAnimation && number(delivery, "rendererBindingsVersion") < 2))
    {
        return fail(error, "Invalid GPU Sprite editor animation", Result::InvalidBinary);
    }
    if (emitter.hasSpriteAnimation && !emitter.spriteAnimation.gpuCompatible())
    {
        return fail(error, "Sprite timing exceeds GPU float precision", Result::InvalidBinary);
    }
    if (emitter.hasSpriteAnimation && emitter.texture.is_valid() &&
        !emitter.spriteAnimation.textureMatches(emitter.texture->get_width(), emitter.texture->get_height()))
    {
        return fail(error, "GPU sprite source dimensions do not match its authored cells", Result::InvalidArgument);
    }
    emitter.sizeScale = static_cast<float>(size);
    if (emitter.sizeScale == 0) {
        return fail(error, "LGPK billboard sizeScale is below the Godot GPU float range",
            Result::UnsupportedBinary);
    }
    return Result::Ok;
}


auto readGeneratedDrawBindings(const Bytes& manifest, const Bytes& renderConfig,
    const std::vector<Fluid2DProgram>& fluids, std::vector<GeneratedGpuDrawTexture>& out,
    String& error) -> Result
{
    if (manifest.empty())
    {
        return Result::Ok;
    }
    auto document = Dictionary{};
    if (!object(JSON::parse_string(String::utf8(reinterpret_cast<const char*>(manifest.data()), manifest.size())), document))
    {
        return fail(error, "Invalid generated draw manifest");
    }
    const auto value = document.get("generatedDrawBindings", Variant{});
    if (value.get_type() == Variant::NIL)
    {
        return Result::Ok;
    }
    if (value.get_type() != Variant::ARRAY)
    {
        return fail(error, "generatedDrawBindings must be an array");
    }
    const auto entries = Array(value);
    auto render = Dictionary{};
    if (entries.size() > 64 || renderConfig.empty() ||
        !object(JSON::parse_string(String::utf8(reinterpret_cast<const char*>(renderConfig.data()), renderConfig.size())), render))
    {
        return fail(error, "Invalid generated draw binding configuration");
    }
    const auto nodesValue = render.get("nodes", Variant{});
    if (nodesValue.get_type() != Variant::ARRAY)
    {
        return fail(error, "Missing generated draw targets");
    }
    const auto nodes = Array(nodesValue);
    for (auto i = 0; i < entries.size(); ++i)
    {
        auto entry = Dictionary{};
        auto binding = GeneratedGpuDrawTexture{};
        if (!object(entries[i], entry) || entry.size() != 8 ||
            !nodeId(text(entry, "nodeId"), binding.nodeId) ||
            !nodeId(text(entry, "producerNodeId"), binding.producerNodeId))
        {
            return fail(error, "Invalid generated draw identity");
        }
        const auto slot = entry.get("slot", Variant{});
        const auto association = entry.get("association", Variant{});
        const auto index = entry.get("index", Variant{});
        const auto main = entry.get("mainTexture", Variant{});
        if (slot.get_type() != Variant::FLOAT && slot.get_type() != Variant::INT)
        {
            return fail(error, "Invalid generated draw slot");
        }
        const auto slotNumber = static_cast<double>(slot);
        const auto associationNumber = static_cast<double>(association);
        const auto indexNumber = static_cast<double>(index);
        if (!std::isfinite(slotNumber) || slotNumber < 0 || slotNumber > 127 || std::floor(slotNumber) != slotNumber ||
            (association.get_type() != Variant::FLOAT && association.get_type() != Variant::INT) || associationNumber != 2 ||
            (index.get_type() != Variant::FLOAT && index.get_type() != Variant::INT) || indexNumber != -1 ||
            main.get_type() != Variant::BOOL)
        {
            return fail(error, "Unsupported generated draw parameter");
        }
        binding.slot = static_cast<std::int32_t>(slotNumber);
        binding.mainTexture = static_cast<bool>(main);
        binding.name = text(entry, "name");
        binding.outputId = text(entry, "outputId");
        if ((!binding.mainTexture && binding.name.is_empty()) || binding.name.length() > 256 ||
            (binding.outputId != "ColorOutput" && binding.outputId != "DyeOutput" && binding.outputId != "FieldOutput") ||
            (binding.mainTexture && binding.outputId != "ColorOutput") ||
            std::none_of(fluids.begin(), fluids.end(), [&](const auto& fluid) { return fluid.nodeId == binding.producerNodeId; }))
        {
            return fail(error, "Invalid or cross-scope generated draw source");
        }
        auto found = false;
        for (auto n = 0; n < nodes.size(); ++n)
        {
            auto target = Dictionary{};
            auto id = NodeId{};
            if (object(nodes[n], target) && nodeId(text(target, "nodeId"), id) && id == binding.nodeId)
            {
                const auto kind = text(target, "kind");
                found = binding.mainTexture ? kind == "sprite" || kind == "ribbon" : kind == "model";
            }
        }
        if (!found || std::any_of(out.begin(), out.end(), [&](const auto& other) {
            return other.nodeId == binding.nodeId && (other.mainTexture || binding.mainTexture
                ? other.mainTexture == binding.mainTexture : other.slot == binding.slot && other.name == binding.name);
        }))
        {
            return fail(error, "Invalid or duplicate generated draw target");
        }
        out.push_back(std::move(binding));
    }
    return Result::Ok;
}

auto readEmitters(const Bytes& containers, const Bytes& manifest, const Bytes& renderConfig,
    const Textures& textureBindings, std::vector<EmitterConfig>& emitters,
    std::vector<Fluid2DProgram>& fluids, String& error) -> Result
{
    auto ids = std::vector<NodeId>{};
    auto programs = godot::Array{};
    auto fluidPrograms = godot::Array{};
    auto result = readContainerManifest(containers, manifest, ids, programs, fluidPrograms, error);
    if (result != Result::Ok) {
        return result;
    }
    auto bindings = std::vector<std::pair<NodeId, MatrixRows>>{};
    result = readDrawMatrices(renderConfig, ids, bindings, error);
    if (result != Result::Ok) {
        return result;
    }
    auto particleTotal = 0u;
    auto emitterBindings = std::vector<std::pair<NodeId, MatrixRows>>{};
    result = readDrawMatrices(renderConfig, ids, emitterBindings, error, "gpuEmitterTransforms");
    if (result != Result::Ok) return result;
    struct BurstBinding { NodeId id; NodeId countNode; NodeId valueNode; };
    auto burstBindings = std::vector<BurstBinding>{};
    struct RateBinding { NodeId id; NodeId source; std::uint32_t component = 0; };
    auto rateBindings = std::vector<RateBinding>{};
    if (!renderConfig.empty()) {
        auto cfg = Dictionary{};
        if (object(parseJson(renderConfig), cfg) && cfg.has("gpuBurstTriggers")) {
            auto arr = Array{};
            if (!array(cfg, "gpuBurstTriggers", arr)) return fail(error, "Invalid GPU burst trigger bindings");
            for (auto i = 0; i < arr.size(); ++i) {
                auto entry = Dictionary{};
                auto b = BurstBinding{};
                if (!object(arr[i], entry) || !nodeId(text(entry, "nodeId"), b.id) ||
                    !nodeId(text(entry, "countNodeId"), b.countNode) ||
                    !nodeId(text(entry, "valueNodeId"), b.valueNode)) {
                    return fail(error, "Invalid GPU burst trigger binding");
                }
                burstBindings.push_back(b);
            }
        }
        if (object(parseJson(renderConfig), cfg) && cfg.has("gpuSpawnRates")) {
            auto arr = Array{};
            if (!array(cfg, "gpuSpawnRates", arr) || arr.size() > 16)
                return fail(error, "Invalid GPU spawn rate bindings");
            for (auto i = 0; i < arr.size(); ++i) {
                auto entry = Dictionary{};
                auto binding = RateBinding{};
                if (!object(arr[i], entry) || !nodeId(text(entry, "nodeId"), binding.id) ||
                    !nodeId(text(entry, "sourceNodeId"), binding.source) ||
                    !unsignedSetting(entry, "sourceComponent", binding.component) || binding.component > 3 ||
                    std::any_of(rateBindings.begin(), rateBindings.end(), [&](const auto& item) { return item.id == binding.id; }))
                    return fail(error, "Invalid GPU spawn rate binding");
                rateBindings.push_back(binding);
            }
        }
    }
    for (auto i = 0; i < programs.size(); ++i) {
        auto program = godot::Dictionary{};
        auto delivery = godot::Dictionary{};
        auto id = std::array<std::uint8_t, 16>{};
        auto deliveryId = std::array<std::uint8_t, 16>{};
        if (!object(programs[i], program) || !nodeId(text(program, "nodeId"), id) ||
            !object(program.get("delivery", godot::Variant{}), delivery) ||
            !nodeId(text(delivery, "nodeId"), deliveryId) || deliveryId != id) {
            return fail(error, "Invalid packaged GPU emitter identity");
        }
        const auto matching = std::find(ids.begin(), ids.end(), id);
        if (matching == ids.end()) {
            return fail(error, "GPU program does not match a unique emitter snapshot");
        }
        ids.erase(matching);
        auto emitter = EmitterConfig{};
        result = readEmitter(delivery, textureBindings, emitter, error);
        if (result != Result::Ok) {
            error = "GPU emitter " + text(program, "nodeId") + ": " + error;
            return result;
        }
        const auto rateBinding = std::find_if(rateBindings.begin(), rateBindings.end(), [&](const auto& item) { return item.id == id; });
        if (emitter.dynamicSpawnRate != (rateBinding != rateBindings.end()))
            return fail(error, "GPU spawn rate metadata and scope binding do not match");
        if (rateBinding != rateBindings.end()) {
            emitter.spawnRateNode = rateBinding->source;
            emitter.spawnRateComponent = rateBinding->component;
            rateBindings.erase(rateBinding);
        }
        if (emitter.capacity > maxParticles - particleTotal) {
            return fail(error, "Godot GPU scope capacity exceeds 1000000 particles",
                Result::UnsupportedBinary);
        }
        particleTotal += emitter.capacity;
        emitter.seed = word(id.data()) ^ word(id.data() + 4) ^ word(id.data() + 8) ^ word(id.data() + 12);
        const auto emitterBinding = std::find_if(emitterBindings.begin(), emitterBindings.end(), [&](const auto& item) { return item.first == id; });
        if (emitterBinding != emitterBindings.end()) {
            emitter.hasEmitterMatrix = true;
            emitter.emitterRows = emitterBinding->second;
        }
        auto binding = std::find_if(bindings.begin(), bindings.end(), [&](const auto& item) { return item.first == id; });
        if (binding != bindings.end()) {
            emitter.hasMatrix = true;
            emitter.matrixRows = binding->second;
        }
        auto burstBinding = std::find_if(burstBindings.begin(), burstBindings.end(), [&](const auto& item) { return item.id == id; });
        if (burstBinding != burstBindings.end()) {
            emitter.hasBurstTrigger = true;
            emitter.burstCountNode = burstBinding->countNode;
            emitter.burstValueNode = burstBinding->valueNode;
        }
        emitters.push_back(std::move(emitter));
    }
    if (!rateBindings.empty()) return fail(error, "GPU spawn rate requires an executable particle container");
    result = readFluid2DPrograms(fluidPrograms, ids, bindings, fluids, error);
    if (result != Result::Ok) {
        return result;
    }
    for (const auto& emitter : emitters)
    {
        if (emitter.generatedTexture && std::none_of(fluids.begin(), fluids.end(),
            [&](const auto& fluid) { return fluid.nodeId == emitter.textureProducer; }))
        {
            return fail(error, "Generated texture producer is not in the same scope", Result::UnsupportedBinary);
        }
    }
    if (!ids.empty()) {
        return fail(error, "GPU container snapshots contain unsupported or unclaimed node IDs",
            Result::UnsupportedBinary);
    }
    return Result::Ok;
}


} // namespace liberafx::godot_adapter::gpu_detail
