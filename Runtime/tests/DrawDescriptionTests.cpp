// #139 draw descriptions (liberafx/LbDrawDescription.h): the unified rules on crafted render configurations, and
// (with a fixture directory) every render configuration of every compiled package there.
#include "liberafx/LbDrawDescription.h"
#include "liberafx/LbSpawnablePackage.h"
#include "../Core/LbDrawDescriptionDetail.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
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
    auto ribbon = std::string("{\"kind\":\"ribbon\",\"nodeId\":\"") + id1 + "\",\"assetPath\":\"/Game/Ribbon\"," +
        "\"materials\":[],\"textures\":[],\"billboard\":false,\"inputs\":[" + input("width", 1, "1") + "," +
        input("tint", 4, "1,1,1,1") + "," + input("position0", 3, "0,0,0") + "," + input("position1", 3, "1,0,0") + "]," +
        "\"ribbon\":{\"version\":1,\"sourceKind\":\"list\",\"sourceNodeId\":\"" + id1 + "\",\"capacity\":0,\"maxAge\":0," +
        "\"facing\":\"camera\",\"uvMode\":\"stretch\",\"up\":[0,1,0],\"repeatLength\":1,\"headLength\":0,\"tailLength\":0," +
        "\"headRatio\":0,\"tailRatio\":0,\"headU\":0,\"tailU\":0," +
        "\"points\":[{\"position\":[0,0,0],\"width\":1,\"color\":[1,1,1,1]},{\"position\":[1,0,0],\"width\":1,\"color\":[1,1,1,1]}]}";
    if (!target.empty()) ribbon += ",\"target\":" + target;
    if (!bounds.empty()) ribbon += ",\"bounds\":" + bounds;
    ribbon += "}";
    auto root = std::string("{\"type\":\"render_config\",\"renderView\":\"Minimap\",\"nodes\":[") + ribbon + "]";
    if (!groups.empty()) root += ",\"sortGroups\":" + groups;
    return root + "}";
}

auto describe(const std::string& json, RenderDescription& out, DescribeError* error = nullptr) -> Result
{
    return describeRender(reinterpret_cast<const std::uint8_t*>(json.data()), json.size(), out, false, error);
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
    require(ribbon.kind == Kind::Ribbon && ribbon.ribbon && ribbon.ribbon->points.size() == 2 && ribbon.material == "/Game/Ribbon");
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
    rejects(config("", R"({"mode":"fixed","padding":0})"));
    rejects(config("", R"({"mode":"fixed","extent":[1,1,20000000]})"));
    rejects(config("", R"({"mode":"fixed","extent":[1,-1,1]})"));
    rejects(config("", R"({"mode":"box","extent":[1,1,1]})"));

    rejects("{\"type\":\"something\"}");
    rejects("{\"type\":\"render_config\",\"cpuParticles\":[{\"kind\":\"hologram\",\"nodeId\":\"" + std::string(id1) + "\"}]}");
    rejects("not json");
    auto error = DescribeError{};
    require(describe("{\"type\":\"render_config\",\"cpuParticleVersion\":2}", description, &error) ==
        Result::UnsupportedBinary);
    // Debug draws appear only with includePreview.
    auto debugInput = [](const char* name, int width) {
        return std::string("{\"id\":\"") + name + "\",\"width\":" + std::to_string(width) + ",\"sourceComponent\":0,\"defaults\":[" +
            (width == 4 ? "0,0,0,0" : "1") + "]}";
    };
    const auto rows = debugInput("row0", 4) + "," + debugInput("row1", 4) + "," + debugInput("row2", 4) + "," +
        debugInput("row3", 4);
    auto debugConfig = [&](const std::string& fields, const std::string& inputs, int version = 1) {
        return std::string("{\"type\":\"render_config\",\"nodes\":[{\"kind\":\"debugText\",\"previewOnly\":true,") +
            "\"debugVersion\":" + std::to_string(version) + ",\"nodeId\":\"" + id1 + "\"," + fields + ",\"inputs\":[" + inputs + "]}]}";
    };
    auto describePreview = [](const std::string& json, RenderDescription& out) {
        return describeRender(reinterpret_cast<const std::uint8_t*>(json.data()), json.size(), out, true);
    };
    const auto debug = debugConfig("\"text\":\"hello\",\"size\":2", rows + "," + debugInput("visible", 1));
    require(describe(debug, description) == Result::Ok && description.draws.empty());
    require(describePreview(debug, description) == Result::Ok);
    require(description.draws.size() == 1 && description.draws[0].kind == Kind::DebugText &&
        description.draws[0].text == "hello" && description.draws[0].textSize == 2 && description.draws[0].inputs.size() == 5);
    // Debug rules: version 1, size (0, 1e4], text up to 1024 bytes, the five inputs once each.
    auto rejectsPreview = [&](const std::string& json, Result expected = Result::InvalidBinary) {
        if (describePreview(json, description) != expected)
        {
            std::fprintf(stderr, "accepted: %s\n", json.c_str());
            std::abort();
        }
    };
    rejectsPreview(debugConfig("\"text\":\"hello\",\"size\":2", rows + "," + debugInput("visible", 1), 2), Result::UnsupportedBinary);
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

auto readFile(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

// Every render configuration of every package under directory must describe (debug draws included).
void corpus(const std::filesystem::path& directory)
{
    auto packages = 0, configs = 0, draws = 0, synthetic = 0;
    auto kinds = std::array<int, 6>{};
    for (const auto& entry : std::filesystem::recursive_directory_iterator(directory))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".lfxp") continue;
        const auto bytes = readFile(entry.path());
        auto package = SpawnablePackage{};
        if (loadSpawnablePackage(bytes.data(), bytes.size(), package) != Result::Ok) continue; // not a current package
        ++packages;
        auto check = [&](const std::vector<std::uint8_t>& json, const char* scope) {
            if (json.empty()) return;
            // The binary-format fixtures carry placeholder payloads, not compiler output.
            if (json.front() != '{') { ++synthetic; return; }
            ++configs;
            auto description = RenderDescription{};
            auto error = DescribeError{};
            if (describeRender(json.data(), json.size(), description, true, &error) != Result::Ok)
            {
                std::fprintf(stderr, "%s (%s): %s\n", entry.path().string().c_str(), scope, error.message.c_str());
                std::abort();
            }
            draws += static_cast<int>(description.draws.size());
            for (const auto& draw : description.draws) ++kinds[static_cast<std::size_t>(draw.kind)];
        };
        check(package.rootRenderConfiguration, "root");
        for (const auto& item : package.templates) check(item.renderConfiguration, "template");
    }
    std::printf("%d packages, %d render configurations (%d placeholders skipped), %d draws "
        "(sprite %d, model %d, metaball %d, ribbon %d, debug %d)\n", packages, configs, synthetic, draws, kinds[0], kinds[1], kinds[2], kinds[3], kinds[4] + kinds[5]);
    require(packages > 0 && draws > 0);
}
} // namespace

int main(int argc, char** argv)
{
    rules();
    materialPin();
    if (argc >= 2) corpus(argv[1]);
    return 0;
}
