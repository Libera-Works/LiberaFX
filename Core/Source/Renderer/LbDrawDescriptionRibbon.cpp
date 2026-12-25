// #139: a Ribbon renderer entry (cpuParticles[] kind "ribbon") read into ribbon_adapter::Definition (liberafx/engine/Renderer/LbRibbonAdapter.h), the
// description the ribbon geometry and topology code already consumes. ribbon_adapter::validate has the last word on
// ranges, as before.
#include "LbDrawDescriptionDetail.h"

#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Renderer/LbRibbonUv.h"

#include <cmath>
#include <utility>

namespace liberafx::draw::detail {

namespace draw_description_ribbon_detail {

auto topology(Reader& reader, const json::Value& plane, const std::string& path, ribbon_adapter::Definition& out) -> bool
{
    const auto& value = plane["topology"];
    const auto where = path + ".topology";
    if (!value.isObject()) return reader.fail(where, "a particle, Field or Point Set source needs a topology");
    const auto rule = value["rule"].string();
    const auto ruleId = rule == "chain" ? LIBERA_RIBBON_TOPOLOGY_CHAIN
        : rule == "trail" ? LIBERA_RIBBON_TOPOLOGY_TRAIL
        : rule == "radial" ? LIBERA_RIBBON_TOPOLOGY_RADIAL
        : rule == "spatial" ? LIBERA_RIBBON_TOPOLOGY_SPATIAL
        : rule == "shortestPath" ? LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH
        : rule == "propagation" ? LIBERA_RIBBON_TOPOLOGY_PROPAGATION
        : rule == "sequential" ? LIBERA_RIBBON_TOPOLOGY_SEQUENTIAL
        : rule == "custom" ? LIBERA_RIBBON_TOPOLOGY_CUSTOM
        : rule == "pointOrder" ? LIBERA_RIBBON_TOPOLOGY_POINT_ORDER
        : rule == "surfaceEdges" ? LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES : -1;
    if (ruleId < 0) return reader.fail(where, "unknown rule");
    auto& desc = out.topology;
    desc = {};
    desc.rule = static_cast<std::uint32_t>(ruleId);
    desc.tailWidth = 1;
    desc.tailAlpha = 1;
    desc.subdivisions = 1;
    auto ok = true;
    const auto real = [&](const char* key, float& field, bool required) {
        auto number = 0.0;
        if (!value.has(key)) { ok = ok && !required; return; }
        if (!reader.finite(value[key], number) || std::fabs(number) > 3.0e38) { ok = false; return; }
        field = static_cast<float>(number);
    };
    const auto count = [&](const char* key, std::uint32_t& field, bool required) {
        auto number = std::int64_t{};
        if (!value.has(key)) { ok = ok && !required; return; }
        if (!reader.whole(value[key], 0, 0xFFFFFFFF, number)) { ok = false; return; }
        field = static_cast<std::uint32_t>(number);
    };
    count("trailPoints", desc.trailPoints, true);
    if (value.has("maxAge") && !reader.finite(value["maxAge"], desc.maxAge)) ok = false;
    real("maxSegment", desc.maxSegment, false);
    count("maxParticles", desc.maxParticles, true);
    real("tailWidth", desc.tailWidth, false);
    real("tailAlpha", desc.tailAlpha, false);
    real("minDistance", desc.minDistance, false);
    count("subdivisions", desc.subdivisions, false);
    count("curve", desc.curve, false); // #409 written only for a curve other than Catmull-Rom
    const auto& center = value["center"];
    if (!center.isNull())
    {
        auto lanes = std::array<double, 3>{};
        if (!center.isArray() || center.size() != 3) ok = false;
        for (auto lane = 0u; ok && lane < 3; ++lane) ok = reader.finite(center.at(lane), lanes[lane]);
        desc.centerX = static_cast<float>(lanes[0]);
        desc.centerY = static_cast<float>(lanes[1]);
        desc.centerZ = static_cast<float>(lanes[2]);
    }
    real("radius", desc.radius, false);
    count("maxNeighbors", desc.maxNeighbors, false);
    real("maxDistance", desc.maxDistance, false);
    count("metric", desc.metric, false);
    count("falloff", desc.falloff, false);
    count("aggregate", desc.aggregate, false);
    count("passes", desc.passes, false);
    real("blendWeight", desc.blendWeight, false);
    count("includeSelf", desc.includeSelf, false);
    real("filterLength", desc.filterLength, false);
    real("maxLength", desc.maxLength, false); // #149 Trail
    count("closed", desc.closed, false);      // #183 Point Order
    count("tear", out.tear, false); // #193: the strips end at the links these Constraints of the source broke
    out.surface = -1;
    if (desc.rule == LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES) // #479: the Point Set whose edges join the points
    {
        auto index = std::int64_t{};
        if (!reader.whole(value["surface"], 0, 255, index)) return reader.fail(where, "Surface Edges needs its Point Set");
        out.surface = static_cast<std::int32_t>(index);
    }
    if (!ok) return reader.fail(where, "bad topology settings");
    out.program.clear();
    const auto program = value["program"].string();
    if (!program.empty() && !reader.decodeBase64(program, out.program)) return reader.fail(where, "bad program");
    return true;
}

auto rowArray(Reader& reader, const json::Value& value, const std::string& where, std::array<ribbon_adapter::Id, 4>& out,
    bool& present) -> bool
{
    present = false;
    if (value.isNull()) return true;
    if (!value.isArray() || value.size() != 4) return reader.fail(where, "expected 4 row node ids");
    for (auto row = 0u; row < 4; ++row)
        if (!reader.id(value.at(row), out[row])) return reader.fail(where, "bad row node id");
    present = true;
    return true;
}

} // namespace draw_description_ribbon_detail
using namespace draw_description_ribbon_detail;

auto ribbon(Reader& reader, const json::Value& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Ribbon;
    if (!reader.id(item["nodeId"], draw.nodeId)) return reader.fail(path, "missing or bad nodeId");
    if (!viewDependence(reader, item, path, draw) || !reader.target(item["target"], path, draw.target) ||
        !reader.bounds(item["bounds"], path, Bounds{BoundsMode::Auto, 0.5, {}, {}}, draw.bounds) ||
        !reader.optionalId(item["proceduralTexture"], path + ".proceduralTexture", draw.proceduralTexture) ||
        !reader.optionalId(item["proceduralMaterial"], path + ".proceduralMaterial", draw.proceduralMaterial) ||
        !reader.resources(item, path, draw.materials, draw.textures, draw.inputs) ||
        !materialCustomSlots(reader, item, path, draw))
        return false;
    draw.material = std::string(item["assetPath"].string());
    if (draw.material.empty()) return reader.fail(path, "a ribbon names its asset path");
    if (draw.materials.size() > 1) return reader.fail(path + ".materials", "a ribbon has at most one material slot");
    // #181: a ribbon's look is its Material pin: builtin:engine-material names its one material, builtin:procedural-material
    // its Procedural Material; builtin:default-ribbon is the engine's vertex-coloured ribbon.
    if (draw.material == "builtin:engine-material" && draw.materials.size() != 1)
        return reader.fail(path + ".materials", "an engine-material ribbon names exactly one material");
    if (draw.material == "builtin:procedural-material" && !draw.proceduralMaterial)
        return reader.fail(path + ".proceduralMaterial", "a procedural-material ribbon names its Procedural Material");
    if (item["billboard"].boolean()) return reader.fail(path, "ribbons are not billboards");

    auto definition = ribbon_adapter::Definition{};
    const auto& plane = item["ribbon"];
    const auto where = path + ".ribbon";
    if (!plane.isObject()) return reader.fail(where, "expected an object");
    auto version = std::int64_t{};
    if (!reader.whole(plane["version"], 1, 1000, version)) return reader.fail(where, "bad version");
    if (version > 1) return reader.fail(where, "newer than this runtime", Result::UnsupportedBinary);
    const auto source = plane["sourceKind"].string();
    if (source != "list" && source != "history" && source != "particles" && source != "field" && source != "pointSet")
        return reader.fail(where, "unknown sourceKind");
    if (!reader.id(plane["sourceNodeId"], definition.source)) return reader.fail(where, "bad sourceNodeId");
    definition.history = source == "history";
    definition.particles = source == "particles" || source == "field" || source == "pointSet";
    definition.pointSet = source == "pointSet";
    if (source == "field" || source == "pointSet")
    {
        auto index = std::int64_t{};
        if (!reader.whole(plane[source == "field" ? "field" : "pointSet"], 0, 255, index))
            return reader.fail(where, "the Field or Point Set index must be 0..255");
        // #103: a Point Set source reads like a Field, past the Field indices.
        definition.field = static_cast<std::int32_t>(index) +
            (source == "pointSet" ? static_cast<std::int32_t>(kLbPointSetTopologySource) : 0);
    }
    if (definition.particles && !topology(reader, plane, where, definition)) return false;
    const auto mode = plane["ribbonMode"];
    if (!mode.isNull() && mode.string() != "single" && mode.string() != "cross")
        return reader.fail(where, "ribbonMode must be single or cross");
    definition.crossRibbon = mode.string() == "cross";
    // #186 Loop (optional, default off): every strip is closed.
    const auto loop = plane["loop"];
    if (!loop.isNull() && !loop.isBool()) return reader.fail(where, "loop must be true or false");
    definition.loop = !loop.isNull() && loop.boolean();
    auto capacity = std::int64_t{};
    if (!reader.whole(plane["capacity"], 0, 0xFFFFFFFF, capacity) || !reader.finite(plane["maxAge"], definition.maxAge))
        return reader.fail(where, "bad capacity or maxAge");
    definition.capacity = static_cast<std::uint32_t>(capacity);
    // #149 history limits (optional, 0 off).
    if ((plane.has("maxLength") && !reader.finite(plane["maxLength"], definition.maxLength)) ||
        (plane.has("minDistance") && !reader.finite(plane["minDistance"], definition.minDistance)))
        return reader.fail(where, "bad maxLength or minDistance");
    const auto facing = plane["facing"].string();
    if (facing != "camera" && facing != "fixedUp") return reader.fail(where, "facing must be camera or fixedUp");
    auto& options = definition.options;
    options.facing = facing == "camera" ? 1u : 0u;
    if (!ribbon::uvModeFromName(std::string(plane["uvMode"].string()).c_str(), options.uvMode))
        return reader.fail(where, "unknown uvMode");
    auto ok = true;
    const auto real = [&](const char* key, float& field) {
        auto number = 0.0;
        ok = ok && reader.finite(plane[key], number);
        field = static_cast<float>(number);
    };
    real("repeatLength", options.repeatLength);
    real("headLength", options.headLength);
    real("tailLength", options.tailLength);
    real("headRatio", options.headRatio);
    real("tailRatio", options.tailRatio);
    real("headU", options.headU);
    real("tailU", options.tailU);
    const auto& up = plane["up"];
    ok = ok && up.isArray() && up.size() == 3;
    auto lanes = std::array<double, 3>{};
    for (auto lane = 0u; ok && lane < 3; ++lane) ok = reader.finite(up.at(lane), lanes[lane]);
    if (!ok) return reader.fail(where, "bad uv or up settings");
    options.upX = static_cast<float>(lanes[0]);
    options.upY = static_cast<float>(lanes[1]);
    options.upZ = static_cast<float>(lanes[2]);

    const auto& points = plane["points"];
    if (!points.isArray() || points.size() > 64) return reader.fail(where + ".points", "at most 64 points");
    for (const auto& point : points.items())
    {
        auto position = std::array<double, 3>{};
        auto color = std::array<double, 4>{};
        auto width = 0.0;
        auto valid = point.isObject() && point["position"].size() == 3 && point["color"].size() == 4 &&
            reader.finite(point["width"], width) && width >= 0;
        for (auto lane = 0u; valid && lane < 3; ++lane) valid = reader.finite(point["position"].at(lane), position[lane]);
        for (auto lane = 0u; valid && lane < 4; ++lane) valid = reader.finite(point["color"].at(lane), color[lane]);
        if (!valid) return reader.fail(where + ".points", "each point needs position, width >= 0 and color");
        definition.points.push_back({static_cast<float>(position[0]), static_cast<float>(position[1]),
            static_cast<float>(position[2]), static_cast<float>(width), static_cast<float>(color[0]),
            static_cast<float>(color[1]), static_cast<float>(color[2]), static_cast<float>(color[3])});
    }
    // The ribbon's own inputs (no material parameter) drive its geometry; material parameters stay in draw.inputs.
    for (const auto& input : draw.inputs)
    {
        if (input.parameter) continue;
        auto parsed = ribbon_adapter::Input{};
        parsed.id = input.id;
        parsed.width = input.width;
        parsed.component = input.sourceComponent;
        parsed.defaults = input.defaults;
        parsed.connected = input.source.has_value();
        if (input.source) parsed.source = *input.source;
        definition.inputs.push_back(std::move(parsed));
    }
    const auto& graph = item["renderGraph"];
    if (!graph.isNull() && !graph.isString()) return reader.fail(path + ".renderGraph", "expected base64 text");
    if (!ribbon_adapter::loadRenderGraph(std::string(graph.string()), definition))
        return reader.fail(path + ".renderGraph", "a ribbon Render Graph needs position, size and color");
    if (!rowArray(reader, item["drawMatrixRowNodeIds"], path + ".drawMatrixRowNodeIds", definition.drawRows,
            definition.hasDrawRows) ||
        !rowArray(reader, item["sourceDrawMatrixRowNodeIds"], path + ".sourceDrawMatrixRowNodeIds",
            definition.sourceDrawRows, definition.hasSourceDrawRows))
        return false;
    if (definition.hasDrawRows && !definition.renderGraph && !definition.particles)
        return reader.fail(path, "a Draw Matrix needs a Render Graph or a particle source");
    if (definition.hasSourceDrawRows && !definition.particles)
        return reader.fail(path, "a source Draw Matrix needs a particle source");
    // #286: one Draw Matrix per point, the drawer's: a Direct Draw's card (drawRows) or the producer's (sourceDrawRows).
    if (definition.hasDrawRows && definition.hasSourceDrawRows)
        return reader.fail(path, "a ribbon point takes one Draw Matrix: the drawer's");
    if (!ribbon_adapter::validate(definition)) return reader.fail(path, "ribbon settings out of range");
    draw.renderGraph = definition.renderGraph;
    if (!graph.string().empty() && !reader.decodeBase64(graph.string(), draw.renderGraphBytes))
        return reader.fail(path + ".renderGraph", "bad base64");
    if (definition.hasDrawRows) draw.drawMatrix = definition.drawRows;
    draw.ribbon = std::move(definition);
    return true;
}

} // namespace liberafx::draw::detail
