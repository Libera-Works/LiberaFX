// #139 procedural resources of a render configuration (proceduralResources, proceduralVersion 1), read once by Core
// for every adapter: the decoded programs, their inputs, material texture slots, constant identities and the memory
// budget. Draws reference them by node id (LbDrawDescription.cpp checks the references).
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "LbDrawDescriptionDetail.h"

#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace liberafx::draw {

namespace draw_description_procedural_detail {
using detail::Reader;

// Procedural ids are written by the compiler in one form: 36 characters, hyphens at 8, 13, 18 and 23, not all zero.
auto canonicalId(const json::Value& value, Id& out) -> bool
{
    if (!value.isString()) return false;
    const auto text = value.string();
    if (text.size() != 36) return false;
    out = {};
    auto digit = 0u;
    for (auto index = std::size_t{}; index < text.size(); ++index)
    {
        const auto c = text[index];
        if (index == 8 || index == 13 || index == 18 || index == 23)
        {
            if (c != '-') return false;
            continue;
        }
        const auto nibble = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
            : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (nibble < 0) return false;
        out[digit / 2] |= static_cast<std::uint8_t>(nibble << (digit % 2 == 0 ? 4 : 0));
        ++digit;
    }
    for (const auto byte : out)
        if (byte != 0) return true;
    return false;
}

// Values the adapters write into program registers: finite and within ±1e6.
auto bounded(const json::Value& value, double& out) -> bool
{
    if (!value.isNumber()) return false;
    out = value.number();
    return std::isfinite(out) && std::abs(out) <= 1000000;
}

auto wholeIn(const json::Value& value, double low, double high, std::uint32_t& out) -> bool
{
    auto number = 0.0;
    if (!bounded(value, number) || number < low || number > high || number != std::trunc(number)) return false;
    out = static_cast<std::uint32_t>(number);
    return true;
}

// A model lists its connected inputs only: the Modifier or Sweep step (marked as animated) and the block of four numbers each writes.
auto modelTarget(Reader& reader, const json::Value& item, const std::string& path, procedural_adapter::Definition& definition) -> bool
{
    auto target = procedural_adapter::ModelTarget{};
    if (!wholeIn(item["step"], 0, static_cast<double>(definition.steps.size()) - 1, target.step) ||
        !wholeIn(item["block"], 0, 3, target.block))
        return reader.fail(path, "needs a step of the model and a block 0..3");
    const auto& step = definition.steps[target.step];
    const auto sweep = step.operation == geometry_plan::Operation::Sweep;
    if (sweep ? step.sweep.animated == 0 :
            step.operation != geometry_plan::Operation::Modifier || (step.modifier.flags & LIBERA_MOD_ANIMATED) == 0)
        return reader.fail(path + ".step", "not a modifier or a sweep marked as animated");
    if (sweep && target.block != 0) return reader.fail(path + ".block", "a sweep has one block");
    for (const auto& previous : definition.targets)
        if (previous.step == target.step && previous.block == target.block)
            return reader.fail(path, "two inputs write the same block");
    if (!definition.inputs.back().connected) return reader.fail(path + ".sourceNodeId", "a model lists connected inputs only");
    definition.targets.push_back(target);
    return true;
}

// A texture or material lists its connected inputs only: the constant row each writes, and which component goes to each lane.
// One input may be listed for several rows.
auto pixelTarget(Reader& reader, const json::Value& item, const std::string& path, procedural_adapter::Definition& definition) -> bool
{
    auto target = procedural_adapter::PixelTarget{};
    if (!definition.inputs.back().connected) return reader.fail(path + ".sourceNodeId", "a pixel program lists connected inputs only");
    if (!wholeIn(item["row"], 0, procedural::kPixelMaximumRows, target.row) ||
        libera_procedural_pixel_row_can_change(&definition.pixel, definition.rows.data(), procedural_adapter::rowCount(definition), target.row) == 0)
        return reader.fail(path + ".row", "needs a constant row of the program that is no table's form");
    const auto& lanes = item["lanes"];
    if (!lanes.isArray() || lanes.size() != 4) return reader.fail(path + ".lanes", "expected four numbers");
    for (auto lane = std::size_t{}; lane < 4; ++lane)
    {
        auto component = 0.0;
        if (!bounded(lanes.at(lane), component) || component != std::trunc(component) || component < -1 ||
            component >= definition.inputs.back().width)
            return reader.fail(path + ".lanes", "each is -1 or a component of the input");
        target.lanes[lane] = static_cast<std::int32_t>(component);
    }
    definition.pixelTargets.push_back(target);
    return true;
}

auto inputs(Reader& reader, const json::Value& list, const std::string& where, procedural_adapter::Definition& definition) -> bool
{
    auto& out = definition.inputs;
    const auto model = definition.kind == 0;
    if (!list.isArray() || list.size() > (model ? kLbMaxProceduralInputs : kLbMaxPixelInputs))
        return reader.fail(where, model ? "expected at most 128 inputs" : "expected at most 4096 inputs");
    for (auto index = std::size_t{}; index < list.size(); ++index)
    {
        const auto& item = list.at(index);
        const auto path = where + "[" + std::to_string(index) + "]";
        if (!item.isObject() || !item["id"].isString() || item["id"].string().empty() ||
            item["id"].string().size() > kLbMaxProceduralInputIdBytes)
            return reader.fail(path, "needs an id of 1..128 bytes");
        auto input = procedural_adapter::Input{};
        input.id = std::string(item["id"].string());
        if (!wholeIn(item["width"], 1, 4, input.width) || !wholeIn(item["sourceComponent"], 0, 3, input.component) ||
            input.component + input.width > 4)
            return reader.fail(path, "width 1..4 and sourceComponent within the 4 lanes");
        const auto& defaults = item["defaults"];
        if (!defaults.isArray() || defaults.size() != input.width)
            return reader.fail(path + ".defaults", "one value per lane");
        for (auto lane = 0u; lane < input.width; ++lane)
            if (!bounded(defaults.at(lane), input.defaults[lane]))
                return reader.fail(path + ".defaults", "values must be finite and within 1e6");
        const auto& source = item["sourceNodeId"];
        if (!source.isNull())
        {
            if (!canonicalId(source, input.source)) return reader.fail(path + ".sourceNodeId", "bad node id");
            input.connected = true;
        }
        if (model)
            for (const auto& previous : out)
                if (previous.id == input.id) return reader.fail(path, "two inputs have the same id");
        out.push_back(std::move(input));
        if (!(model ? modelTarget(reader, item, path, definition) : pixelTarget(reader, item, path, definition))) return false;
    }
    return true;
}

// The Point Sets of a model by the slot that its steps name; each leaves open what only the set knows.
auto pointSets(Reader& reader, const json::Value& item, const std::string& where, procedural_adapter::Definition& definition) -> bool
{
    const auto& list = item["pointSets"];
    const auto& name = item["name"];
    if (!list.isNull())
    {
        if (definition.kind != 0 || !list.isArray() || list.size() == 0 || list.size() > geometry_plan::kLbMaxGeometryPointSets)
            return reader.fail(where + ".pointSets", "expected 1 to 8 Point Sets of a model");
    }
    // A model that reads Point Sets needs its name for messages; a texture or material has it for the asset of an import (#357).
    if (!list.isNull() || !name.isNull())
    {
        if (!name.isString() || name.string().size() > kLbMaxProceduralNameBytes)
            return reader.fail(where + ".name", "needs a name of at most 1024 bytes");
        definition.name = std::string(name.string());
    }
    for (const auto& entry : list.items())
    {
        auto set = procedural_adapter::PointSetInput{};
        if (!entry.isObject() || !wholeIn(entry["index"], 0, 1000000, set.index) || !entry["name"].isString() ||
            entry["name"].string().size() > kLbMaxProceduralNameBytes)
            return reader.fail(where + ".pointSets", "each needs an index and a name of at most 1024 bytes");
        set.name = std::string(entry["name"].string());
        definition.pointSets.push_back(std::move(set));
    }
    const auto* problem = procedural_adapter::pointSetProblem(definition);
    return problem == nullptr || reader.fail(where + ".pointSets", problem);
}

auto kindName(ProceduralKind kind) -> const char*
{
    return kind == ProceduralKind::Model ? "ProceduralModel" : kind == ProceduralKind::Texture ? "ProceduralTexture"
        : kind == ProceduralKind::VertexAnimation ? "VertexAnimation" : "ProceduralMaterial";
}

// The registers a material's program asks for, or 0 if the bytes are no such program.
auto materialRegisters(const std::vector<std::uint8_t>& bytes) -> std::uint32_t
{
    auto header = procedural::PixelProgramHeader{};
    if (bytes.size() < sizeof(header)) return 0;
    std::memcpy(&header, bytes.data(), sizeof(header));
    return header.magic == procedural::kPixelProgramMagic && header.kind == LIBERA_PROCEDURAL_KIND_MATERIAL ? header.registerCount : 0;
}

// #351: "animationFrames" is the key of the package's library entry, {"$library":"<32 hex>"}.
auto vertexAnimation(Reader& reader, const json::Value& item, const std::string& where, ProceduralResource& out) -> bool
{
    const auto text = item["animationFrames"]["$library"].string();
    if (text.size() != out.animation.size() * 2) return reader.fail(where + ".animationFrames", "needs the key of a library entry");
    for (auto index = std::size_t{}; index < text.size(); ++index)
    {
        const auto c = text[index];
        const auto digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (digit < 0) return reader.fail(where + ".animationFrames", "needs the key of a library entry");
        out.animation[index / 2] = static_cast<std::uint8_t>(out.animation[index / 2] << 4 | digit);
    }
    const auto& name = item["name"];
    if (!name.isString() || name.string().size() > kLbMaxProceduralNameBytes)
        return reader.fail(where + ".name", "needs a name of at most 1024 bytes");
    out.kind = ProceduralKind::VertexAnimation;
    out.definition.kind = static_cast<std::uint32_t>(out.kind);
    out.definition.name = std::string(name.string());
    out.identity.assign(out.animation.begin(), out.animation.end());
    return true;
}

auto resource(Reader& reader, const json::Value& item, const std::string& where, ProceduralResource& out) -> bool
{
    if (!item.isObject()) return reader.fail(where, "expected an object");
    if (!canonicalId(item["nodeId"], out.nodeId)) return reader.fail(where + ".nodeId", "bad node id");
    if (item["kind"].string() == kindName(ProceduralKind::VertexAnimation)) return vertexAnimation(reader, item, where, out);
    const auto& encoded = item["definition"];
    if (!encoded.isString() || encoded.string().size() > kLbMaxProceduralDefinitionChars)
        return reader.fail(where + ".definition", "expected base64 of a program of at most 65536 rows");
    auto bytes = std::vector<std::uint8_t>{};
    const auto decoded = reader.decodeBase64(encoded.string(), bytes)
        ? procedural_adapter::decode(bytes.data(), bytes.size(), out.definition) : LIBERA_INVALID_BINARY;
    if (decoded == LIBERA_UNSUPPORTED_BINARY)
        return reader.fail(where + ".definition", "this procedural model is from an older converter: export the effect again",
            Result::UnsupportedBinary);
    if (decoded != LIBERA_OK)
    {
        const auto registers = materialRegisters(bytes);
        return reader.fail(where + ".definition", registers <= procedural::kPixelRegisters ? "not a valid procedural definition"
            : "this material needs " + std::to_string(registers) + " values at one time and a material can have " +
                std::to_string(procedural::kPixelRegisters) + ": export the effect again");
    }
    auto& definition = out.definition;
    out.kind = static_cast<ProceduralKind>(definition.kind);
    if (item["kind"].string() != kindName(out.kind)) return reader.fail(where + ".kind", "does not match the definition");
    if (!inputs(reader, item["inputs"], where + ".inputs", definition)) return false;
    if (!pointSets(reader, item, where, definition)) return false;
    const auto& textures = item["textures"];
    if (!textures.isArray()) return reader.fail(where + ".textures", "expected an array");
    if (textures.size() > LIBERA_PIXEL_MAX_TEXTURES)
        return reader.fail(where + ".textures", "the material '" + std::string(item["name"].string()) + "' reads " + std::to_string(textures.size()) +
            " textures, and a material can read " + std::to_string(LIBERA_PIXEL_MAX_TEXTURES));
    for (const auto& texture : textures.items())
    {
        auto slot = 0u;
        auto producer = Id{};
        if (out.kind != ProceduralKind::Material || !texture.isObject() || !wholeIn(texture["slot"], 0, LIBERA_PIXEL_MAX_TEXTURES - 1, slot) ||
            !canonicalId(texture["producerNodeId"], producer) || (definition.textureMask & (1u << slot)) != 0)
            return reader.fail(where + ".textures", "each slot 0.." + std::to_string(LIBERA_PIXEL_MAX_TEXTURES - 1) + " once, on a material, with a producer");
        // #488: a slot that shows a fluid names the output; an older package has none.
        auto output = TextureOutput::ProceduralTexture;
        if (const auto& named = texture["outputId"]; !named.isNull())
        {
            if (named.string() != "DyeOutput" && named.string() != "FieldOutput")
                return reader.fail(where + ".textures", "a material reads the DyeOutput or the FieldOutput of a fluid");
            output = named.string() == "DyeOutput" ? TextureOutput::FluidDye : TextureOutput::FluidField;
        }
        if (out.textures.size() <= slot)
        {
            out.textures.resize(slot + std::size_t{1});
            out.textureOutputs.resize(slot + std::size_t{1});
        }
        out.textures[slot] = producer;
        out.textureOutputs[slot] = output;
        definition.textureMask |= 1u << slot;
    }
    // A texture's RGBA16F pixels; a material has only its program (#341: it runs in the pixels of what it is on).
    out.retainedBytes = out.kind == ProceduralKind::Model ? definition.counts.retainedBytes
        : textureBytes(out) + definition.rows.size() * sizeof(float) + 16384;
    // What a fluid shows is never the same for two effects.
    if (!readsFluid(out)) out.identity = procedural_adapter::staticIdentity(definition);
    return true;
}

} // namespace draw_description_procedural_detail
using namespace draw_description_procedural_detail;

auto detail::procedural(Reader& reader, const json::Value& root, RenderDescription& out) -> bool
{
    out.procedural.clear();
    out.proceduralBytes = 0;
    const auto& list = root["proceduralResources"];
    if (list.isNull()) return true;
    auto version = std::int64_t{};
    if (!reader.whole(root["proceduralVersion"], 1, 1000, version)) return reader.fail("proceduralVersion", "bad version");
    if (version > 1) return reader.fail("proceduralVersion", "newer than this runtime", Result::UnsupportedBinary);
    if (!list.isArray() || list.size() > kLbMaxProceduralResources)
        return reader.fail("proceduralResources", "at most 64 resources");
    auto byNode = std::map<Id, std::size_t>{};
    auto waiting = std::uint64_t{};
    for (auto index = std::size_t{}; index < list.size(); ++index)
    {
        const auto where = "proceduralResources[" + std::to_string(index) + "]";
        // #391: everything that uses it is off at these Feature Levels.
        if (const auto& off = list.at(index)["offAt"]; !off.isNull())
        {
            const auto mask = off.integer(-1);
            if (mask < 1 || mask >= 1 << levels::kLbMaxFeatureLevel) return reader.fail(where + ".offAt", "must be 1..7");
            if (levels::offAt(static_cast<std::uint32_t>(mask), reader.featureLevel)) continue;
        }
        auto item = ProceduralResource{};
        if (!resource(reader, list.at(index), where, item)) return false;
        if (!byNode.emplace(item.nodeId, out.procedural.size()).second)
            return reader.fail(where + ".nodeId", "two resources have the same node id");
        out.proceduralBytes += countedBytes(item);
        if (out.proceduralBytes > kLbMaxProceduralBytes)
            return reader.fail(where, "procedural models and programs exceed 64 MiB", Result::InsufficientWork);
        waiting += item.definition.pointSets.empty() ? 0 : 1;
        out.procedural.push_back(std::move(item));
    }
    // A model that reads Point Sets has its size only when they have points: these models share what the others leave.
    for (auto& item : out.procedural)
        if (!item.definition.pointSets.empty())
            item.definition.maximumBytes = item.retainedBytes + (kLbMaxProceduralBytes - out.proceduralBytes) / waiting;
    // A material's textures come from Procedural Texture resources of the same configuration; it is constant only when
    // they are.
    for (auto& item : out.procedural)
        for (auto slot = std::size_t{}; slot < item.textures.size(); ++slot)
        {
            const auto& texture = item.textures[slot];
            if (texture == Id{} || item.textureOutputs[slot] != TextureOutput::ProceduralTexture) continue;
            const auto found = byNode.find(texture);
            if (found == byNode.end() || out.procedural[found->second].kind != ProceduralKind::Texture)
                return reader.fail("proceduralResources", "a material texture slot names no Procedural Texture");
            procedural_adapter::appendDependency(item.identity, out.procedural[found->second].identity);
        }
    return true;
}

auto assetName(const ProceduralResource& resource) -> std::string
{
    // What Windows, Unreal's object and package names, Unity or Godot refuse; a control character too.
    constexpr auto kLbRefused = std::string_view{" \"'\\/<>:|?*,.;&!~@#(){}[]=^%$`+"};
    constexpr auto kLbMaximumBytes = std::size_t{96};
    auto text = std::string_view{resource.definition.name};
    while (!text.empty() && static_cast<unsigned char>(text.front()) <= ' ') text.remove_prefix(1);
    while (!text.empty() && static_cast<unsigned char>(text.back()) <= ' ') text.remove_suffix(1);
    if (text.size() > kLbMaximumBytes)
    {
        auto size = kLbMaximumBytes; // never within a UTF-8 character
        while (size > 0 && (static_cast<unsigned char>(text[size]) & 0xC0u) == 0x80u) --size;
        text = text.substr(0, size);
    }
    if (text.empty())
        return resource.kind == ProceduralKind::Model || resource.kind == ProceduralKind::VertexAnimation ? "Model" : resource.kind == ProceduralKind::Texture ? "Texture" : "Material";
    auto out = std::string(text);
    for (auto& letter : out)
        if (static_cast<unsigned char>(letter) < ' ' || letter == 0x7F || kLbRefused.find(letter) != std::string_view::npos) letter = '_';
    return out;
}

auto findProcedural(const RenderDescription& description, const Id& nodeId) -> const ProceduralResource*
{
    for (const auto& item : description.procedural)
        if (item.nodeId == nodeId) return &item;
    return nullptr;
}

} // namespace liberafx::draw
