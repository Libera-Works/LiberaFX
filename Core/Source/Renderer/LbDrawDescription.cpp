// #139 draw descriptions (liberafx/engine/Renderer/LbDrawDescription.h): the render configuration read once, with the rules every
// engine shares. Ribbon renderers (cpuParticles[] kind "ribbon") are read in LbDrawDescriptionRibbon.cpp.
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Particles/LbParticleSort.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "liberafx/engine/Renderer/LbRenderTargetSlots.h"
#include "LbDrawDescriptionDetail.h"
#include "../Gpu/LbGpuPayloadDetail.h"
#include "liberafx/engine/Package/LbFormatVersions.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace liberafx::draw::detail {

auto Reader::fail(std::string where, std::string what, Result result) -> bool
{
    if (error.result == Result::Ok) error = {result, where + ": " + what};
    return false;
}

auto Reader::id(const json::Value& value, Id& out) const noexcept -> bool
{
    const auto text = value.string();
    auto digit = 0;
    out = {};
    for (const auto ch : text)
    {
        if (ch == '-' || ch == '{' || ch == '}') continue;
        auto nibble = 0;
        if (ch >= '0' && ch <= '9') nibble = ch - '0';
        else if (ch >= 'a' && ch <= 'f') nibble = ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') nibble = ch - 'A' + 10;
        else return false;
        if (digit >= 32) return false;
        out[static_cast<std::size_t>(digit / 2)] |= static_cast<std::uint8_t>(nibble << (digit % 2 == 0 ? 4 : 0));
        ++digit;
    }
    return digit == 32;
}

auto Reader::finite(const json::Value& value, double& out) const noexcept -> bool
{
    if (!value.isNumber()) return false;
    out = value.number();
    return std::isfinite(out);
}

auto Reader::whole(const json::Value& value, std::int64_t low, std::int64_t high, std::int64_t& out) const noexcept -> bool
{
    if (!value.isNumber()) return false;
    const auto number = value.number();
    if (std::floor(number) != number || number < static_cast<double>(low) || number > static_cast<double>(high))
        return false;
    out = static_cast<std::int64_t>(number);
    return true;
}

auto Reader::decodeBase64(std::string_view text, std::vector<std::uint8_t>& out) const -> bool
{
    return ribbon_adapter::decodeBase64(std::string(text), out);
}

auto Reader::rows(const json::Value& value, std::string_view where, std::optional<std::array<Id, 4>>& out) -> bool
{
    out.reset();
    if (value.isNull()) return true;
    if (!value.isArray() || value.size() != 4) return fail(std::string(where), "expected 4 row node ids");
    auto rows = std::array<Id, 4>{};
    for (auto row = 0u; row < 4; ++row)
        if (!id(value.at(row), rows[row])) return fail(std::string(where), "bad row node id");
    out = rows;
    return true;
}

auto Reader::optionalId(const json::Value& value, std::string_view where, std::optional<Id>& out) -> bool
{
    out.reset();
    if (value.isNull()) return true;
    auto parsed = Id{};
    if (!id(value, parsed)) return fail(std::string(where), "bad node id");
    out = parsed;
    return true;
}

auto Reader::target(const json::Value& value, std::string_view where, Target& out) -> bool
{
    out = {};
    if (value.isNull()) return true; // no target: the framebuffer, Sort Group 0, order 0
    const auto path = std::string(where) + ".target";
    if (!value.isObject()) return fail(path, "expected an object");
    const auto kind = value["kind"];
    if (kind.isNull() || kind.string() == "framebuffer") out.kind = TargetKind::Framebuffer;
    else if (kind.string() == "renderTexture") out.kind = TargetKind::RenderTexture;
    else return fail(path, "unknown kind");
    if (out.kind == TargetKind::RenderTexture)
    {
        out.slot = std::string(value["slot"].string());
        if (out.slot.empty()) return fail(path, "a renderTexture target names its slot");
        const auto blend = value["blend"];
        out.blend = slotBlend(blend.string());
        if (!blend.isNull() && out.blend == SlotBlend::Slot) return fail(path, "unknown blend");
    }
    else
    {
        auto group = std::int64_t{};
        if (value.has("group") && !whole(value["group"], 0, 15, group)) return fail(path, "group must be 0..15");
        out.group = static_cast<std::uint32_t>(group);
        if (out.group > 0 && out.group >= sortGroups.size()) return fail(path, "group names a missing Sort Group");
        out.globalOrder = out.group < sortGroups.size() ? sortGroups[out.group] : 0;
    }
    auto order = std::int64_t{};
    if (value.has("order") && !whole(value["order"], 0, kLbMaxOrder, order)) return fail(path, "order must be 0..2^20");
    out.order = static_cast<std::uint32_t>(order);
    auto levelEntry = std::int64_t{levels::kLbNoLevels};
    if (value.has("levels") && !whole(value["levels"], 0, static_cast<std::int64_t>(levelEntries) - 1, levelEntry))
        return fail(path, "levels names a missing drawLevels entry");
    out.levels = static_cast<std::int32_t>(levelEntry);
    return true;
}

auto Reader::bounds(const json::Value& value, std::string_view where, Bounds fallback, Bounds& out) -> bool
{
    out = fallback;
    if (value.isNull()) return true;
    const auto path = std::string(where) + ".bounds";
    if (!value.isObject()) return fail(path, "expected an object");
    const auto mode = value["mode"].string();
    if (mode == "auto") out.mode = BoundsMode::Auto;
    else if (mode == "fixed") out.mode = BoundsMode::Fixed;
    else if (mode == "camera") out.mode = BoundsMode::Camera;
    else return fail(path, "unknown mode");
    out.padding = 0;
    if (value.has("padding") && (!finite(value["padding"], out.padding) || out.padding < 0 || out.padding > kLbMaxBoundsPadding))
        return fail(path, "padding must be 0..1e6");
    const auto vector = [&](const char* name, std::array<double, 3>& lanes, bool positive) {
        const auto& item = value[name];
        if (item.isNull()) return true;
        if (!item.isArray() || item.size() != 3) return false;
        for (auto lane = 0u; lane < 3; ++lane)
            if (!finite(item.at(lane), lanes[lane]) || std::fabs(lanes[lane]) > kLbMaxBoundsLane || (positive && lanes[lane] < 0))
                return false;
        return true;
    };
    out.center = {};
    out.extent = {};
    if (!vector("center", out.center, false)) return fail(path, "center must be 3 numbers within ±1e7");
    if (!vector("extent", out.extent, true)) return fail(path, "extent must be 3 numbers in 0..1e7");
    if (out.mode != BoundsMode::Auto && !value.has("extent")) return fail(path, "fixed and camera bounds need an extent");
    return true;
}

auto Reader::input(const json::Value& value, std::string_view where, Input& out) -> bool
{
    out = {};
    const auto path = std::string(where);
    if (!value.isObject()) return fail(path, "expected an object");
    out.id = std::string(value["id"].string());
    auto width = std::int64_t{}, component = std::int64_t{};
    if (out.id.empty() || !whole(value["width"], 1, 4, width)) return fail(path, "an input needs an id and width 1..4");
    out.width = static_cast<std::uint32_t>(width);
    if (value.has("sourceComponent") && (!whole(value["sourceComponent"], 0, 3, component) || component + width > 4))
        return fail(path, "sourceComponent + width must be at most 4");
    out.sourceComponent = static_cast<std::uint32_t>(component);
    if (!optionalId(value["sourceNodeId"], path + ".sourceNodeId", out.source)) return false;
    const auto& defaults = value["defaults"];
    if (!defaults.isArray() || defaults.size() != out.width) return fail(path, "defaults must have width numbers");
    for (auto lane = 0u; lane < out.width; ++lane)
        if (!finite(defaults.at(lane), out.defaults[lane])) return fail(path, "defaults must be finite");
    const auto& parameter = value["materialParameter"];
    if (parameter.isNull()) return true;
    if (!parameter.isObject()) return fail(path + ".materialParameter", "expected an object");
    auto result = MaterialParameter{};
    result.name = std::string(parameter["name"].string());
    const auto kind = parameter["kind"].string();
    if (kind.empty()) result.vector = out.width > 1;
    else if (kind == "scalar" || kind == "vector") result.vector = kind == "vector";
    else return fail(path + ".materialParameter", "kind must be scalar or vector");
    auto slot = std::int64_t{}, association = std::int64_t{}, index = std::int64_t{-1};
    if (result.name.empty() || !whole(parameter["slot"], 0, 255, slot) ||
        (parameter.has("association") && !whole(parameter["association"], 0, 2, association)) ||
        (parameter.has("index") && !whole(parameter["index"], -1, 255, index)))
        return fail(path + ".materialParameter", "needs a name, slot 0..255, association 0..2 and index -1..255");
    result.slot = static_cast<std::int32_t>(slot);
    result.association = static_cast<std::int32_t>(association);
    result.index = static_cast<std::int32_t>(index);
    out.parameter = std::move(result);
    return true;
}

auto Reader::resources(const json::Value& item, std::string_view where, std::vector<MaterialSlot>& materials,
    std::vector<Texture>& textures, std::vector<Input>& inputs) -> bool
{
    materials.clear();
    textures.clear();
    inputs.clear();
    const auto path = std::string(where);
    const auto& materialList = item["materials"];
    if (!materialList.isNull() && !materialList.isArray()) return fail(path + ".materials", "expected an array");
    for (const auto& entry : materialList.items())
    {
        auto slot = std::int64_t{};
        if (!entry.isObject() || !whole(entry["slot"], 0, 255, slot) || !entry["path"].isString())
            return fail(path + ".materials", "each entry needs slot 0..255 and a path");
        materials.push_back({static_cast<std::int32_t>(slot), std::string(entry["path"].string())});
    }
    const auto& textureList = item["textures"];
    if (!textureList.isNull() && !textureList.isArray()) return fail(path + ".textures", "expected an array");
    for (const auto& entry : textureList.items())
    {
        auto slot = std::int64_t{}, association = std::int64_t{}, index = std::int64_t{-1};
        if (!entry.isObject() || entry["name"].string().empty() || !whole(entry["slot"], 0, 255, slot) ||
            (entry.has("association") && !whole(entry["association"], 0, 2, association)) ||
            (entry.has("index") && !whole(entry["index"], -1, 255, index)))
            return fail(path + ".textures", "each entry needs a name, slot 0..255, association 0..2 and index -1..255");
        textures.push_back({std::string(entry["name"].string()), static_cast<std::int32_t>(slot),
            std::string(entry["path"].string()), static_cast<std::int32_t>(association), static_cast<std::int32_t>(index)});
    }
    const auto& inputList = item["inputs"];
    if (!inputList.isNull() && !inputList.isArray()) return fail(path + ".inputs", "expected an array");
    if (inputList.size() > 256) return fail(path + ".inputs", "at most 256 inputs");
    for (auto index = 0u; index < inputList.size(); ++index)
    {
        inputs.emplace_back();
        if (!input(inputList.at(index), path + ".inputs[" + std::to_string(index) + "]", inputs.back())) return false;
    }
    return true;
}

auto Reader::renderGraph(const json::Value& value, std::string_view where, Kind kind, Draw& draw) -> bool
{
    const auto path = std::string(where) + ".renderGraph";
    auto& bytes = draw.renderGraphBytes;
    if (value.string().empty() || !decodeBase64(value.string(), bytes) ||
        RenderGraphProgram::load(bytes.data(), bytes.size(), draw.renderGraph) != Result::Ok)
        return fail(path, "missing or invalid Render Graph");
    struct Slot { const char* id; std::uint8_t width; };
    static const Slot sprite[] = {{"position", 3}, {"right", 3}, {"up", 3}, {"size", 2}, {"color", 4}};
    static const Slot model[] = {{"position", 3}, {"xAxis", 3}, {"yAxis", 3}, {"zAxis", 3}, {"scale", 3}, {"color", 4}};
    static const Slot metaball[] = {{"position", 3}, {"radius", 1}, {"weight", 1}, {"color", 4}};
    static const Slot decal[] = {{"position", 3}, {"xAxis", 3}, {"yAxis", 3}, {"zAxis", 3}, {"size", 3}, {"color", 4}};
    static const Slot project[] = {{"position", 3}};
    static const Slot light[] = {{"position", 3}, {"color", 4}, {"brightness", 1}, {"radius", 1}};
    const Slot* slots = kind == Kind::Project ? project : kind == Kind::Light ? light : kind == Kind::Model ? model : kind == Kind::Metaball ? metaball : kind == Kind::Decal ? decal : sprite;
    const auto count = kind == Kind::Project ? 1u : kind == Kind::Model || kind == Kind::Decal ? 6u : kind == Kind::Metaball || kind == Kind::Light ? 4u : 5u;
    for (auto slot = 0u; slot < count; ++slot)
    {
        const auto found = draw.renderGraph->find(slots[slot].id);
        const auto* output = found < 0 ? nullptr : draw.renderGraph->output(static_cast<std::size_t>(found));
        if (!output || output->width != slots[slot].width)
            return fail(path, std::string("the Render Graph needs output ") + slots[slot].id + " (width " +
                std::to_string(slots[slot].width) + ")");
        // Sorting and Auto bounds take it for a place in the world.
        if (kind == Kind::Project && output->space != RenderGraphSpace::Position)
            return fail(path, "the output position of a project's renderer must have the space Position");
        // The list of lights is in host units: a place and a length convert, a brightness does not.
        if (kind == Kind::Light && output->space != (slot == 0 ? RenderGraphSpace::Position : slot == 3 ? RenderGraphSpace::Length : RenderGraphSpace::None))
            return fail(path, std::string("the output ") + slots[slot].id + " of a light has the wrong space");
        draw.renderSlots[slot] = static_cast<std::int32_t>(output->offset);
    }
    return true;
}

// What is wrong with the bits for this draw, or null. sorts: it sorts by the view depth or the distance.
auto viewDependenceProblem(std::uint32_t bits, bool ribbon, bool sorts) noexcept -> const char*
{
    if (bits > kLbViewDependentAll) return "must be ViewDependence bits (0..15); compile the package again if another version wrote it";
    if (((bits & kLbViewDependentSort) && (ribbon || !sorts)) || ((bits & kLbViewDependentRibbonFacing) && !ribbon))
        return "does not fit this draw; another version compiled the package: compile it again";
    return nullptr;
}

auto viewDependenceBits(const json::Value& item, bool ribbon, std::uint32_t& out) -> const char*
{
    if (!item.has("viewDependent")) return nullptr;
    const auto& value = item["viewDependent"];
    const auto number = value.number();
    if (!value.isNumber() || !(number >= 0 && number <= kLbViewDependentAll) ||
        number != static_cast<double>(static_cast<std::uint32_t>(number)))
        return "must be a whole number of ViewDependence bits (0..15); compile the package again if another version wrote it";
    const auto bits = static_cast<std::uint32_t>(number);
    const auto sort = item["sortMode"].string();
    if (const auto* problem = viewDependenceProblem(bits, ribbon, sort == "viewDepth" || sort == "distance")) return problem;
    out = bits;
    return nullptr;
}

auto viewDependence(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool
{
    const auto* problem = viewDependenceBits(item, draw.kind == Kind::Ribbon, draw.viewDependent);
    return !problem || reader.fail(path + ".viewDependent", problem);
}

} // namespace liberafx::draw::detail

namespace liberafx::draw {

namespace draw_description_detail {
using detail::Reader;

const auto cpuBounds = Bounds{BoundsMode::Auto, 0.5, {}, {}};

// #168 the renderer's per-particle Sort Mode (absent = none).
auto sortMode(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool
{
    if (!item.has("sortMode")) return true;
    const auto text = std::string(item["sortMode"].string());
    if (!parseParticleSortMode(text.c_str(), draw.sortMode))
        return reader.fail(path, "sortMode must be none, viewDepth, distance, oldestFirst or youngestFirst");
    // #226 the method (absent = exact) and its resolution (cells per axis or buckets).
    if (item.has("sortMethod"))
    {
        const auto method = std::string(item["sortMethod"].string());
        if (!parseParticleSortMethod(method.c_str(), draw.sortMethod))
            return reader.fail(path, "sortMethod must be exact, cells or buckets");
        const auto resolution = item["sortResolution"].number();
        draw.sortResolution = resolution >= 0 && resolution <= 4096 && resolution == static_cast<double>(static_cast<std::uint32_t>(resolution))
            ? static_cast<std::uint32_t>(resolution) : 0xffffffffu;
    }
    if (!validParticleSortSettings({draw.sortMode, draw.sortMethod, draw.sortResolution}))
        return reader.fail(path, "sortMethod cells needs sortResolution 2..8 and buckets 16..512, with sortMode viewDepth or distance");
    return true;
}

auto common(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool
{
    if (!reader.id(item["nodeId"], draw.nodeId)) return reader.fail(path, "missing or bad nodeId");
    if (!detail::viewDependence(reader, item, path, draw)) return false;
    return reader.target(item["target"], path, draw.target) &&
        reader.bounds(item["bounds"], path, cpuBounds, draw.bounds) &&
        reader.rows(item["drawMatrixRowNodeIds"], path + ".drawMatrixRowNodeIds", draw.drawMatrix) &&
        reader.optionalId(item["proceduralTexture"], path + ".proceduralTexture", draw.proceduralTexture) &&
        reader.optionalId(item["proceduralMaterial"], path + ".proceduralMaterial", draw.proceduralMaterial) &&
        reader.optionalId(item["proceduralModel"], path + ".proceduralModel", draw.proceduralModel) &&
        sortMode(reader, item, path, draw);
}

// The packet of a gpuRenderGraph with its outputs and names.
auto graphSource(Reader& reader, const json::Value& graph, const std::string& where, gpu_payload::detail::GraphSource& out) -> bool
{
    const auto& outputs = graph["outputs"];
    if (!graph.isObject() || !outputs.isArray()) return reader.fail(where, "expected a compiled Render Graph");
    auto stride = std::int64_t{};
    if (!reader.whole(graph["stride"], 1, 64, stride)) return reader.fail(where + ".stride", "must be 1..64");
    out.stride = static_cast<std::uint32_t>(stride);
    const auto text = graph["base64"].string();
    if (text.size() > gpu_payload::detail::kLbMaxRenderPacket / 3 * 4 || !gpu_payload::decodeBase64(text.data(), text.size(), out.packet))
        return reader.fail(where + ".base64", "missing or not canonical Base64 (at most 1 MiB)");
    for (const auto& output : outputs.items())
    {
        auto offset = std::int64_t{}, width = std::int64_t{};
        if (!reader.whole(output["offset"], 0, 63, offset) || !reader.whole(output["width"], 1, 4, width))
            return reader.fail(where + ".outputs", "an output needs its id, and an offset and width inside the stride");
        out.outputs.push_back({output["id"].string(), static_cast<std::uint32_t>(offset), static_cast<std::uint32_t>(width)});
    }
    for (const auto& item : graph["operators"].items())
    {
        auto number = std::int64_t{};
        if (!reader.whole(item["op"], 0, 0xffff, number)) return reader.fail(where + ".operators", "an operator needs its number and name");
        out.names.operators.push_back({static_cast<std::uint32_t>(number), item["name"].string()});
    }
    for (const auto& pack : graph["operatorPacks"].items())
        out.names.packs.push_back({pack["id"].string(), pack["table"].string(), pack["version"].string(), pack["source"].string()});
    return true;
}

// #151 2b, #285 stage 2: a CPU sprite's or model's gpuRenderGraph (the GPU renderer's renderGraph object plus
// customStride and cpuInputs), checked against that renderer's output slots.
auto cpuRendererGpu(Reader& reader, const json::Value& item, const std::string& path, Draw& draw,
    gpu_payload::RendererKind kind) -> bool
{
    const auto& fallback = item["gpuRenderFallback"];
    if (!fallback.isNull())
    {
        if (!fallback.isString()) return reader.fail(path + ".gpuRenderFallback", "must be a string");
        draw.gpuRenderFallback = std::string(fallback.string());
    }
    const auto& graph = item["gpuRenderGraph"];
    if (graph.isNull()) return true;
    const auto where = path + ".gpuRenderGraph";
    auto out = CpuSpriteGpuProgram{};
    auto stride = std::int64_t{};
    if (!reader.whole(graph["customStride"], 0, 64, stride)) return reader.fail(where + ".customStride", "must be 0..64");
    out.customStride = static_cast<std::uint32_t>(stride);
    // The packet reads the CPU values (seed, id, normalized age, Custom) as the CustomData attributes, from the first named slot on
    auto program = std::make_shared<gpu_payload::RenderProgram>();
    auto packet = gpu_payload::detail::GraphSource{};
    if (!graphSource(reader, graph, where, packet) ||
        !gpu_payload::detail::renderProgram(reader, std::move(packet), where, kind, false, *program,
            out.customStride))
        return false;
    // #394: an uploaded CPU particle has no Seed or Alive of its own (docs/design/particle-layout.md, "Uploaded CPU particles"):
    // its seed and Custom values are CustomData words, and another value uses the place.
    if (program->reads & ~gpu::kLbGpuUploadReads)
        return reader.fail(where, "the packet reads Seed or Alive from the particle, where a CPU particle has none");
    out.particleLayout = gpu::gpuUploadLayout(program->reads);
    const auto& inputs = graph["cpuInputs"];
    if (!inputs.isArray()) return reader.fail(where + ".cpuInputs", "must be an array");
    for (auto index = std::size_t{}; index < inputs.size(); ++index)
    {
        const auto& value = inputs.at(index);
        const auto at = where + ".cpuInputs[" + std::to_string(index) + "]";
        auto input = CpuSpriteGpuInput{};
        const auto source = value["source"].string();
        if (source == "seed") input.source = CpuSpriteGpuInput::Source::Seed;
        else if (source == "id") input.source = CpuSpriteGpuInput::Source::Id;
        else if (source == "normalizedAge") input.source = CpuSpriteGpuInput::Source::NormalizedAge;
        else if (source == "orientation") input.source = CpuSpriteGpuInput::Source::Orientation;
        else if (source == "custom") input.source = CpuSpriteGpuInput::Source::Custom;
        else return reader.fail(at, "source must be seed, id, normalizedAge, orientation or custom");
        auto slot = std::int64_t{}, offset = std::int64_t{}, width = std::int64_t{};
        const auto expected = input.source == CpuSpriteGpuInput::Source::Orientation ? 4 : 1;
        if (!reader.whole(value["index"], 0, 255, slot) || !reader.whole(value["offset"], 0, 63, offset) ||
            !reader.whole(value["width"], expected, expected, width) || offset + width > stride)
            return reader.fail(at, "needs an index, and an offset and width inside customStride");
        input.index = static_cast<std::uint32_t>(slot);
        input.offset = static_cast<std::uint32_t>(offset);
        input.width = static_cast<std::uint32_t>(width);
        out.inputs.push_back(input);
    }
    const auto& position = graph["positionSource"];
    if (!position.isNull())
    {
        const auto source = position.isString() ? std::string(position.string()) : std::string();
        if (source == "particle") out.positionSource = CpuSpriteGpuProgram::PositionSource::Particle;
        else if (source == "drawnParticle") out.positionSource = CpuSpriteGpuProgram::PositionSource::DrawnParticle;
        else return reader.fail(where + ".positionSource", "must be particle or drawnParticle");
    }
    const auto& boundsFallback = graph["boundsFallback"];
    if (!boundsFallback.isNull())
    {
        if (!boundsFallback.isString()) return reader.fail(where + ".boundsFallback", "must be a string");
        out.boundsFallback = std::string(boundsFallback.string());
    }
    const auto& size = graph["sizeSource"];
    if (!size.isNull())
    {
        const auto source = size.isString() ? std::string(size.string()) : std::string();
        if (source == "particle") out.sizeSource = CpuSpriteGpuProgram::SizeSource::Particle;
        else if (source == "constant")
        {
            const auto& constant = graph["sizeConstant"];
            if (!constant.isArray() || constant.size() != 2 || !constant.at(0).isNumber() || !constant.at(1).isNumber())
                return reader.fail(where + ".sizeConstant", "must be two numbers");
            out.sizeSource = CpuSpriteGpuProgram::SizeSource::Constant;
            out.sizeConstant[0] = constant.at(0).number();
            out.sizeConstant[1] = constant.at(1).number();
        }
        else return reader.fail(where + ".sizeSource", "must be particle or constant");
    }
    out.program = std::move(program);
    draw.gpuRenderGraph = std::move(out);
    return true;
}

auto sprite(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Sprite;
    if (!common(reader, item, path, draw)) return false;
    draw.material = std::string(item["material"].string());
    if (draw.material.empty()) return reader.fail(path, "a sprite names its material");
    if (item.has("blendMode") || draw.material == "builtin:default-sprite-additive")
        return reader.fail(path, "only a material decides how it blends now; export the effect again");
    const auto& soft = item["softParticles"];
    if (!soft.isNull())
    {
        // #219: only the built-in default sprite material fades; the compiler writes it for no other.
        if (!soft.isObject() || !reader.finite(soft["distance"], draw.soft.distance) ||
            !reader.finite(soft["cameraFadeStart"], draw.soft.fadeStart) ||
            !reader.finite(soft["cameraFadeLength"], draw.soft.fadeLength) || !draw.soft.valid())
            return reader.fail(path + ".softParticles",
                "needs distance 0..100, cameraFadeStart 0..10000 and cameraFadeLength 0..10000 (metres)");
        if (draw.material != "builtin:default-sprite-alpha")
            return reader.fail(path + ".softParticles", "only a sprite drawn with the built-in default material has softParticles");
    }
    if (!reader.renderGraph(item["renderGraph"], path, Kind::Sprite, draw) || !cpuRendererGpu(reader, item, path, draw, gpu_payload::RendererKind::Sprite) ||
        !detail::materialParameters(reader, item, path, true, draw.renderGraph->stride(), draw.materialParameters) ||
        !reader.resources(item, path, draw.materials, draw.textures, draw.inputs))
        return false;
    if (item.has("drawScale") && (!reader.finite(item["drawScale"], draw.drawScale) || draw.drawScale <= 0 ||
            draw.drawScale > 1e30))
        return reader.fail(path, "drawScale must be a positive number");
    if (item.has("frameBlend") && !item["frameBlend"].isBool()) return reader.fail(path, "frameBlend must be a boolean");
    draw.frameBlend = item["frameBlend"].boolean();
    const auto& animation = item["spriteAnimation"];
    if (!animation.isNull())
    {
        auto version = std::int64_t{}, parts = std::int64_t{};
        if (!animation.isObject() || !reader.whole(animation["version"], 1, 1, version) ||
            !reader.whole(animation["partCount"], 0, 65536, parts) || !animation["values"].isArray())
            return reader.fail(path + ".spriteAnimation", "needs version 1, partCount and values");
        auto result = SpriteAnimation{static_cast<std::uint32_t>(version), static_cast<std::uint32_t>(parts), {}};
        for (const auto& value : animation["values"].items())
        {
            auto number = 0.0;
            if (!reader.finite(value, number)) return reader.fail(path + ".spriteAnimation", "values must be finite");
            result.values.push_back(number);
        }
        draw.spriteAnimation = std::move(result);
    }
    return detail::materialCustomSlots(reader, item, path, draw);
}

} // namespace draw_description_detail

auto detail::materialCustomSlots(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool
{
    const auto& custom = item["materialCustomSlots"];
    if (custom.isNull()) return true;
    if (!custom.isArray() || custom.size() < 16 || !draw.proceduralMaterial)
        return reader.fail(path + ".materialCustomSlots", "needs at least 16 slots and a Procedural Material");
    for (const auto& value : custom.items())
    {
        auto slot = std::int64_t{};
        if (!reader.whole(value, -1, 1 << 20, slot)) return reader.fail(path + ".materialCustomSlots", "bad slot");
        draw.materialCustomSlots.push_back(static_cast<std::int32_t>(slot));
    }
    return true;
}
using namespace draw_description_detail;

// #300 an engine parameter wired to a graph value is set on the material each frame, so every effect has its own.
auto detail::unmergedReason(const Draw& draw) -> std::string
{
    if (draw.kind != Kind::Sprite && draw.kind != Kind::Model && draw.kind != Kind::Decal) return {};
    const auto& inputs = draw.model ? draw.model->inputs : draw.inputs;
    const auto& materials = draw.model ? draw.model->materials : draw.materials;
    auto names = std::string{};
    const std::string* path = nullptr;
    for (const auto& input : inputs)
    {
        if (!input.parameter || !input.source) continue;
        for (const auto& material : materials)
            if (!path && material.slot == input.parameter->slot) path = &material.path;
        names += (names.empty() ? "" : ", ") + input.parameter->name;
    }
    if (names.empty()) return {};
    return (path ? *path : draw.material) + ": animated material parameter " + names +
        ": each effect has its own material, so its draws do not merge with other effects" +
        // Sprites and models can pass the value with each instance instead.
        (draw.kind == Kind::Decal ? "" : "; a material parameter on the Render Output (Libera Parameter in the material) keeps them merged");
}

// The Material pin merge: the card's Engine Material slots replace the model's slots of the same number, and the
// model's textures and material parameters for those slots give way to the card's.
void detail::mergeMaterialPin(Model& model, std::vector<MaterialSlot> materials, std::vector<Texture> textures,
    std::vector<Input> inputs)
{
    const auto replaced = [&materials](std::int32_t slot) {
        for (const auto& material : materials)
            if (material.slot == slot) return true;
        return false;
    };
    auto keptMaterials = std::vector<MaterialSlot>{};
    for (auto& material : model.materials)
        if (!replaced(material.slot)) keptMaterials.push_back(std::move(material));
    for (auto& material : materials) keptMaterials.push_back(std::move(material));
    model.materials = std::move(keptMaterials);
    auto keptTextures = std::vector<Texture>{};
    for (auto& texture : model.textures)
        if (!replaced(texture.slot)) keptTextures.push_back(std::move(texture));
    for (auto& texture : textures) keptTextures.push_back(std::move(texture));
    model.textures = std::move(keptTextures);
    auto keptInputs = std::vector<Input>{};
    for (auto& input : model.inputs)
        if (!input.parameter || !replaced(input.parameter->slot)) keptInputs.push_back(std::move(input));
    // Card parameters go before the placement inputs, which stay last.
    auto placement = keptInputs.end();
    for (auto it = keptInputs.begin(); it != keptInputs.end(); ++it)
        if (!it->parameter) { placement = it; break; }
    keptInputs.insert(placement, std::make_move_iterator(inputs.begin()), std::make_move_iterator(inputs.end()));
    model.inputs = std::move(keptInputs);
}

namespace draw_description_detail {

auto model(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Model;
    if (!common(reader, item, path, draw) || !reader.renderGraph(item["renderGraph"], path, Kind::Model, draw) ||
        !cpuRendererGpu(reader, item, path, draw, gpu_payload::RendererKind::Model) ||
        !detail::materialParameters(reader, item, path, false, draw.renderGraph->stride(), draw.materialParameters))
        return false;
    const auto& value = item["model"];
    const auto modelPath = path + ".model";
    if (!value.isObject() || value["kind"].string() != "model") return reader.fail(modelPath, "expected a model object");
    auto result = Model{};
    result.assetPath = std::string(value["assetPath"].string());
    if (result.assetPath.empty() && !draw.proceduralModel) return reader.fail(modelPath, "no model asset");
    if (!reader.resources(value, modelPath, result.materials, result.textures, result.inputs)) return false;
    auto materials = std::vector<MaterialSlot>{};
    auto textures = std::vector<Texture>{};
    auto inputs = std::vector<Input>{};
    if (!reader.resources(item, path, materials, textures, inputs)) return false;
    if (!materials.empty() || !textures.empty() || !inputs.empty())
        detail::mergeMaterialPin(result, std::move(materials), std::move(textures), std::move(inputs));
    draw.model = std::move(result);
    return true;
}

auto decal(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Decal;
    if (!common(reader, item, path, draw)) return false;
    // Decals land on the scene the camera sees: no render-texture Target, no Procedural Material.
    if (draw.target.kind != TargetKind::Framebuffer) return reader.fail(path, "a decal draws into the framebuffer only");
    if (draw.proceduralMaterial || draw.proceduralModel || draw.proceduralTexture)
        return reader.fail(path, "a decal takes an Engine Material, not a Procedural Material");
    draw.decal = {};
    if (item.has("maxAngle") &&
        (!reader.finite(item["maxAngle"], draw.decal.maxAngle) || draw.decal.maxAngle <= 0 || draw.decal.maxAngle > 180))
        return reader.fail(path, "maxAngle must be in (0, 180]");
    return reader.renderGraph(item["renderGraph"], path, Kind::Decal, draw) &&
        reader.resources(item, path, draw.materials, draw.textures, draw.inputs);
}

auto light(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Light;
    if (!common(reader, item, path, draw)) return false;
    // Light falls on the scene the camera sees, and it has no surface of its own.
    if (draw.target.kind != TargetKind::Framebuffer) return reader.fail(path, "a light draws into the framebuffer only");
    if (draw.proceduralMaterial || draw.proceduralModel || draw.proceduralTexture || item.has("materials"))
        return reader.fail(path, "a light takes no material");
    draw.light = {};
    const auto type = item["lightType"].string();
    if (type == "engine") draw.light.type = LightType::Engine;
    else if (type != "fake") return reader.fail(path, "lightType must be fake or engine");
    auto maximum = std::int64_t{};
    if (!reader.whole(item["maxLights"], 1, kLbMaxLights, maximum)) return reader.fail(path, "maxLights must be 1..4096");
    draw.light.maximum = static_cast<std::uint32_t>(maximum);
    return reader.renderGraph(item["renderGraph"], path, Kind::Light, draw);
}

auto project(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Project;
    return common(reader, item, path, draw) && detail::projectFields(reader, item, path, draw);
}

auto metaball(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Metaball;
    if (!common(reader, item, path, draw) || !reader.renderGraph(item["renderGraph"], path, Kind::Metaball, draw) ||
        !reader.resources(item, path, draw.materials, draw.textures, draw.inputs))
        return false;
    return reader.metaball(item, path, draw.metaball);
}

auto scene(Reader& reader, const json::Value& item, const std::string& path, bool includePreview,
    std::vector<Draw>& draws) -> bool
{
    if (!item.isObject()) return reader.fail(path, "expected an object");
    const auto kind = item["kind"].string();
    // #155: Ribbon renderers are read with the other renderers (cpuParticles[]).
    if (kind == "ribbon") return reader.fail(path, "a ribbon belongs in cpuParticles[]");
    if (kind == "debugText" || kind == "debugModel")
    {
        if (!item["previewOnly"].boolean()) return reader.fail(path, "debug draws are preview-only");
        auto version = std::int64_t{};
        if (!reader.whole(item["debugVersion"], 1, 1000, version)) return reader.fail(path, "bad debugVersion");
        if (version > 1) return reader.fail(path, "debugVersion newer than this runtime", Result::UnsupportedBinary);
        if (!includePreview) return true;
        auto draw = Draw{};
        draw.kind = kind == "debugText" ? Kind::DebugText : Kind::DebugModel;
        if (!common(reader, item, path, draw) || !reader.resources(item, path, draw.materials, draw.textures, draw.inputs))
            return false;
        draw.text = std::string(item["text"].string());
        draw.material = std::string(item["assetPath"].string());
        if (!reader.finite(item["size"], draw.textSize) || draw.textSize <= 0 || draw.textSize > kLbMaxDebugSize)
            return reader.fail(path, "size must be in (0, 1e4]");
        if (draw.kind == Kind::DebugText && (!item["text"].isString() || draw.text.size() > kLbMaxDebugTextBytes ||
                draw.text.find('\0') != std::string::npos))
            return reader.fail(path, "text must be at most 1024 bytes without NUL");
        if (draw.kind == Kind::DebugModel && (draw.material.empty() || draw.material.size() > kLbMaxDebugAssetBytes))
            return reader.fail(path, "assetPath must be 1..512 bytes");
        // The world Matrix rows and the visibility, once each.
        auto seen = 0u;
        for (const auto& input : draw.inputs)
        {
            const auto row = input.id.size() == 4 && input.id.compare(0, 3, "row") == 0 && input.id[3] >= '0' &&
                input.id[3] <= '3';
            const auto bit = row ? 1u << (input.id[3] - '0') : input.id == "visible" ? 16u : 0u;
            if (!bit || (seen & bit) || input.width != (row ? 4u : 1u))
                return reader.fail(path + ".inputs", "debug draws take row0..row3 (width 4) and visible (width 1) once each");
            seen |= bit;
        }
        if (seen != 31u) return reader.fail(path + ".inputs", "debug draws take row0..row3 and visible");
        draws.push_back(std::move(draw));
        return true;
    }
    // A Procedural Model is drawn by a Model renderer (its proceduralModel), not as a scene node of its own.
    if (kind == "proceduralModel") return reader.fail(path, "proceduralModel is not a scene draw");
    // Other kinds are not drawn by the scene.
    return true;
}

// Every procedural reference of a draw names a resource of this configuration, of the matching kind.
auto proceduralReferences(Reader& reader, RenderDescription& description) -> bool
{
    for (auto index = std::size_t{}; index < description.draws.size(); ++index)
    {
        auto& draw = description.draws[index];
        const auto check = [&](const std::optional<Id>& reference, ProceduralKind kind, const char* field) {
            if (!reference) return true;
            const auto* found = findProcedural(description, *reference);
            if (found && found->kind == kind) return true;
            return reader.fail("draws[" + std::to_string(index) + "]." + field,
                "names no procedural resource of that kind in this configuration");
        };
        if (draw.proceduralModel && draw.kind != Kind::Model)
            return reader.fail("draws[" + std::to_string(index) + "].proceduralModel", "only Model renderers draw one");
        // #351: a Vertex Animation takes the place of a Procedural Model, and its draw has the place in the animation.
        const auto* model = draw.proceduralModel ? findProcedural(description, *draw.proceduralModel) : nullptr;
        const auto moves = model && model->kind == ProceduralKind::VertexAnimation;
        if (moves != (draw.materialParameters.animation() >= 0))
            return reader.fail("draws[" + std::to_string(index) + "].animationOffset", "a Vertex Animation needs it, and nothing else has it");
        if ((!moves && !check(draw.proceduralModel, ProceduralKind::Model, "proceduralModel")) ||
            !check(draw.proceduralTexture, ProceduralKind::Texture, "proceduralTexture") ||
            !check(draw.proceduralMaterial, ProceduralKind::Material, "proceduralMaterial"))
            return false;
        if (draw.ribbon && draw.proceduralMaterial)
        {
            const auto& material = findProcedural(description, *draw.proceduralMaterial)->definition;
            // Of a Point Set only a rule that joins points two by two has a value to give: the link's random number (#479).
            draw.ribbon->particleValues = draw.ribbon->particles && (!draw.ribbon->pointSet || ribbon_adapter::joinsPairs(draw.ribbon->topology.rule)) &&
                procedural_adapter::particleRows(material) != 0;
            draw.ribbon->materialSlots = draw.materialCustomSlots;
        }
    }
    return true;
}

auto rowBindings(Reader& reader, const json::Value& list, const char* name, std::size_t width,
    std::vector<RowBinding>& out) -> bool
{
    out.clear();
    if (list.isNull()) return true;
    if (!list.isArray() || list.size() > 16) return reader.fail(name, "expected at most 16 entries");
    for (const auto& entry : list.items())
    {
        auto binding = RowBinding{};
        const auto& rows = entry["rowNodeIds"];
        if (!reader.id(entry["nodeId"], binding.nodeId) || !rows.isArray() || rows.size() != width)
            return reader.fail(name, "each entry needs nodeId and rowNodeIds");
        for (const auto& row : rows.items())
        {
            binding.rows.emplace_back();
            if (!reader.id(row, binding.rows.back())) return reader.fail(name, "bad row node id");
        }
        for (const auto& existing : out)
            if (existing.nodeId == binding.nodeId) return reader.fail(name, "two entries bind the same node");
        out.push_back(std::move(binding));
    }
    return true;
}
} // namespace draw_description_detail
using namespace draw_description_detail;

auto detail::Reader::metaball(const json::Value& item, std::string_view where, Metaball& out) -> bool
{
    out = {};
    const auto path = std::string(where);
    if (item.has("isoLevel") && (!finite(item["isoLevel"], out.isoLevel) || out.isoLevel <= 0 || out.isoLevel > 100))
        return fail(path, "isoLevel must be in (0, 100]");
    if (item.has("voxelSize") && (!finite(item["voxelSize"], out.voxelSize) || out.voxelSize <= 0 || out.voxelSize > 100))
        return fail(path, "voxelSize must be in (0, 100]");
    auto resolution = std::int64_t{48};
    if (item.has("maxGridResolution") && !whole(item["maxGridResolution"], 8, 96, resolution))
        return fail(path, "maxGridResolution must be 8..96");
    out.maxGridResolution = static_cast<std::uint32_t>(resolution);
    return true;
}

auto mayShareBatch(const RenderDescription& description, std::size_t draw, bool gpuParticles) noexcept -> bool
{
    if (draw >= description.draws.size() || gpuParticles) return false;
    const auto& own = description.draws[draw];
    if (own.kind != Kind::Sprite && own.kind != Kind::Model) return false;
    if (own.target.kind != TargetKind::Framebuffer || own.target.levels >= 0 || own.target.order != 0) return false;
    if (!own.gpuRenderGraph || !own.gpuRenderGraph->program || own.gpuRenderGraph->program->slots[0] < 0) return false;
    for (const auto& other : description.draws)
    {
        if (&other == &own) continue;
        if (other.kind == Kind::Ribbon) return false;
        const auto particles = other.kind == Kind::Sprite || other.kind == Kind::Model || other.kind == Kind::Metaball || other.kind == Kind::Decal;
        if (particles && other.target.kind == TargetKind::Framebuffer && other.target.group == own.target.group) return false;
    }
    return true;
}

auto describeRender(const std::uint8_t* json, std::size_t byteCount, RenderDescription& out, bool includePreview,
    DescribeError* error, std::uint32_t featureLevel, const json::Value* parsed) -> Result
{
    auto reader = Reader{};
    reader.featureLevel = featureLevel;
    auto result = RenderDescription{};
    const auto finish = [&](bool ok) {
        if (error) *error = reader.error;
        if (!ok) return reader.error.result == Result::Ok ? Result::InvalidBinary : reader.error.result;
        out = std::move(result);
        return Result::Ok;
    };
    try
    {
        auto own = json::Value{};
        const auto& root = parsed ? *parsed : own;
        auto parseError = json::ParseError{};
        if (!parsed && (!json || !json::parse(std::string_view(reinterpret_cast<const char*>(json), byteCount), own, &parseError)))
            return finish(reader.fail("render configuration", std::string("not JSON: ") +
                (parseError.message ? parseError.message : "no bytes") + " at byte " + std::to_string(parseError.offset)));
        if (!root.isObject() || root["type"].string() != "render_config")
            return finish(reader.fail("render configuration", "type must be render_config"));
        auto version = std::int64_t{formatVersions::kLbCpuParticleRenderConfiguration};
        if (root.has("cpuParticleVersion") && !reader.whole(root["cpuParticleVersion"], 1, 1000, version))
            return finish(reader.fail("cpuParticleVersion", "bad version"));
        if (version > formatVersions::kLbCpuParticleRenderConfiguration)
            return finish(reader.fail("cpuParticleVersion", "newer than this runtime", Result::UnsupportedBinary));
        if (root.has("renderView"))
        {
            result.renderView = std::string(root["renderView"].string());
            if (result.renderView.empty()) return finish(reader.fail("renderView", "expected a view name"));
        }
        const auto& groups = root["sortGroups"];
        if (!groups.isNull() && (!groups.isArray() || groups.size() > 16))
            return finish(reader.fail("sortGroups", "at most 16 Sort Groups"));
        for (const auto& group : groups.items())
        {
            auto order = std::int64_t{};
            if (!reader.whole(group["globalOrder"], kLbMinGlobalOrder, kLbMaxGlobalOrder, order))
                return finish(reader.fail("sortGroups", "globalOrder must be -128..127"));
            result.sortGroups.push_back(static_cast<std::int32_t>(order));
        }
        reader.sortGroups = result.sortGroups;
        if (auto message = std::string{}; levels::parse(root["drawLevels"], result.levels, message, featureLevel) != Result::Ok)
            return finish(reader.fail("drawLevels", message));
        reader.levelEntries = result.levels.entries.size();
        const auto& nodes = root["nodes"];
        if (!nodes.isNull() && (!nodes.isArray() || nodes.size() > 128)) return finish(reader.fail("nodes", "at most 128 nodes"));
        for (auto index = 0u; index < nodes.size(); ++index)
            if (!scene(reader, nodes.at(index), "nodes[" + std::to_string(index) + "]", includePreview, result.draws))
                return finish(false);
        const auto& particles = root["cpuParticles"];
        if (!particles.isNull() && (!particles.isArray() || particles.size() > 128))
            return finish(reader.fail("cpuParticles", "at most 128 renderers"));
        for (auto index = 0u; index < particles.size(); ++index)
        {
            const auto& item = particles.at(index);
            const auto path = "cpuParticles[" + std::to_string(index) + "]";
            if (!item.isObject()) return finish(reader.fail(path, "expected an object"));
            auto draw = Draw{};
            const auto kind = item["kind"].string();
            const auto ok = kind.empty() ? sprite(reader, item, path, draw)
                : kind == "ribbon" ? detail::ribbon(reader, item, path, draw)
                : kind == "model" ? model(reader, item, path, draw)
                : kind == "metaball" ? metaball(reader, item, path, draw)
                : kind == "decal" ? decal(reader, item, path, draw)
                : kind == "light" ? light(reader, item, path, draw)
                : kind == "project" ? project(reader, item, path, draw)
                : reader.fail(path, "unknown renderer kind");
            if (!ok) return finish(false);
            // #420: whose particles it draws; a ribbon names its source itself.
            if (draw.kind != Kind::Ribbon && !reader.id(item["systemNodeId"], draw.systemNodeId))
                return finish(reader.fail(path, "missing or bad systemNodeId (export the effect again)"));
            draw.unmerged = detail::unmergedReason(draw);
            result.draws.push_back(std::move(draw));
        }
        for (auto index = 0u; index < result.draws.size(); ++index)
            for (auto other = 0u; other < index; ++other)
                if (result.draws[other].nodeId == result.draws[index].nodeId)
                    return finish(reader.fail("render configuration", "two draws have the same nodeId"));
        result.draws.erase(std::remove_if(result.draws.begin(), result.draws.end(), [&](const Draw& draw) {
            return levels::leftOut(result.levels, draw.target.levels);
        }), result.draws.end());
        if (!rowBindings(reader, root["gpuDrawTransforms"], "gpuDrawTransforms", 4, result.gpuDrawTransforms) ||
            !rowBindings(reader, root["gpuEmitterTransforms"], "gpuEmitterTransforms", 4, result.gpuEmitterTransforms) ||
            !rowBindings(reader, root["gpuDiscontinuity"], "gpuDiscontinuity", 6, result.gpuDiscontinuity) ||
            !detail::procedural(reader, root, result) || !proceduralReferences(reader, result))
            return finish(false);
        return finish(true);
    }
    catch (...)
    {
        reader.error = {Result::InvalidArgument, "render configuration: out of memory"};
        return finish(false);
    }
}

} // namespace liberafx::draw
