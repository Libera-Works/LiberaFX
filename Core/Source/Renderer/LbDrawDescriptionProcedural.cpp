// #139 procedural resources of a render configuration (proceduralResources), read once by Core
// for every adapter: the decoded programs, their inputs, material texture slots, constant identities and the memory
// budget. Draws reference them by node id (LbDrawDescription.cpp checks the references).
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "LbDrawBlockReader.h"

#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace liberafx::draw {

namespace draw_description_procedural_detail {
using detail::BlockReader;

// Values the adapters write into program registers: within ±1e6 (a block has only finite numbers).
auto bounded(double value) noexcept -> bool { return std::abs(value) <= 1000000; }

// A model lists its connected inputs only: the Modifier or Sweep step (marked as animated) and the block of four numbers each writes,
// or, after the last step, a value from outside that its rules read (procedural_adapter::ModelTarget).
auto modelTarget(const BlockReader& in, const blocks::DrawProceduralInputRecord& item, const std::string& path, procedural_adapter::Definition& definition) -> bool
{
    const auto steps = static_cast<std::int32_t>(definition.steps.size());
    const auto outer = item.step >= steps;
    if (!detail::within(item.step, 0, steps + static_cast<std::int32_t>(definition.outerValues) / 4) || !detail::within(item.block, 0, 3) ||
        (outer && (item.step - steps) * 4 + item.block >= static_cast<std::int32_t>(definition.outerValues)))
        return in.fail(path, "needs a step of the model and a block 0..3");
    auto target = procedural_adapter::ModelTarget{};
    target.step = static_cast<std::uint32_t>(item.step);
    target.block = static_cast<std::uint32_t>(item.block);
    if (!outer)
    {
        const auto& step = definition.steps[target.step];
        const auto sweep = step.operation == geometry_plan::Operation::Sweep;
        if (sweep ? step.sweep.animated == 0 :
                step.operation != geometry_plan::Operation::Modifier || (step.modifier.flags & LIBERA_MOD_ANIMATED) == 0)
            return in.fail(path + ".step", "not a modifier or a sweep marked as animated");
        if (sweep && target.block != 0) return in.fail(path + ".block", "a sweep has one block");
    }
    for (const auto& previous : definition.targets)
        if (previous.step == target.step && previous.block == target.block)
            return in.fail(path, "two inputs write the same block");
    if (!definition.inputs.back().connected) return in.fail(path + ".sourceNodeId", "a model lists connected inputs only");
    definition.targets.push_back(target);
    return true;
}

// A texture or material lists its connected inputs only: the constant row each writes, and which component goes to each lane.
// One input may be listed for several rows.
auto pixelTarget(const BlockReader& in, const blocks::DrawProceduralInputRecord& item, const std::string& path, procedural_adapter::Definition& definition) -> bool
{
    if (!definition.inputs.back().connected) return in.fail(path + ".sourceNodeId", "a pixel program lists connected inputs only");
    if (!detail::within(item.row, 0, static_cast<std::int32_t>(procedural::kPixelMaximumRows)) ||
        libera_procedural_pixel_row_can_change(&definition.pixel, definition.rows.data(), procedural_adapter::rowCount(definition),
            static_cast<std::uint32_t>(item.row)) == 0)
        return in.fail(path + ".row", "needs a constant row of the program that is no table's form");
    auto target = procedural_adapter::PixelTarget{};
    target.row = static_cast<std::uint32_t>(item.row);
    for (auto lane = std::size_t{}; lane < 4; ++lane)
    {
        if (!detail::within(item.lanes[lane], -1, static_cast<std::int32_t>(definition.inputs.back().width) - 1))
            return in.fail(path + ".lanes", "each is -1 or a component of the input");
        target.lanes[lane] = item.lanes[lane];
    }
    definition.pixelTargets.push_back(target);
    return true;
}

auto inputs(const BlockReader& in, blocks::Rows<blocks::DrawProceduralInputRecord> rows, const std::string& where, procedural_adapter::Definition& definition)
    -> bool
{
    auto& out = definition.inputs;
    const auto model = definition.kind == 0;
    const auto list = in.rows(rows);
    if (list.size() > (model ? kLbMaxProceduralInputs : kLbMaxPixelInputs))
        return in.fail(where, model ? "expected at most 128 inputs" : "expected at most 4096 inputs");
    for (auto index = std::size_t{}; index < list.size(); ++index)
    {
        const auto& item = list[index];
        const auto path = where + "[" + std::to_string(index) + "]";
        auto input = procedural_adapter::Input{};
        input.id = in.string(item.id);
        if (input.id.empty() || input.id.size() > kLbMaxProceduralInputIdBytes) return in.fail(path, "needs an id of 1..128 bytes");
        if (!detail::whole(item.width, 1, 4, input.width) || !detail::whole(item.sourceComponent, 0, 3, input.component) ||
            input.component + input.width > 4)
            return in.fail(path, "width 1..4 and sourceComponent within the 4 lanes");
        for (auto lane = 0u; lane < input.width; ++lane)
        {
            if (!bounded(item.defaults[lane])) return in.fail(path + ".defaults", "values must be within 1e6");
            input.defaults[lane] = item.defaults[lane];
        }
        input.source = item.sourceNodeId;
        input.connected = detail::isId(input.source);
        if (model)
            for (const auto& previous : out)
                if (previous.id == input.id) return in.fail(path, "two inputs have the same id");
        out.push_back(std::move(input));
        if (!(model ? modelTarget(in, item, path, definition) : pixelTarget(in, item, path, definition))) return false;
    }
    return true;
}

// The Point Sets of a model by the slot that its steps name; each leaves open what only the set knows.
auto pointSets(const BlockReader& in, const blocks::DrawProceduralRecord& item, const std::string& where, procedural_adapter::Definition& definition) -> bool
{
    const auto list = in.rows(item.pointSets);
    if (!list.empty() && definition.kind != 0)
        return in.fail(where + ".pointSets", "only a model reads Point Sets");
    for (const auto& entry : list)
    {
        auto set = procedural_adapter::PointSetInput{};
        set.name = in.string(entry.name);
        if (!detail::whole(entry.index, 0, 1000000, set.index) || set.name.size() > kLbMaxProceduralNameBytes)
            return in.fail(where + ".pointSets", "each needs an index and a name of at most 1024 bytes");
        definition.pointSets.push_back(std::move(set));
    }
    const auto* problem = procedural_adapter::pointSetProblem(definition);
    return problem == nullptr || in.fail(where + ".pointSets", problem);
}

// The registers a material's program asks for, or 0 if the bytes are no such program.
auto materialRegisters(blocks::Span<std::uint8_t> bytes) -> std::uint32_t
{
    auto header = procedural::PixelProgramHeader{};
    if (bytes.size() < sizeof(header)) return 0;
    std::memcpy(&header, bytes.data(), sizeof(header));
    return header.magic == procedural::kPixelProgramMagic && header.kind == LIBERA_PROCEDURAL_KIND_MATERIAL ? header.registerCount : 0;
}

// #351: what a Vertex Animation has is in the library of the package, under this key.
auto vertexAnimation(const BlockReader& in, const blocks::DrawProceduralRecord& item, const std::string& where, ProceduralResource& out) -> bool
{
    if (!detail::isId(item.animation)) return in.fail(where + ".animationFrames", "needs the key of a library entry");
    out.animation = item.animation;
    out.kind = ProceduralKind::VertexAnimation;
    out.definition.kind = static_cast<std::uint32_t>(out.kind);
    out.definition.name = in.string(item.name);
    out.identity.assign(out.animation.begin(), out.animation.end());
    return true;
}

// #647: a picture of the project on a texture pin of a material. Nothing of it is in the package but its path.
auto engineTexture(const BlockReader& in, const blocks::DrawProceduralRecord& item, const std::string& where, ProceduralResource& out) -> bool
{
    static_assert(static_cast<int>(blocks::DrawProceduralKind::EngineTexture) == static_cast<int>(ProceduralKind::EngineTexture));
    out.kind = ProceduralKind::EngineTexture;
    out.definition.kind = static_cast<std::uint32_t>(out.kind);
    out.definition.name = in.string(item.name);
    out.path = in.string(item.path);
    if (out.path.empty() || out.path.size() > kLbMaxTexturePathBytes)
        return in.fail(where + ".path", "the Engine Texture '" + out.definition.name + "' needs the path of a texture, of at most 1024 bytes");
    out.identity.assign(out.path.begin(), out.path.end());
    return true;
}

// #423: a bit for each texture slot that the program of a material reads as a normal map.
auto normalMaps(const procedural_adapter::Definition& definition) -> std::uint32_t
{
    auto slots = 0u;
    for (auto step = std::size_t{}; step < definition.pixel.stepCount; ++step)
    {
        const auto* first = definition.rows.data() + step * procedural::kPixelStepRows * 4;
        if (first[0] != static_cast<float>(procedural::PixelOperation::TextureSample) &&
            first[0] != static_cast<float>(procedural::PixelOperation::SpriteFlipbook)) continue;
        const auto* how = definition.rows.data() + (definition.pixel.stepCount * procedural::kPixelStepRows + static_cast<std::size_t>(-1 - first[3])) * 4;
        if ((static_cast<std::uint32_t>(how[1]) & 2u) != 0) slots |= 1u << static_cast<std::uint32_t>(how[0]);
    }
    return slots;
}

auto resource(const BlockReader& in, const blocks::DrawProceduralRecord& item, const std::string& where, ProceduralResource& out) -> bool
{
    static_assert(static_cast<int>(blocks::DrawProceduralKind::VertexAnimation) == static_cast<int>(ProceduralKind::VertexAnimation));
    const auto name = in.string(item.name);
    if (name.size() > kLbMaxProceduralNameBytes) return in.fail(where + ".name", "needs a name of at most 1024 bytes");
    out.nodeId = item.nodeId;
    if (item.kind == blocks::DrawProceduralKind::VertexAnimation) return vertexAnimation(in, item, where, out);
    if (item.kind == blocks::DrawProceduralKind::EngineTexture) return engineTexture(in, item, where, out);
    const auto bytes = in.block.data(item.definition);
    if (bytes.size() > procedural::kPixelMaximumPacketBytes) return in.fail(where + ".definition", "expected a program of at most 65536 rows");
    const auto decoded = procedural_adapter::decode(bytes.data(), bytes.size(), out.definition);
    if (decoded == LIBERA_UNSUPPORTED_BINARY)
        return in.fail(where + ".definition", "this procedural model is from an older converter: export the effect again",
            Result::UnsupportedBinary);
    if (decoded != LIBERA_OK)
    {
        const auto registers = materialRegisters(bytes);
        return in.fail(where + ".definition", registers <= procedural::kPixelRegisters ? "not a valid procedural definition"
            : "this material needs " + std::to_string(registers) + " values at one time and a material can have " +
                std::to_string(procedural::kPixelRegisters) + ": export the effect again");
    }
    auto& definition = out.definition;
    definition.name = name;
    out.kind = static_cast<ProceduralKind>(definition.kind);
    if (static_cast<std::uint32_t>(item.kind) != definition.kind) return in.fail(where + ".kind", "does not match the definition");
    if (!inputs(in, item.inputs, where + ".inputs", definition) || !pointSets(in, item, where, definition)) return false;
    const auto textures = in.rows(item.textures);
    if (textures.size() > LIBERA_PIXEL_MAX_TEXTURES)
        return in.fail(where + ".textures", "the material '" + name + "' reads " + std::to_string(textures.size()) +
            " textures, and a material can read " + std::to_string(LIBERA_PIXEL_MAX_TEXTURES));
    for (const auto& texture : textures)
    {
        const auto slot = texture.slot;
        if (out.kind != ProceduralKind::Material || slot >= LIBERA_PIXEL_MAX_TEXTURES || (definition.textureMask & (1u << slot)) != 0)
            return in.fail(where + ".textures", "each slot 0.." + std::to_string(LIBERA_PIXEL_MAX_TEXTURES - 1) + " once, on a material, with a producer");
        if (out.textures.size() <= slot)
        {
            out.textures.resize(slot + std::size_t{1});
            out.textureOutputs.resize(slot + std::size_t{1});
        }
        out.textures[slot] = texture.producerNodeId;
        // #488: a slot that shows a fluid names the output.
        out.textureOutputs[slot] = texture.output == blocks::DrawTextureOutput::DyeOutput ? TextureOutput::FluidDye
            : texture.output == blocks::DrawTextureOutput::FieldOutput ? TextureOutput::FluidField : TextureOutput::ProceduralTexture;
        definition.textureMask |= 1u << slot;
    }
    if (out.kind == ProceduralKind::Material) out.normalMaps = normalMaps(definition);
    // A texture's RGBA16F pixels; a material has only its program (#341: it runs in the pixels of what it is on).
    out.retainedBytes = out.kind == ProceduralKind::Model ? definition.counts.retainedBytes
        : textureBytes(out) + definition.rows.size() * sizeof(float) + 16384;
    // What a fluid shows is never the same for two effects.
    if (!readsFluid(out)) out.identity = procedural_adapter::staticIdentity(definition);
    return true;
}

} // namespace draw_description_procedural_detail
using namespace draw_description_procedural_detail;

auto detail::procedural(const BlockReader& in, const blocks::DrawScopeRecord& scope, RenderDescription& out) -> bool
{
    auto& reader = in.reader;
    out.procedural.clear();
    out.proceduralBytes = 0;
    const auto list = in.rows(scope.procedural);
    auto byNode = std::map<Id, std::size_t>{};
    auto waiting = std::uint64_t{};
    for (auto index = std::size_t{}; index < list.size(); ++index)
    {
        const auto where = "proceduralResources[" + std::to_string(index) + "]";
        // #391: everything that uses it is off at these Feature Levels.
        if (list[index].offAt >= 1u << levels::kLbMaxFeatureLevel) return reader.fail(where + ".offAt", "must be 0..7");
        if (levels::offAt(list[index].offAt, reader.featureLevel)) continue;
        auto item = ProceduralResource{};
        if (!resource(in, list[index], where, item)) return false;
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
            if (found == byNode.end() || (out.procedural[found->second].kind != ProceduralKind::Texture &&
                out.procedural[found->second].kind != ProceduralKind::EngineTexture))
                return reader.fail("proceduralResources", "a material texture slot names no Procedural Texture or Engine Texture");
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
        return resource.kind == ProceduralKind::Model || resource.kind == ProceduralKind::VertexAnimation ? "Model" : resource.kind == ProceduralKind::Material ? "Material" : "Texture";
    auto out = std::string(text);
    for (auto& letter : out)
        if (static_cast<unsigned char>(letter) < ' ' || letter == 0x7F || kLbRefused.find(letter) != std::string_view::npos) letter = '_';
    return out;
}

auto pictureLeftOut(std::string_view effect, std::string_view node, std::string_view card, bool changes) -> std::string
{
    {
        static auto lock = std::mutex{};
        static auto told = std::set<std::string, std::less<>>{};
        const auto guard = std::lock_guard{lock};
        if (!told.emplace(node).second) return {};
    }
    return std::string(effect) + ": the Procedural Texture '" + std::string(card.empty() ? std::string_view{"Texture"} : card) +
        "' is left out: this renderer cannot make a picture while the game runs. Its materials read black, fully transparent, in its place, "
        "and the rest of the effect plays. " + (changes
            ? "A texture without time and without connected inputs gets a file when the effect is imported, and plays from it."
            : "Import the effect again: that makes a file for this texture, and it plays from it.");
}

auto findProcedural(const RenderDescription& description, const Id& nodeId) -> const ProceduralResource*
{
    for (const auto& item : description.procedural)
        if (item.nodeId == nodeId) return &item;
    return nullptr;
}

} // namespace liberafx::draw
