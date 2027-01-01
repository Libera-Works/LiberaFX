// #139 draw descriptions (liberafx/engine/Renderer/LbDrawDescription.h): the unified rules on crafted render configurations, and
// (with a fixture directory) every render configuration of every compiled package there.
#include "DescribeText.h"
#include "../Procedural/ModelPacket.h"
#include "../Procedural/PixelProgramBuilder.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "../../Source/Renderer/LbDrawDescriptionDetail.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {
using namespace liberafx;
using namespace liberafx::draw;

const char* const id1 = "11111111-1111-1111-1111-111111111111";

// A list ribbon (no Render Graph needed) with the given target and bounds JSON, inside a render configuration.
auto config(const std::string& target, const std::string& bounds = "", const std::string& groups = "") -> std::string
{
    auto input = [](const char* name, int width, const char* defaults) {
        return std::string("{\"id\":\"") + name + "\",\"width\":" + std::to_string(width) +
            ",\"sourceNodeId\":null,\"sourceComponent\":0,\"defaults\":[" + defaults + "],\"materialParameter\":null}";
    };
    auto ribbon = std::string("{\"kind\":\"ribbon\",\"nodeId\":\"") + id1 + "\",\"assetPath\":\"builtin:engine-material\"," +
        "\"materials\":[{\"slot\":0,\"path\":\"/Game/M\"}],\"textures\":[],\"inputs\":[" + input("width", 1, "1") + "," +
        input("tint", 4, "1,1,1,1") + "," + input("position0", 3, "0,0,0") + "," + input("position1", 3, "1,0,0") + "]," +
        "\"ribbon\":{\"version\":1,\"sourceKind\":\"list\",\"sourceNodeId\":\"" + id1 + "\",\"capacity\":0,\"maxAge\":0," +
        "\"facing\":\"camera\",\"uvMode\":\"stretch\",\"up\":[0,1,0],\"repeatLength\":1,\"headLength\":0,\"tailLength\":0," +
        "\"headRatio\":0,\"tailRatio\":0,\"headU\":0,\"tailU\":0," +
        "\"points\":[{\"position\":[0,0,0],\"width\":1,\"color\":[1,1,1,1]},{\"position\":[1,0,0],\"width\":1,\"color\":[1,1,1,1]}]}";
    if (!target.empty()) ribbon += ",\"target\":" + target;
    if (!bounds.empty()) ribbon += ",\"bounds\":" + bounds;
    ribbon += "}";
    auto root = std::string("{\"type\":\"render_config\",\"renderView\":\"Minimap\",") +
        "\"cpuParticles\":[" + ribbon + "]";
    if (!groups.empty()) root += ",\"sortGroups\":" + groups;
    return root + "}";
}

auto describe(const std::string& json, RenderDescription& out, DescribeError* error = nullptr) -> Result
{
    return test::describe(json, out, error);
}

void rejects(const std::string& json)
{
    auto description = RenderDescription{};
    auto error = DescribeError{};
    if (describe(json, description, &error) == Result::Ok || error.message.empty())
    {
        std::fprintf(stderr, "accepted: %s\n", json.c_str());
        std::abort();
    }
}

void rules()
{
    auto description = RenderDescription{};
    require(describe(config(""), description) == Result::Ok);
    require(description.renderView == "Minimap" && description.draws.size() == 1);
    const auto& ribbon = description.draws[0];
    require(ribbon.kind == Kind::Ribbon && ribbon.ribbon && ribbon.ribbon->points.size() == 2 && ribbon.material == "builtin:engine-material");
    // #181, #647: a ribbon's look is its material. builtin:engine-material names its one material slot,
    // builtin:procedural-material its Procedural Material; there is no look without one.
    const auto withAsset = [](const std::string& asset, const std::string& materials) {
        auto json = config("");
        json.replace(json.find("\"assetPath\":\"builtin:engine-material\""), 37, "\"assetPath\":\"" + asset + "\"");
        const auto slots = std::string("\"materials\":[{\"slot\":0,\"path\":\"/Game/M\"}]");
        json.replace(json.find(slots), slots.size(), "\"materials\":[" + materials + "]");
        return json;
    };
    auto pinned = RenderDescription{};
    rejects(withAsset("builtin:default-ribbon", ""));
    rejects(withAsset("/Game/T_Ribbon", ""));
    require(describe(withAsset("builtin:engine-material", "{\"slot\":0,\"path\":\"/Game/M_Trail\"}"), pinned) == Result::Ok &&
        pinned.draws[0].materials.size() == 1);
    rejects(withAsset("builtin:engine-material", ""));
    rejects(withAsset("builtin:procedural-material", ""));
    require(ribbon.nodeId[0] == 0x11 && ribbon.nodeId[15] == 0x11);
    // No target: the framebuffer, group 0, order 0. No bounds: Auto with 0.5 padding.
    require(ribbon.target.kind == TargetKind::Framebuffer && ribbon.target.globalOrder == 0 && ribbon.target.order == 0);
    require(ribbon.bounds.mode == BoundsMode::Auto && ribbon.bounds.padding == 0.5);

    // Global Order comes from the Sort Group the target names.
    require(describe(config(R"({"kind":"framebuffer","group":1,"order":7})", "",
        R"([{"name":"Default","globalOrder":0},{"name":"Front","globalOrder":-128}])"), description) == Result::Ok);
    require(description.sortGroups.size() == 2 && description.draws[0].target.group == 1 &&
        description.draws[0].target.globalOrder == -128 && description.draws[0].target.order == 7);
    rejects(config(R"({"kind":"framebuffer","group":1})", "", R"([{"globalOrder":0},{"globalOrder":128}])"));
    rejects(config(R"({"kind":"framebuffer","group":2})", "", R"([{"globalOrder":0}])"));
    rejects(config(R"({"kind":"framebuffer","order":1048577})"));
    rejects(config(R"({"kind":"framebuffer","order":1.5})"));
    require(describe(config(R"({"kind":"framebuffer","order":1048576})"), description) == Result::Ok);
    // A missing kind is the framebuffer; an unknown kind is an error.
    require(describe(config(R"({"order":3})"), description) == Result::Ok && description.draws[0].target.order == 3);
    rejects(config(R"({"kind":"screen"})"));
    // Render textures name a slot and may override its blend.
    require(describe(config(R"({"kind":"renderTexture","slot":"Distortion","blend":"Max","order":2})"), description) ==
        Result::Ok);
    require(description.draws[0].target.kind == TargetKind::RenderTexture && description.draws[0].target.slot == "Distortion" &&
        description.draws[0].target.blend == SlotBlend::Max && description.draws[0].target.globalOrder == 0);
    rejects(config(R"({"kind":"renderTexture"})"));
    rejects(config(R"({"kind":"renderTexture","slot":"A","blend":"Screen"})"));

    // Bounds: malformed is an error, not a silent fallback.
    require(describe(config("", R"({"mode":"fixed","padding":0,"center":[0,1,0],"extent":[2,2,2]})"), description) ==
        Result::Ok);
    require(description.draws[0].bounds.mode == BoundsMode::Fixed && description.draws[0].bounds.extent[1] == 2 &&
        description.draws[0].bounds.center[1] == 1);
    require(describe(config("", R"({"mode":"auto","padding":1000000})"), description) == Result::Ok);
    rejects(config("", R"({"mode":"auto","padding":-1})"));
    rejects(config("", R"({"mode":"auto","padding":1000001})"));
    rejects(config("", R"({"mode":"fixed","extent":[1,1,20000000]})"));
    rejects(config("", R"({"mode":"fixed","extent":[1,-1,1]})"));
    rejects(config("", R"({"mode":"box","extent":[1,1,1]})"));

    rejects("{\"type\":\"something\"}");
    rejects("{\"type\":\"render_config\",\"cpuParticles\":[{\"kind\":\"hologram\",\"nodeId\":\"" + std::string(id1) + "\"}]}");
    rejects("not json");
    auto error = DescribeError{};
    // #517: what is wrong with a ribbon's Render Graph is what the message says.
    auto broken = config("");
    broken.insert(broken.find("\"assetPath\""), "\"renderGraph\":\"AAAA\",");
    require(describe(broken, description, &error) != Result::Ok && error.message.find("cpuParticles[0].renderGraph: this Render Graph is damaged") != std::string::npos);
    error = {};
    // The JSON of an older converter.
    const auto old = config("");
    require(describeRender(reinterpret_cast<const std::uint8_t*>(old.data()), old.size(), description, false, &error) == Result::UnsupportedBinary &&
        error.message.find("export the effect again") != std::string::npos);
    // #155: a ribbon in nodes[] is rejected (prerelease: no reader for the old place).
    {
        auto moved = config("");
        moved.replace(moved.find("\"cpuParticles\":["), 16, "\"nodes\":[");
        rejects(moved);
    }
    // Debug draws appear only with includePreview.
    auto debugInput = [](const char* name, int width) {
        return std::string("{\"id\":\"") + name + "\",\"width\":" + std::to_string(width) + ",\"sourceComponent\":0,\"defaults\":[" +
            (width == 4 ? "0,0,0,0" : "1") + "]}";
    };
    const auto rows = debugInput("row0", 4) + "," + debugInput("row1", 4) + "," + debugInput("row2", 4) + "," +
        debugInput("row3", 4);
    auto debugConfig = [&](const std::string& fields, const std::string& inputs, int version = 1) {
        return std::string("{\"type\":\"render_config\",\"nodes\":[{\"kind\":\"debugText\",\"previewOnly\":true,") +
            "\"assetPath\":\"\",\"debugVersion\":" + std::to_string(version) + ",\"nodeId\":\"" + id1 + "\"," + fields + ",\"inputs\":[" + inputs + "]}]}";
    };
    auto describePreview = [](const std::string& json, RenderDescription& out) {
        return test::describe(json, out, nullptr, true);
    };
    const auto debug = debugConfig("\"text\":\"hello\",\"size\":2", rows + "," + debugInput("visible", 1));
    require(describe(debug, description) == Result::Ok && description.draws.empty());
    require(describePreview(debug, description) == Result::Ok);
    require(description.draws.size() == 1 && description.draws[0].kind == Kind::DebugText &&
        description.draws[0].text == "hello" && description.draws[0].textSize == 2 && description.draws[0].inputs.size() == 5);
    // Debug rules: version 1, size (0, 1e4], text up to 1024 bytes, the five inputs once each.
    auto rejectsPreview = [&](const std::string& json) {
        if (describePreview(json, description) != Result::InvalidBinary)
        {
            std::fprintf(stderr, "accepted: %s\n", json.c_str());
            std::abort();
        }
    };
    rejectsPreview(debugConfig("\"text\":\"hello\",\"size\":2", rows + "," + debugInput("visible", 1), 2));
    rejectsPreview(debugConfig("\"text\":\"hello\",\"size\":0", rows + "," + debugInput("visible", 1)));
    rejectsPreview(debugConfig("\"text\":\"hello\",\"size\":10001", rows + "," + debugInput("visible", 1)));
    rejectsPreview(debugConfig("\"text\":\"" + std::string(1025, 'a') + "\",\"size\":1", rows + "," + debugInput("visible", 1)));
    rejectsPreview(debugConfig("\"text\":\"hello\",\"size\":1", rows));
    rejectsPreview(debugConfig("\"text\":\"hello\",\"size\":1", rows + "," + debugInput("visible", 1) + "," + debugInput("row0", 4)));
    rejectsPreview(debugConfig("\"text\":\"hello\",\"size\":1", rows + "," + debugInput("visible", 4)));

    // Two draws with one node id, or one GPU binding listed twice, are malformed.
    const auto twice = config("");
    const auto ribbonStart = twice.find("{\"kind\":\"ribbon\"");
    const auto entry = twice.substr(ribbonStart, twice.rfind("]}") - ribbonStart);
    rejects(twice.substr(0, ribbonStart) + entry + "," + entry + "]}");
    const auto binding = std::string("{\"nodeId\":\"") + id1 + "\",\"rowNodeIds\":[\"" + id1 + "\",\"" + id1 + "\",\"" + id1 +
        "\",\"" + id1 + "\"]}";
    require(describe("{\"type\":\"render_config\",\"gpuDrawTransforms\":[" + binding + "]}", description) == Result::Ok &&
        description.gpuDrawTransforms.size() == 1 && description.gpuDrawTransforms[0].rows.size() == 4);
    rejects("{\"type\":\"render_config\",\"gpuDrawTransforms\":[" + binding + "," + binding + "]}");
}

void materialPin()
{
    auto parameter = [](const char* id, std::int32_t slot) {
        auto input = Input{};
        input.id = id;
        input.parameter = MaterialParameter{id, false, slot, 0, -1};
        return input;
    };
    auto placement = Input{};
    placement.id = "position";
    placement.width = 3;
    auto model = Model{};
    model.materials = {{0, "/M0"}, {1, "/M1"}};
    model.textures = {{"Base", 0, "/T0", 0, -1}, {"Detail", 1, "/T1", 0, -1}};
    model.inputs = {parameter("Glow", 0), parameter("Rim", 1), placement};
    detail::mergeMaterialPin(model, {{1, "/Card"}}, {{"Mask", 1, "/TC", 0, -1}}, {parameter("Fade", 1)});
    // Slot 1 is the card's; slot 0 stays the model's; placement inputs stay last.
    require(model.materials.size() == 2 && model.materials[0].path == "/M0" && model.materials[1].path == "/Card");
    require(model.textures.size() == 2 && model.textures[0].name == "Base" && model.textures[1].name == "Mask");
    require(model.inputs.size() == 3 && model.inputs[0].id == "Glow" && model.inputs[1].id == "Fade" &&
        model.inputs[2].id == "position");
}

// What a renderer with these keys gives every instance, for a Render Graph of 23 values; empty, or what is wrong.
auto readParameters(const std::string& text, bool isSprite, MaterialParameters& out) -> std::string
{
    const auto keys = text.substr(1);
    auto message = std::string{};
    try
    {
        const auto bytes = blocks::test::drawBlock(std::string("{\"cpuParticles\":[{\"nodeId\":\"") + id1 + (keys == "}" ? "\"" : "\",") + keys + "]}");
        auto block = blocks::Block{};
        require(block.open(blocks::kLbDrawBlock, bytes.data(), bytes.size(), message) == blocks::BlockFault::None);
        auto reader = detail::Reader{};
        detail::materialParameters(detail::BlockReader{reader, block}, block.table<blocks::DrawRendererRecord>()[0], "draw", isSprite, 23, out);
        message = reader.error.message;
    }
    catch (const std::runtime_error& refused) { message = refused.what(); }
    return message;
}

// #300 stage 6: the parameters of every instance: contiguous channels, a gap holds zeros, a project default fills its place, a
// value that is not finite becomes the default.
void materialParameterBlocks()
{
    const auto read = readParameters;
    const auto item = [](const std::string& list) { return "{\"materialParameters\":[" + list + "]}"; };
    const auto glow = std::string{R"({"name":"studio.params/Glow","channel":32,"offset":19,"default":[1,2,3,4]})"};
    const auto rim = std::string{R"({"name":"studio.params/Rim","channel":40,"default":[5,6,7,8]})"};
    auto parameters = MaterialParameters{};
    require(read("{}", true, parameters).empty() && parameters.empty() && parameters.endChannel() == 0);
    require(read(item(rim + "," + glow), true, parameters).empty());
    require(parameters.firstChannel == 32 && parameters.blocks.size() == 3 && parameters.endChannel() == 44 && parameters.names[1].empty() &&
        parameters.names[2] == "studio.params/Rim");
    double row[23]{};
    for (auto index = 0; index < 23; ++index) row[index] = index;
    row[20] = std::numeric_limits<double>::infinity();
    float values[12]{};
    const auto unity = liberafx::EffectToHost{liberafx::CoordinateBasis::unity()};
    parameters.write(row, values, unity);
    require(!parameters.world() && parameters.reach(row, 23, 1) == 0);
    const float expected[12]{19, 2, 21, 22, 0, 0, 0, 0, 5, 6, 7, 8};
    require(std::memcmp(values, expected, sizeof(values)) == 0);
    // LIBERA FX's own ParticleTime: a model asks for it, a sprite always has it.
    const auto time = std::string{R"({"name":"libera.params/ParticleTime","channel":16,"offset":15,"default":[0,0,0,0]})"};
    require(read(item(time), false, parameters).empty() && parameters.firstChannel == 16);
    require(read(item(time), true, parameters).find("libera.params/ParticleTime") != std::string::npos);
    // #337: a Procedural Model's custom lanes, in a parameter only sprites have otherwise; the gap to ParticleTime holds zeros.
    const auto lanes = std::string{R"({"name":"libera.params/FlipbookCurrent","channel":4,"offset":19,"default":[0,0,0,0]})"};
    require(read(item(lanes + "," + time), false, parameters).empty() && parameters.firstChannel == 4 && parameters.blocks.size() == 4 &&
        parameters.blocks[1].offset < 0 && parameters.blocks[1].value[3] == 0);
    require(read(item(lanes), true, parameters).find("libera.params/FlipbookCurrent") != std::string::npos);
    require(!read(item(R"({"name":"libera.params/Color","channel":0,"default":[1,1,1,1]})"), false, parameters).empty());
    for (const auto* bad : {R"({"name":"a.params/B","channel":33,"offset":0,"default":[0,0,0,0]})", R"({"name":"a.params/B","channel":160,"default":[0,0,0,0]})",
             R"({"name":"a.params/B","channel":32,"offset":20,"default":[0,0,0,0]})", R"({"name":"a.params/B","channel":32,"default":[0,0,0]})",
             R"({"channel":32,"default":[0,0,0,0]})"})
        require(!read(item(bad), true, parameters).empty());
    require(read(item(glow + "," + glow), true, parameters).find("twice") != std::string::npos);

    // #375 the world ports, on a sprite too: three numbers, the last three of the row here; the fourth is not read.
    const auto offset = std::string{R"({"name":"libera.params/WorldOffset","channel":24,"offset":20,"default":[0,0,0,0]})"};
    const auto direction = std::string{R"({"name":"libera.params/WorldDirection","channel":28,"offset":17,"default":[0,0,0,0]})"};
    double rows[46]{};
    for (auto lane = 0; lane < 3; ++lane) rows[20 + lane] = rows[17 + lane] = lane + 1;
    rows[23 + 21] = -4;
    struct Host final { liberafx::CoordinateBasis basis; float offset[3], direction[3]; };
    for (const auto& host : {Host{liberafx::CoordinateBasis::unity(), {1, 2, 3}, {1, 2, 3}},
             Host{liberafx::CoordinateBasis::unreal(), {300, 100, 200}, {3, 1, 2}},
             Host{liberafx::CoordinateBasis::godot(), {1, 2, -3}, {1, 2, -3}}})
        for (const auto isSprite : {true, false})
        {
            require(read(item(offset + "," + direction + "," + glow), isSprite, parameters).empty());
            require(parameters.world() && parameters.firstChannel == 24 && parameters.blocks.size() == 3);
            parameters.write(rows, values, liberafx::EffectToHost{host.basis});
            for (auto lane = 0; lane < 3; ++lane) require(values[lane] == host.offset[lane] && values[4 + lane] == host.direction[lane]);
            require(values[3] == 0 && values[7] == 0 && values[8] == static_cast<float>(rows[19]));
            // The same numbers as every other conversion of the effect.
            double turned[3];
            require(liberafx::convertCoordinates(host.basis, liberafx::SpatialValueKind::Vector, true, rows + 20, 3, turned) == liberafx::Result::Ok);
            for (auto lane = 0; lane < 3; ++lane) require(std::abs(turned[lane] - values[lane]) < 1e-4);
            // The four numbers gpu-instance-parameters turns with, from the basis and from an engine's affine rows of it.
            const auto effect = liberafx::EffectToHost{host.basis};
            float code[4], same[4], affine[12]{};
            effect.code(true, code);
            for (auto lane = 0; lane < 3; ++lane)
            {
                const auto axis = static_cast<int>(std::abs(code[lane])) - 1;
                require(axis >= 0 && axis < 3 && static_cast<float>(rows[20 + axis]) * (code[lane] < 0 ? -1 : 1) * code[3] == host.offset[lane]);
                for (auto column = 0; column < 3; ++column) affine[lane * 4 + column] = effect.axes[lane][column] * effect.unitsPerMetre;
                affine[lane * 4 + 3] = 1000;
            }
            liberafx::EffectToHost::code(affine, 4, true, same);
            for (auto lane = 0; lane < 4; ++lane) require(code[lane] == same[lane]);
            liberafx::EffectToHost::code(affine, 4, false, same);
            require(same[3] == 1 && same[0] == code[0]);
            require(parameters.reach(rows, 23, 2) == 4); // metres: the second particle's
        }
    rows[20] = std::numeric_limits<double>::quiet_NaN();
    require(parameters.reach(rows, 23, 1) == 0);
    // A gap at a port's channel is no port, and channels 20-23 are nobody's.
    require(read(item(time + "," + glow), false, parameters).empty() && parameters.blocks.size() == 5 && !parameters.world());
    require(!read(item(R"({"name":"libera.params/WorldOffset","channel":24,"offset":21,"default":[0,0,0,0]})"), true, parameters).empty());
    require(!read(item(R"({"name":"a.params/B","channel":20,"default":[0,0,0,0]})"), true, parameters).empty());
}

// #300: a wired engine parameter is named with its material; constant ones, placement inputs and kinds that are one draw
// per effect anyway give no reason.
void unmerged()
{
    auto draw = Draw{};
    draw.kind = Kind::Model;
    draw.model = Model{};
    draw.model->materials = {{0, "/M0"}, {1, "/M1"}};
    auto glow = Input{};
    glow.parameter = MaterialParameter{"Glow", false, 1, 0, -1};
    auto placement = Input{};
    placement.source = Id{};
    draw.model->inputs = {glow, placement};
    require(detail::unmergedReason(draw).empty());
    draw.model->inputs[0].source = Id{};
    const auto reason = detail::unmergedReason(draw);
    require(reason.rfind("/M1: ", 0) == 0 && reason.find("parameter Glow:") != std::string::npos);
    draw.kind = Kind::Metaball;
    require(detail::unmergedReason(draw).empty());
    auto sprite = Draw{};
    sprite.material = "builtin:engine-material";
    sprite.materials = {{0, "/Sprite"}};
    glow.source = Id{};
    glow.parameter->slot = 0;
    sprite.inputs = {glow, glow};
    sprite.inputs[1].parameter->name = "Rim";
    require(detail::unmergedReason(sprite).rfind("/Sprite: animated material parameter Glow, Rim", 0) == 0);
}

// ---- procedural resources ----

auto base64(const std::vector<std::uint8_t>& bytes) -> std::string
{
    static const char* const alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    auto out = std::string{};
    for (auto index = std::size_t{}; index < bytes.size(); index += 3)
    {
        const auto rest = bytes.size() - index;
        const auto value = static_cast<std::uint32_t>(bytes[index]) << 16 |
            (rest > 1 ? static_cast<std::uint32_t>(bytes[index + 1]) << 8 : 0u) | (rest > 2 ? bytes[index + 2] : 0u);
        out += alphabet[value >> 18 & 63];
        out += alphabet[value >> 12 & 63];
        out += rest > 1 ? alphabet[value >> 6 & 63] : '=';
        out += rest > 2 ? alphabet[value & 63] : '=';
    }
    return out;
}

// A pixel program without steps (a constant colour): kind 1 a Procedural Texture, 2 a Procedural Material.
auto pixelDefinition(std::uint32_t kind, std::uint32_t resolution = 16, std::uint32_t blend = 0, float cutoff = 0) -> std::string
{
    auto program = pixel_program_test::ProgramBuilder{};
    program.header.kind = kind;
    program.header.resolution = resolution;
    program.header.blend = blend;
    program.header.cutoff = cutoff;
    program.header.output = program.value(1, 0, 0, 1);
    return base64(program.packet());
}

// A pixel resource; with a source, that node gives the colour's lanes x and w.
auto pixelResource(const std::string& nodeId, std::uint32_t kind, const std::string& textures = "",
    const std::string& source = "", std::uint32_t resolution = 16, const std::string& target = R"("row":0,"lanes":[0,-1,-1,1])") -> std::string
{
    const auto input = source.empty() ? std::string{} : "{\"id\":\"stage_0\",\"width\":2,\"sourceNodeId\":\"" + source +
        "\",\"sourceComponent\":0,\"defaults\":[1,0]," + target + "}";
    return "{\"nodeId\":\"" + nodeId + "\",\"kind\":\"" + (kind == 1 ? "ProceduralTexture" : "ProceduralMaterial") +
        "\",\"definition\":\"" + pixelDefinition(kind, resolution) + "\",\"inputs\":[" + input + "],\"textures\":[" +
        textures + "]}";
}

// A model: a box with a Twist whose first block is connected (or with a fixed one), or the given definition.
auto modelResource(const std::string& nodeId, const std::string& input, const std::vector<std::uint8_t>& definition) -> std::string
{
    return "{\"nodeId\":\"" + nodeId + "\",\"kind\":\"ProceduralModel\",\"definition\":\"" + base64(definition) +
        "\",\"inputs\":[" + input + "],\"textures\":[]}";
}

auto modelInput(const std::string& where, const std::string& id = "stage_0", const std::string& source = "\"" + std::string(id1) + "\"")
    -> std::string
{
    return "{\"id\":\"" + id + "\"," + where + ",\"width\":1,\"sourceNodeId\":" + source +
        ",\"sourceComponent\":0,\"defaults\":[20]}";
}

// config("") with the ribbon naming a procedural texture and/or material and the given resources.
auto proceduralConfig(const std::string& resources, const std::string& ribbonFields = "") -> std::string
{
    auto json = config("");
    const auto field = std::string("\"assetPath\":\"builtin:engine-material\",");
    json.replace(json.find(field), field.size(), field + ribbonFields);
    json.pop_back();
    return json + ",\"proceduralResources\":[" + resources + "]}";
}

void proceduralModels()
{
    const auto node = std::string("22222222-2222-2222-2222-222222222222");
    auto twist = LiberaProceduralModelModifier{};
    twist.kind = LIBERA_MOD_TWIST; twist.axis = 1; twist.flags = LIBERA_MOD_ENABLED; twist.count = 1; twist.values[0] = 20;
    const auto box = model_packet::simpleShape(LIBERA_SHAPE_BOX);
    const auto fixed = model_packet::write(box, {twist});
    twist.flags |= LIBERA_MOD_ANIMATED;
    const auto live = model_packet::write(box, {twist});
    auto description = RenderDescription{};
    require(describe(proceduralConfig(modelResource(node, "", fixed)), description) == Result::Ok);
    require(description.procedural[0].kind == ProceduralKind::Model && !description.procedural[0].identity.empty() &&
        description.procedural[0].definition.steps.size() == 2 && description.proceduralBytes > 0 &&
        description.proceduralBytes == description.procedural[0].definition.counts.retainedBytes);
    // #391: a resource that nothing uses at the Feature Level is not described there.
    auto resource = modelResource(node, "", fixed);
    resource.insert(1, "\"offAt\":1,");
    const auto json = proceduralConfig(resource);
    for (auto level = 0u; level <= 3; ++level)
        require(test::describe(json, description, nullptr, false, level) == Result::Ok &&
            description.procedural.size() == (level == 1 ? 0u : 1u));
    resource.replace(resource.find(":1,"), 3, ":8,");
    require(describe(proceduralConfig(resource), description) == Result::InvalidBinary);
    const auto where = std::string("\"step\":1,\"block\":0");
    require(describe(proceduralConfig(modelResource(node, modelInput(where), live)), description) == Result::Ok);
    const auto& made = description.procedural[0];
    require(made.identity.empty() && made.definition.targets.size() == 1 && made.definition.targets[0].step == 1 &&
        made.definition.targets[0].block == 0 && made.definition.inputs[0].connected);
    rejects(proceduralConfig(modelResource(node, modelInput(where), fixed)));                        // not marked as animated
    rejects(proceduralConfig(modelResource(node, modelInput("\"step\":0,\"block\":0"), live)));      // the shape
    rejects(proceduralConfig(modelResource(node, modelInput("\"step\":2,\"block\":0"), live)));      // no such step
    rejects(proceduralConfig(modelResource(node, modelInput("\"step\":1,\"block\":4"), live)));      // no such block
    rejects(proceduralConfig(modelResource(node, modelInput("\"block\":0"), live)));
    rejects(proceduralConfig(modelResource(node, modelInput(where, "stage_0", "null"), live)));      // not connected
    rejects(proceduralConfig(modelResource(node, modelInput(where) + "," + modelInput(where, "stage_1"), live)));
    auto cut = live;
    cut.pop_back();
    rejects(proceduralConfig(modelResource(node, "", cut)));
    // Copies to the points of Point Sets: the list names each set once, by slot, and the size is open until they have points.
    const auto copies = [&](const std::string& extra, std::uint32_t sets = 2, std::uint32_t count = 0)
    {
        auto json = modelResource(node, "", model_packet::writeCopies(box, sets, count));
        json.pop_back();
        return proceduralConfig(json + extra + "}");
    };
    const auto ring = std::string("{\"index\":3,\"name\":\"Ring\"}"), line = std::string("{\"index\":0,\"name\":\"Line\"}");
    const auto named = std::string(",\"name\":\"Crowd\",\"pointSets\":[");
    require(describe(copies(named + ring + "," + line + "]"), description) == Result::Ok);
    const auto& crowd = description.procedural[0];
    require(crowd.identity.empty() && crowd.definition.name == "Crowd" && crowd.definition.pointSets.size() == 2 &&
        crowd.definition.pointSets[0].index == 3 && crowd.definition.pointSets[1].name == "Line" &&
        crowd.definition.maximumBytes == kLbMaxProceduralBytes);
    rejects(copies(""));                                            // a step without its set
    rejects(copies(named + ring + "]"));
    rejects(copies(named + ring + "," + line + "," + ring + "]"));  // a set without a step
    rejects(copies(named + ring + "]", 1, 5));                      // the count is not the package's to say
    rejects(copies(named + "{\"index\":-1,\"name\":\"Ring\"}]", 1));
    rejects(copies(named + "{\"index\":1}]", 1));
    // An effect exported before #192 says what to do instead of showing nothing.
    auto error = DescribeError{};
    require(describe(proceduralConfig(modelResource(node, "", model_packet::old())), description, &error) == Result::UnsupportedBinary);
    require(error.message.find("older converter: export the effect again") != std::string::npos);
    std::puts("procedural models: ok");
}

void proceduralResources()
{
    const auto texture = std::string("22222222-2222-2222-2222-222222222222");
    const auto material = std::string("33333333-3333-3333-3333-333333333333");
    const auto slot0 = "{\"slot\":0,\"producerNodeId\":\"" + texture + "\"}";
    const auto both = pixelResource(texture, 1) + "," + pixelResource(material, 2, slot0);
    auto description = RenderDescription{};
    require(describe(proceduralConfig(both, "\"proceduralMaterial\":\"" + material + "\","), description) == Result::Ok);
    require(description.procedural.size() == 2 && description.procedural[0].kind == ProceduralKind::Texture &&
        description.procedural[1].kind == ProceduralKind::Material);
    const auto& made = description.procedural[1];
    require(made.textures.size() == 1 && made.textures[0].front() == 0x22 && made.definition.textureMask == 1);
    require(made.definition.inputs.empty() && made.definition.rows.size() == 4);
    // #356: a material reads as many textures as an engine binds; the text for one more names the material and the limit.
    const auto many = [&](std::uint32_t count)
    {
        auto resources = std::string{}, slots = std::string{};
        for (auto slot = 0u; slot < count; ++slot)
        {
            const auto id = "22222222-2222-2222-2222-2222222222" + std::to_string(10 + slot);
            resources += pixelResource(id, 1) + ",";
            slots += (slot ? "," : "") + ("{\"slot\":" + std::to_string(slot) + ",\"producerNodeId\":\"" + id + "\"}");
        }
        return proceduralConfig(resources + pixelResource(material, 2, slots), "\"proceduralMaterial\":\"" + material + "\",");
    };
    for (const auto count : {5u, static_cast<std::uint32_t>(LIBERA_PIXEL_MAX_TEXTURES)})
    {
        auto read = RenderDescription{};
        require(describe(many(count), read) == Result::Ok && read.procedural.back().textures.size() == count &&
            read.procedural.back().definition.textureMask == (1u << count) - 1);
        require(read.procedural.back().textures.back().back() == 0x10 + (count - 1) / 10 * 0x10 + (count - 1) % 10); // each slot has its own
    }
    auto refusal = DescribeError{};
    auto unread = RenderDescription{};
    require(describe(many(LIBERA_PIXEL_MAX_TEXTURES + 1), unread, &refusal) != Result::Ok);
    require(refusal.message.find("reads 13 textures, and a material can read 12") != std::string::npos);
    // Constant resources have an identity; a material's identity carries its texture's.
    require(!description.procedural[0].identity.empty() &&
        made.identity.size() > description.procedural[0].identity.size() + 4);
    require(description.procedural[0].retainedBytes == 16 * 16 * 8 + 16 + 16384 &&
        made.retainedBytes == 16 + 16384 && description.proceduralBytes == 2 * (16 + 16384)); // a material has no texture (#341)
    require(findProcedural(description, made.nodeId) == &made && description.draws[0].proceduralMaterial == made.nodeId);
    // #341: a list ribbon joins no particles, so its material reads no particle values.
    require(!description.draws[0].ribbon->particleValues && description.draws[0].ribbon->valueFloats() == 0);
    {
        // #488: a slot can show a fluid. It is no resource of the configuration, and the material has no identity to share.
        const auto fluid = [&](const std::string& slot, const std::string& output) {
            return "{\"slot\":" + slot + ",\"producerNodeId\":\"44444444-4444-4444-4444-444444444444\",\"outputId\":\"" + output + "\"}";
        };
        const auto shows = [&](const std::string& slots) {
            return proceduralConfig(pixelResource(texture, 1) + "," + pixelResource(material, 2, slots), "\"proceduralMaterial\":\"" + material + "\",");
        };
        auto read = RenderDescription{};
        require(describe(shows(slot0), read) == Result::Ok && !readsFluid(read.procedural[1]) &&
            read.procedural[1].textureOutputs == std::vector<TextureOutput>{TextureOutput::ProceduralTexture});
        require(describe(shows(slot0 + "," + fluid("1", "FieldOutput")), read) == Result::Ok);
        const auto& wind = read.procedural[1];
        require(wind.textures.size() == 2 && wind.textures[1].front() == 0x44 && wind.definition.textureMask == 3 && wind.identity.empty());
        require(wind.textureOutputs[0] == TextureOutput::ProceduralTexture && wind.textureOutputs[1] == TextureOutput::FluidField);
        require(readsFluid(wind) && !readsFluid(wind, true));
        require(describe(shows(fluid("0", "DyeOutput")), read) == Result::Ok && readsFluid(read.procedural[1], true));
        auto why = DescribeError{};
        require(describe(shows(fluid("0", "ColorOutput")), read, &why) != Result::Ok && why.message.find("output") != std::string::npos);
    }
    {
        // #647: a slot can show a texture of the project. The package has its path and no pixels; the material's identity carries it.
        const auto picture = [&](const std::string& path) {
            return proceduralConfig("{\"nodeId\":\"" + texture + "\",\"kind\":\"EngineTexture\",\"name\":\"Spark\"" + path + "}," + pixelResource(material, 2, slot0),
                "\"proceduralMaterial\":\"" + material + "\",");
        };
        auto read = RenderDescription{}, other = RenderDescription{};
        require(describe(picture(R"(,"path":"/Game/Spark.Spark")"), read) == Result::Ok && read.procedural[0].kind == ProceduralKind::EngineTexture);
        require(read.procedural[0].path == "/Game/Spark.Spark" && assetName(read.procedural[0]) == "Spark");
        require(describe(picture(R"(,"path":"/Game/Smoke.Smoke")"), other) == Result::Ok && read.procedural[1].identity != other.procedural[1].identity);
        auto why = DescribeError{};
        require(describe(picture(""), other, &why) != Result::Ok && why.message.find("'Spark' needs the path of a texture") != std::string::npos);
    }
    // A connected input makes the resource (and the material that reads it) non-constant.
    require(describe(proceduralConfig(pixelResource(texture, 1, "", id1) + "," + pixelResource(material, 2, slot0)),
        description) == Result::Ok);
    require(description.procedural[0].identity.empty() && description.procedural[1].identity.empty() &&
        description.procedural[0].definition.inputs[0].connected);
    const auto& target = description.procedural[0].definition.pixelTargets[0];
    require(target.row == 0 && target.lanes[0] == 0 && target.lanes[1] == -1 && target.lanes[2] == -1 && target.lanes[3] == 1);
    // #357: the name of the asset that an import makes. The name of a node is no part of what the texture shows.
    const auto plain = std::string("\"kind\":\"ProceduralTexture\",");
    const auto named = [&](const std::string& name) {
        auto resource = pixelResource(texture, 1);
        require(resource.find(plain) != std::string::npos);
        resource.insert(resource.find(plain) + plain.size(), "\"name\":" + name + ",");
        return proceduralConfig(resource);
    };
    const auto assetNamed = [&](const std::string& name) {
        require(describe(named("\"" + name + "\""), description) == Result::Ok);
        return assetName(description.procedural[0]);
    };
    require(describe(proceduralConfig(pixelResource(texture, 1)), description) == Result::Ok &&
        assetName(description.procedural[0]) == "Texture");
    const auto identity = description.procedural[0].identity;
    require(assetNamed("Slash") == "Slash" && description.procedural[0].identity == identity);
    require(assetNamed("") == "Texture" && assetNamed("  ") == "Texture");
    require(assetNamed(" My flame/1:a.b? ") == "My_flame_1_a_b_" && assetNamed("a\\\\b") == "a_b" && assetNamed("a\\nb") == "a_b");
    require(assetNamed("\xE7\x82\x8E") == "\xE7\x82\x8E"); // a name in another script stays
    auto longName = std::string{};
    for (auto n = 0; n < 50; ++n) longName += "\xE7\x82\x8E"; // three bytes each: 32 fit into 96
    require(assetNamed(longName) == longName.substr(0, 96) && assetNamed("a" + longName) == ("a" + longName).substr(0, 94));
    rejects(named("5"));

    // No proceduralResources: none.
    require(describe(config(""), description) == Result::Ok && description.procedural.empty() &&
        description.proceduralBytes == 0);

    // #343: a blend of 0 to 3, and a cutoff of 0 to 1 that only a masked material has.
    const auto blended = [&](std::uint32_t blend, float cutoff) {
        auto resource = pixelResource(material, 2);
        const auto plain = pixelDefinition(2);
        resource.replace(resource.find(plain), plain.size(), pixelDefinition(2, 16, blend, cutoff));
        return proceduralConfig(resource);
    };
    for (auto blend = 0u; blend < 4; ++blend)
    {
        const auto cutoff = blend == 3 ? 0.25f : 0.0f;
        require(describe(blended(blend, cutoff), description) == Result::Ok);
        const auto& definition = description.procedural[0].definition;
        require(static_cast<std::uint32_t>(definition.blend) == blend && definition.cutoff == cutoff &&
            procedural_adapter::writesDepth(definition.blend) == (blend >= 2) &&
            procedural_adapter::surfaceValue(definition) == (blend == 3 ? 0.25f : blend == 2 ? -1.0f : -2.0f));
    }
    rejects(blended(4, 0));
    rejects(blended(2, 0.5f));
    rejects(blended(3, -0.25f));
    rejects(blended(3, 1.5f));
    rejects(blended(3, std::numeric_limits<float>::quiet_NaN()));

    auto error = DescribeError{};
    rejects(proceduralConfig(pixelResource(texture, 1) + "," + pixelResource(texture, 1))); // the same node twice
    // A material that needs more registers than the shaders have says so.
    auto tooLarge = pixel_program_test::ProgramBuilder{};
    tooLarge.header.kind = 2;
    tooLarge.header.output = tooLarge.value(1, 0, 0, 1);
    tooLarge.header.registerCount = 12;
    auto material12 = pixelResource(material, 2);
    const auto small = pixelDefinition(2);
    material12.replace(material12.find(small), small.size(), base64(tooLarge.packet()));
    require(describe(proceduralConfig(material12), description, &error) != Result::Ok && error.message.find("needs 12 values") != std::string::npos);
    // A wire writes a constant row that is there, and only components it has.
    for (const auto* target : {R"("lanes":[0,-1,-1,1])", R"("row":1,"lanes":[0,-1,-1,1])", R"("row":-1,"lanes":[0,-1,-1,1])",
             R"("row":0,"lanes":[0,-1,-1])", R"("row":0,"lanes":[2,-1,-1,-1])", R"("row":0,"lanes":[-2,0,0,0])",
             R"("row":0,"lanes":[0.5,0,0,0])"})
        rejects(proceduralConfig(pixelResource(texture, 1, "", id1, 16, target)));
    rejects(proceduralConfig(pixelResource(texture, 1, slot0)));                 // textures only on materials
    rejects(proceduralConfig(pixelResource(material, 2, slot0)));                // the producer is missing
    rejects(proceduralConfig(pixelResource(texture, 2) + "," + pixelResource(material, 2, slot0))); // not a texture
    rejects(proceduralConfig(pixelResource("{" + texture + "}", 1)));            // ids in the compiler's form only
    rejects(proceduralConfig(pixelResource("00000000-0000-0000-0000-000000000000", 1)));
    rejects(proceduralConfig(pixelResource(texture, 1, "", "{" + std::string(id1) + "}")));
    auto wrongKind = pixelResource(texture, 1);
    wrongKind.replace(wrongKind.find("ProceduralTexture"), 17, "ProceduralMaterial");
    rejects(proceduralConfig(wrongKind));
    for (const auto* id : {"", "0123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789"})
    {
        auto named = pixelResource(texture, 1, "", id1);
        named.replace(named.find("stage_0"), 7, id);
        rejects(proceduralConfig(named));
    }
    // Draw references name a resource of this configuration and of their kind.
    rejects(proceduralConfig(both, "\"proceduralTexture\":\"" + material + "\","));
    rejects(proceduralConfig(both, "\"proceduralMaterial\":\"" + texture + "\","));
    rejects(proceduralConfig(both, "\"proceduralMaterial\":\"44444444-4444-4444-4444-444444444444\","));
    require(describe(proceduralConfig(both, "\"proceduralTexture\":\"" + texture + "\","), description) == Result::Ok);
    // A Procedural Model draws through a Model renderer; a proceduralModel scene node is malformed.
    auto node = config("");
    node.insert(1, "\"nodes\":[{\"kind\":\"proceduralModel\",\"nodeId\":\"" + material + "\",\"text\":\"\",\"assetPath\":\"\",\"size\":1}],");
    rejects(node);
    // The pixels of a texture are the author's choice and not in the budget: 8,192 is the most, 512 MiB each.
    auto large = std::string{};
    for (auto index = 0; index < 8; ++index)
        large += std::string(index ? "," : "") + pixelResource("2222222" + std::to_string(index) + "-2222-2222-2222-222222222222", 1, "", "", 8192);
    require(describe(proceduralConfig(large), description, &error) == Result::Ok);
    require(description.procedural[7].retainedBytes == 512ull * 1024 * 1024 + 16 + 16384 && description.proceduralBytes == 8 * (16 + 16384));
    rejects(proceduralConfig(pixelResource(texture, 1, "", "", 16384)));
    require(procedural_adapter::textureSizeProblem(8192, 8192).empty());
    const auto problem = procedural_adapter::textureSizeProblem(8192, 4096);
    require(problem.find("8192 x 8192") != std::string::npos && problem.find("4096 x 4096") != std::string::npos);
    // The graphics memory: exactly enough is fine, one byte less is not, and an engine that reports nothing refuses nothing.
    constexpr auto needed = 512ull * 1024 * 1024;
    require(procedural_adapter::textureMemoryProblem(8192, needed).empty() && procedural_adapter::textureMemoryProblem(8192, 0).empty());
    const auto memory = procedural_adapter::textureMemoryProblem(8192, needed - 1);
    require(memory.find("needs 512 MiB") != std::string::npos && memory.find("only 511 MiB") != std::string::npos);
    std::puts("procedural: ok");
}

// #171 a decal's own rules, checked before its Render Graph: the framebuffer only, an Engine Material only, maxAngle.
void decalRules()
{
    auto decal = [](const std::string& extra) {
        return std::string("{\"type\":\"render_config\",\"cpuParticles\":[{\"kind\":\"decal\",") +
            "\"nodeId\":\"" + id1 + "\",\"renderGraph\":\"\"" + extra + "}]}";
    };
    auto failsWith = [](const std::string& json, const char* text) {
        auto description = RenderDescription{};
        auto error = DescribeError{};
        require(describe(json, description, &error) != Result::Ok);
        if (error.message.find(text) == std::string::npos)
        {
            std::fprintf(stderr, "expected '%s', got '%s'\n", text, error.message.c_str());
            std::abort();
        }
    };
    failsWith(decal(",\"target\":{\"kind\":\"renderTexture\",\"slot\":\"Distortion\"}"), "framebuffer only");
    failsWith(decal(",\"proceduralMaterial\":\"22222222-2222-2222-2222-222222222222\""), "Engine Material");
    failsWith(decal(",\"maxAngle\":0"), "maxAngle");
    failsWith(decal(",\"maxAngle\":181"), "maxAngle");
    failsWith(decal(",\"maxAngle\":90"), "Render Graph"); // valid settings reach the Render Graph check
    failsWith(decal(""), "Render Graph");
    std::puts("decal rules: ok");
}

// #302 what a project's renderer may not have, checked before its Render Graph (the rest: RendererFrameTests.cpp).
void projectRules()
{
    const auto project = [](const std::string& extra) {
        return std::string("{\"type\":\"render_config\",\"cpuParticles\":[{\"kind\":\"project\",") +
            "\"nodeId\":\"" + id1 + "\",\"renderer\":\"studio.renderers.fx/Shockwave\",\"typeId\":\"" + id1 + "\",\"renderGraph\":\"\"" + extra + "}]}";
    };
    const auto failsWith = [](const std::string& json, const char* text) {
        auto description = RenderDescription{};
        auto error = DescribeError{};
        require(describe(json, description, &error) != Result::Ok);
        if (error.message.find(text) == std::string::npos)
        {
            std::fprintf(stderr, "expected '%s', got '%s'\n", text, error.message.c_str());
            std::abort();
        }
    };
    failsWith(project(",\"target\":{\"kind\":\"renderTexture\",\"slot\":\"Distortion\"}"), "framebuffer only");
    failsWith(project(",\"proceduralMaterial\":\"22222222-2222-2222-2222-222222222222\""), "Engine Material");
    auto values = std::string{};
    for (auto index = 0; index < 65; ++index) values += (index ? "," : "") + std::string(R"({"id":"a)") + std::to_string(index) + R"(","type":"int","value":[1]})";
    failsWith(project(",\"values\":[" + values + "]"), "has too many rows");
    failsWith(project(""), "Render Graph"); // valid settings reach the Render Graph check
    require(validRendererName("studio.renderers.fx/Shockwave") && !validRendererName("") && !validRendererName(".renderers.fx/A") &&
        !validRendererName("studio.renderers.fx") && !validRendererName("studio/renderers/A"));
    std::puts("project renderer rules: ok");
}

// #265 which draws may be one with those of other effects (docs/design/draw-batching.md §5a).
void batchRules()
{
    const auto card = [](Kind kind = Kind::Sprite) {
        auto program = std::make_shared<gpu_payload::RenderProgram>();
        for (auto& slot : program->slots) slot = -1;
        program->slots[0] = 0;
        auto draw = Draw{};
        draw.kind = kind;
        draw.gpuRenderGraph.emplace();
        draw.gpuRenderGraph->program = std::move(program);
        return draw;
    };
    const auto with = [&](auto&& change, bool gpuParticles = false) {
        auto description = RenderDescription{};
        description.draws.push_back(card());
        change(description);
        return mayShareBatch(description, 0, gpuParticles);
    };
    const auto beside = [&](Draw other) {
        return with([&](RenderDescription& it) { it.draws.push_back(std::move(other)); });
    };
    require(with([](RenderDescription&) {}));
    require(with([&](RenderDescription& it) { it.draws[0] = card(Kind::Model); }));
    require(!mayShareBatch(RenderDescription{}, 0, false)); // no such draw
    // The draw itself.
    for (const auto kind : {Kind::Ribbon, Kind::Metaball, Kind::Decal, Kind::Light, Kind::RadialBlur})
        require(!with([&](RenderDescription& it) { it.draws[0] = card(kind); }));
    require(!with([](RenderDescription& it) { it.draws[0].target.kind = TargetKind::RenderTexture; }));
    require(!with([](RenderDescription& it) { it.draws[0].target.levels = 0; }));
    require(with([](RenderDescription& it) { it.draws[0].target.order = 1; })); // alone in its scope, not the first of the effect (#647)
    require(!with([](RenderDescription& it) { it.draws[0].gpuRenderGraph.reset(); }));
    require(!with([](RenderDescription& it) {
        auto noPosition = std::make_shared<gpu_payload::RenderProgram>(*it.draws[0].gpuRenderGraph->program);
        noPosition->slots[0] = -1;
        it.draws[0].gpuRenderGraph->program = std::move(noPosition);
    }));
    // What is beside it in the scope.
    require(!with([](RenderDescription&) {}, true)); // GPU particles
    require(!beside(card(Kind::Ribbon)));
    for (const auto kind : {Kind::Sprite, Kind::Model, Kind::Metaball, Kind::Decal}) require(!beside(card(kind)));
    for (const auto kind : {Kind::Light, Kind::RadialBlur}) require(beside(card(kind))); // are in no stack
    auto other = card();
    other.target.group += 1;
    require(beside(other)); // another Sort Group
    other = card();
    other.target.kind = TargetKind::RenderTexture;
    require(beside(other)); // another picture
    std::puts("batch rules: ok");
}

// #150 what a Light Renderer may have, checked before its Render Graph (its lights: LightsTests.cpp).
void lightRules()
{
    const auto light = [](const std::string& extra) {
        return std::string("{\"type\":\"render_config\",\"cpuParticles\":[{\"kind\":\"light\",") +
            "\"nodeId\":\"" + id1 + "\",\"renderGraph\":\"\"" + extra + "}]}";
    };
    const auto failsWith = [](const std::string& json, const char* text) {
        auto description = RenderDescription{};
        auto error = DescribeError{};
        require(describe(json, description, &error) != Result::Ok);
        if (error.message.find(text) == std::string::npos)
        {
            std::fprintf(stderr, "expected '%s', got '%s'\n", text, error.message.c_str());
            std::abort();
        }
    };
    const std::string type = ",\"lightType\":\"fake\"", maximum = ",\"maxLights\":8";
    failsWith(light(maximum + ",\"lightType\":\"spot\""), "lightType");
    failsWith(light(type), "maxLights");
    failsWith(light(type + ",\"maxLights\":0"), "maxLights");
    failsWith(light(type + ",\"maxLights\":4097"), "maxLights");
    failsWith(light(type + maximum + ",\"target\":{\"kind\":\"renderTexture\",\"slot\":\"Distortion\"}"), "framebuffer only");
    failsWith(light(type + maximum), "Render Graph"); // valid settings reach the Render Graph check
    failsWith(light(",\"lightType\":\"engine\",\"maxLights\":4096"), "Render Graph");
    std::puts("light rules: ok");
}

// #556 what a Radial Blur Renderer may have, checked before its Render Graph (its places: RadialBlurCardTests.cpp).
void radialBlurRules()
{
    const auto failsWith = [](const std::string& extra, const char* text) {
        auto description = RenderDescription{};
        auto error = DescribeError{};
        require(describe(std::string("{\"type\":\"render_config\",\"cpuParticles\":[{\"kind\":\"radialBlur\",") +
            "\"nodeId\":\"" + id1 + "\",\"renderGraph\":\"\"" + extra + "}]}", description, &error) != Result::Ok);
        if (error.message.find(text) == std::string::npos)
        {
            std::fprintf(stderr, "expected '%s', got '%s'\n", text, error.message.c_str());
            std::abort();
        }
    };
    const std::string depth = ",\"depthTest\":true";
    failsWith(depth + ",\"materials\":[{\"slot\":0,\"path\":\"/Game/M_Glow\"}]", "no material");
    failsWith(depth + ",\"target\":{\"kind\":\"renderTexture\",\"slot\":\"Distortion\"}", "framebuffer only");
    failsWith(depth, "Render Graph");
    std::puts("radial blur rules: ok");
}

// #219 a sprite's softParticles: the built-in default material only, metres in range; checked before its Render Graph.
void softParticleRules()
{
    auto sprite = [](const char* material, const std::string& soft) {
        return std::string("{\"type\":\"render_config\",\"cpuParticles\":[{") +
            "\"nodeId\":\"" + id1 + "\",\"material\":\"" + material + "\",\"renderGraph\":\"\"" +
            (soft.empty() ? "" : ",\"softParticles\":" + soft) + "}]}";
    };
    auto failsWith = [](const std::string& json, const char* text) {
        auto description = RenderDescription{};
        auto error = DescribeError{};
        require(describe(json, description, &error) != Result::Ok);
        if (error.message.find(text) == std::string::npos)
        {
            std::fprintf(stderr, "expected '%s', got '%s'\n", text, error.message.c_str());
            std::abort();
        }
    };
    const auto alpha = "builtin:default-sprite-alpha";
    failsWith(sprite(alpha, R"({"distance":0.5,"cameraFadeStart":1,"cameraFadeLength":2})"), "Render Graph");
    failsWith(sprite("builtin:default-sprite-additive", R"({"distance":0,"cameraFadeStart":0,"cameraFadeLength":3})"), "export the effect again"); // #342
    failsWith(sprite(alpha, R"({"distance":-1,"cameraFadeStart":0,"cameraFadeLength":0})"), "softParticles");
    failsWith(sprite(alpha, R"({"distance":101,"cameraFadeStart":0,"cameraFadeLength":0})"), "softParticles");
    failsWith(sprite(alpha, R"({"distance":1,"cameraFadeStart":10001,"cameraFadeLength":0})"), "softParticles");
    failsWith(sprite(alpha, R"({"distance":1,"cameraFadeLength":1})"), "softParticles"); // every field required
    failsWith(sprite(alpha, "1"), "softParticles");
    failsWith(sprite("builtin:procedural-material", R"({"distance":1,"cameraFadeStart":0,"cameraFadeLength":0})"),
        "built-in default material");
    failsWith(sprite("builtin:engine-material", R"({"distance":1,"cameraFadeStart":0,"cameraFadeLength":0})"),
        "built-in default material");
    auto soft = SoftParticles{};
    require(!soft.enabled() && soft.valid());
    soft.fadeLength = 1;
    require(soft.enabled());
    std::puts("soft particle rules: ok");
}

auto readFile(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

// Every render configuration of every package under directory must describe (debug draws included).
void corpus(const std::filesystem::path& directory)
{
    auto packages = 0, configs = 0, draws = 0, procedural = 0;
    auto kinds = std::array<int, 10>{};
    for (const auto& entry : std::filesystem::recursive_directory_iterator(directory))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".lfxp") continue;
        const auto bytes = readFile(entry.path());
        auto package = SpawnablePackage{};
        if (loadSpawnablePackage(bytes.data(), bytes.size(), package) != Result::Ok) continue; // not a current package
        ++packages;
        auto check = [&](const std::vector<std::uint8_t>& block, const char* scope) {
            if (block.empty()) return;
            ++configs;
            auto description = RenderDescription{};
            auto error = DescribeError{};
            if (describeRender(block.data(), block.size(), description, true, &error) != Result::Ok)
            {
                std::fprintf(stderr, "%s (%s): %s\n", entry.path().string().c_str(), scope, error.message.c_str());
                std::abort();
            }
            draws += static_cast<int>(description.draws.size());
            procedural += static_cast<int>(description.procedural.size());
            for (const auto& draw : description.draws) ++kinds[static_cast<std::size_t>(draw.kind)];
        };
        check(package.rootRenderConfiguration, "root");
        for (const auto& item : package.templates) check(item.renderConfiguration, "template");
    }
    std::printf("%d packages, %d render configurations, %d draws "
        "(sprite %d, model %d, metaball %d, ribbon %d, debug %d, decal %d, project %d, light %d, radial blur %d), %d procedural resources\n", packages, configs,
        draws, kinds[0], kinds[1], kinds[2], kinds[3], kinds[4] + kinds[5], kinds[6], kinds[7], kinds[8], kinds[9], procedural);
    require(packages > 0 && draws > 0);
}
} // namespace

// #285 "viewDependent": absent = 0, the bits that fit the draw pass through, anything else is rejected.
void viewDependenceRules()
{
    auto description = RenderDescription{};
    require(describe(config(""), description) == Result::Ok && description.draws[0].viewDependent == 0);
    const auto with = [](const std::string& bits) { return config(R"({"kind":"framebuffer"},"viewDependent":)" + bits); };
    require(describe(with("11"), description) == Result::Ok && description.draws[0].viewDependent ==
        (kLbViewDependentViewRows | kLbViewDependentProjection | kLbViewDependentRibbonFacing));
    // A package from before the renumbering (4 = LOD Fade, 8 = Sort, 16 = RibbonFacing) is refused with a message, never
    // misread: Sort needs a View Depth / Distance sort, RibbonFacing a ribbon.
    const auto oldPackage = [](const std::string& json) {
        auto out = RenderDescription{};
        auto error = DescribeError{};
        return describe(json, out, &error) != Result::Ok && error.message.find("compile it again") != std::string::npos;
    };
    const auto sprite = [](const std::string& sortMode, const std::string& bits) {
        return std::string(R"({"type":"render_config","renderView":"Minimap","cpuParticles":[{"nodeId":")") +
            id1 + R"(","sortMode":")" + sortMode + R"(","viewDependent":)" + bits + "}]}";
    };
    for (const auto* bits : {"4", "12", "15"}) require(oldPackage(with(bits)));
    for (const auto* bits : {"8", "9", "12"}) require(oldPackage(sprite("viewDepth", bits)));
    for (const auto* sortMode : {"none", "oldestFirst"}) require(oldPackage(sprite(sortMode, "4")));
    for (const auto* sortMode : {"viewDepth", "distance"}) require(!oldPackage(sprite(sortMode, "7")));
    rejects(with("16"));
    rejects(with("-1"));
    rejects(with("1.5"));
    rejects(with("\"8\""));
}

// #351: a Vertex Animation takes the place of a Procedural Model, and its draw says where the place in the animation is.
void vertexAnimations()
{
    const auto node = std::string("22222222-2222-2222-2222-222222222222"), key = std::string("00112233-4455-6677-8899-aabbccddeeff");
    const auto frames = [&](const std::string& reference, const std::string& name = "\"Crate\"") {
        return "{\"nodeId\":\"" + node + "\",\"kind\":\"VertexAnimation\",\"name\":" + name + ",\"animationFrames\":" + reference + "}";
    };
    const auto named = "\"" + key + "\"";
    auto description = RenderDescription{};
    require(describe(proceduralConfig(frames(named)), description) == Result::Ok);
    const auto& made = description.procedural[0];
    require(made.kind == ProceduralKind::VertexAnimation && made.definition.name == "Crate" && made.animation[0] == 0 && made.animation[1] == 0x11 &&
        made.animation[15] == 0xff);
    rejects(proceduralConfig(frames("\"0011\"")));
    rejects(proceduralConfig(frames("null")));
    rejects(proceduralConfig(frames(named, "7")));
    // It is no texture and no material.
    for (const auto* field : {"proceduralTexture", "proceduralMaterial"})
        rejects(proceduralConfig(frames(named), std::string("\"") + field + "\":\"" + node + "\","));

    // The place: one lane of the row, in the third number of a block of its own.
    const auto read = [](const std::string& text, bool isSprite, MaterialParameters& out) { return readParameters(text, isSprite, out).empty(); };
    auto parameters = MaterialParameters{};
    require(read(R"({"animationOffset":9})", true, parameters) && parameters.empty()); // a sprite has none
    require(read(R"({"animationOffset":9})", false, parameters) && parameters.firstChannel == kLbVertexAnimationChannel && parameters.blocks.size() == 1 &&
        parameters.names[0].empty() && parameters.port(kLbVertexAnimationChannel) == 0 && parameters.animation() == 0);
    // A parameter with a name on that channel is the project's own.
    require(read(R"({"materialParameters":[{"name":"mine/Glow","channel":20,"offset":3,"default":[0,0,0,0]}]})", false, parameters) &&
        parameters.port(kLbVertexAnimationChannel) == 0 && parameters.animation() == -1);
    for (const auto* bad : {R"({"animationOffset":23})", R"({"animationOffset":-2})", R"({"animationOffset":"9"})"})
        require(!read(bad, false, parameters));
    require(read(R"({"animationOffset":22,"materialParameters":[{"name":"libera.params/ParticleTime","channel":16,"offset":15,"default":[0,0,0,0]}]})", false,
        parameters) && parameters.firstChannel == 16 && parameters.blocks.size() == 2);
    double row[23]{};
    for (auto index = 0; index < 23; ++index) row[index] = index;
    row[22] = 0.625;
    float values[8]{};
    parameters.write(row, values, liberafx::EffectToHost{liberafx::CoordinateBasis::godot()});
    const float expected[8]{15, 16, 17, 18, 0, 0, 0.625f, 0};
    require(std::memcmp(values, expected, sizeof(values)) == 0);
    row[22] = std::numeric_limits<double>::quiet_NaN();
    parameters.write(row, values, liberafx::EffectToHost{liberafx::CoordinateBasis::godot()});
    require(values[6] == 0);
    std::puts("vertex animations: ok");
}

int main(int argc, char** argv)
{
    rules();
    unmerged();
    materialParameterBlocks();
    materialPin();
    proceduralResources();
    proceduralModels();
    vertexAnimations();
    decalRules();
    projectRules();
    batchRules();
    lightRules();
    radialBlurRules();
    softParticleRules();
    viewDependenceRules();
    if (argc >= 2) corpus(argv[1]);
    return 0;
}
