// #139 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): Fluid 2D and Fluid 3D programs (fluidPrograms, fluid3DPrograms):
// camelCase settings with enum names, force graphs, World forces lowered to Field table indices, the coarse Fluid
// Field grid and a Fluid 3D's World Field source.
#include "LbGpuPayloadDetail.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <type_traits>

namespace liberafx::gpu_payload::detail {

namespace gpu_payload_fluid_detail {

auto unsignedSetting(const json::Value& values, const char* key, double minimum, double maximum, std::uint32_t& out) -> bool
{
    const auto& item = values[key];
    if (!item.isNumber()) return false;
    const auto value = item.number();
    if (!std::isfinite(value) || value < minimum || value > maximum || std::floor(value) != value) return false;
    out = static_cast<std::uint32_t>(value);
    return true;
}

auto floatSetting(const json::Value& values, const char* key, float& out) -> bool
{
    const auto& item = values[key];
    if (!item.isNumber()) return false;
    const auto value = item.number();
    if (!std::isfinite(value) || std::fabs(value) > std::numeric_limits<float>::max()) return false;
    out = static_cast<float>(value);
    return true;
}

constexpr double kLbMaxWhole = std::numeric_limits<std::uint32_t>::max();

// A force graph node (Fluid2DForceNode / Fluid3DForceNode): kind, inputs naming earlier nodes, parameters.
template <typename Node>
auto forces(Reader& reader, const json::Value& values, const std::string& where, std::array<Node, 8>& out,
    std::uint32_t& count, bool volume) -> bool
{
    count = 0;
    const auto& list = values["forces"];
    if (list.isNull()) return true;
    if (!list.isArray() || list.size() > out.size()) return reader.fail(where, "at most 8 force nodes");
    static const char* const kinds[] = {"Acceleration", "Noise", "CurlNoise", "CellPosition", "Time", "Density", "Temperature",
        "Add", "Multiply", "Sine", "Smoothstep"};
    auto ordered = std::vector<Id>{};
    for (auto index = 0u; index < list.size(); ++index)
    {
        const auto& force = list.at(index);
        const auto at = path(where, index);
        auto id = Id{};
        if (!force.isObject() || !nodeId(force["id"], id) || std::find(ordered.begin(), ordered.end(), id) != ordered.end())
            return reader.fail(at + ".id", "invalid or duplicate force node id");
        auto& node = out[index];
        node = Node{};
        auto known = false;
        for (auto kind = 0u; kind < 11u; ++kind)
        {
            if (force["kind"].string() == kinds[kind])
            {
                node.kind = kind;
                known = true;
            }
        }
        if (!known) return reader.fail(at + ".kind", "unknown force kind");
        for (const auto& [key, target] : {std::pair{"inputA", &node.inputA}, std::pair{"inputB", &node.inputB}})
        {
            if (!force.has(key)) continue;
            auto reference = Id{};
            const auto source = nodeId(force[key], reference) ? std::find(ordered.begin(), ordered.end(), reference) : ordered.end();
            if (source == ordered.end()) return reader.fail(at + "." + key, "must name an earlier force node");
            *target = static_cast<std::uint32_t>(source - ordered.begin() + 1);
        }
        ordered.push_back(id);
        auto valid = floatSetting(force, "x", node.x) && floatSetting(force, "y", node.y) &&
            floatSetting(force, "strength", node.strength) && floatSetting(force, "frequency", node.frequency) &&
            floatSetting(force, "roughness", node.roughness) && floatSetting(force, "animationSpeed", node.animationSpeed) &&
            unsignedSetting(force, "seed", 0, volume ? 16777215 : kLbMaxWhole, node.seed) &&
            unsignedSetting(force, "octaves", volume ? 1 : 0, volume ? 8 : kLbMaxWhole, node.octaves);
        if constexpr (std::is_same_v<Node, gpu::Fluid3DForceNode>) valid = valid && floatSetting(force, "z", node.z);
        if (!valid) return reader.fail(at, "invalid force parameters");
    }
    count = static_cast<std::uint32_t>(list.size());
    return true;
}

// World forces (world-layers.md §4.6): names in the settings, Field table indices on the program entry.
template <typename Force>
auto worldForces(Reader& reader, const json::Value& values, const json::Value& indices, const std::string& where,
    std::array<Force, 4>& out, std::uint32_t& count) -> bool
{
    count = 0;
    const auto& list = values["worldForces"];
    const auto indexCount = indices.isArray() ? indices.size() : 0u;
    if (list.isNull())
    {
        if (indexCount != 0) return reader.fail(where, "worldFieldIndices without World forces");
        return true;
    }
    if (!list.isArray() || list.size() > out.size() || list.size() != indexCount)
        return reader.fail(where + ".worldForces", "at most 4 World forces, one Field index each");
    for (auto index = 0u; index < list.size(); ++index)
    {
        const auto& force = list.at(index);
        auto& target = out[index];
        auto field = std::int64_t{};
        if (!force.isObject() || force["field"].string().empty() || !floatSetting(force, "strength", target.strength) ||
            !reader.whole(indices.at(index), 0, 255, field))
            return reader.fail(path(where + ".worldForces", index), "needs a field name, a strength and a Field index 0..255");
        const auto output = force["output"].string();
        if (output == "Force") target.output = 0;
        else if (output == "Pull") target.output = 1;
        else return reader.fail(path(where + ".worldForces", index), "output must be Force or Pull");
        target.fieldIndex = static_cast<std::int32_t>(field);
    }
    count = static_cast<std::uint32_t>(list.size());
    return true;
}

// fieldGrid: the coarse grid Collect Libera Fluids Fields reads (tags and the fluid's own factor and cells).
auto fieldGrid(Reader& reader, const json::Value& entry, const std::string& where, const gpu::FluidFieldGrid& expected,
    const gpu::FluidFieldGrid& gpuGrid, FluidField& out) -> bool
{
    out = FluidField{};
    const auto& grid = entry["fieldGrid"];
    if (grid.isNull()) return true;
    const auto& tags = grid["tags"];
    const auto& dims = grid["dims"];
    if (!grid.isObject() || !tags.isArray() || tags.size() < 1 || tags.size() > 64 || !grid["factor"].isNumber() ||
        grid["factor"].number() != expected.factor || !dims.isArray() || dims.size() != 3)
        return reader.fail(where, "needs 1 to 64 tags and the fluid's coarse factor and cells", Result::UnsupportedBinary);
    for (auto axis = 0u; axis < 3u; ++axis)
        if (!dims.at(axis).isNumber() || dims.at(axis).number() != expected.dims[axis])
            return reader.fail(where + ".dims", "must be the fluid's coarse cells", Result::UnsupportedBinary);
    for (const auto& item : tags.items())
    {
        if (!item.isString() || !tag(item.string())) return reader.fail(where + ".tags", "a tag is 1..256 bytes", Result::UnsupportedBinary);
        out.tags.emplace_back(item.string());
    }
    out.grid = expected;
    out.gpuGrid = gpuGrid;
    return true;
}

auto settings2D(Reader& reader, const json::Value& values, const json::Value& indices, const std::string& where,
    gpu::Fluid2DSettings& settings) -> bool
{
    settings = gpu::Fluid2DSettings{};
    const auto invalid = [&](const char* key) { return reader.fail(where + "." + key, "invalid Fluid 2D setting", Result::UnsupportedBinary); };
    const std::pair<const char*, std::uint32_t*> integers[] = {{"version", &settings.version}, {"width", &settings.width},
        {"height", &settings.height}, {"pressureIterations", &settings.pressureIterations}, {"maximumSubsteps", &settings.maximumSubsteps}};
    for (const auto& [key, target] : integers)
        if (!unsignedSetting(values, key, 0, kLbMaxWhole, *target)) return invalid(key);
    const std::pair<const char*, float*> required[] = {{"domainWidth", &settings.domainWidth}, {"domainHeight", &settings.domainHeight},
        {"maximumStep", &settings.maximumStep}, {"velocityDissipation", &settings.velocityDissipation},
        {"densityDissipation", &settings.densityDissipation}, {"sourceX", &settings.sourceX}, {"sourceY", &settings.sourceY},
        {"sourceRadius", &settings.sourceRadius}, {"sourceDensity", &settings.sourceDensity},
        {"sourceVelocityX", &settings.sourceVelocityX}, {"sourceVelocityY", &settings.sourceVelocityY},
        {"buoyancy", &settings.buoyancy}, {"colorR", &settings.colorR}, {"colorG", &settings.colorG}, {"colorB", &settings.colorB},
        {"colorA", &settings.colorA}};
    for (const auto& [key, target] : required)
        if (!floatSetting(values, key, *target)) return invalid(key);
    if (!values["sourceEnabled"].isBool()) return invalid("sourceEnabled");
    settings.sourceEnabled = values["sourceEnabled"].boolean();
    settings.vorticity = 0;
    const std::pair<const char*, float*> optional[] = {{"vorticity", &settings.vorticity}, {"gravity", &settings.gravity},
        {"initialWaterDepth", &settings.initialWaterDepth}, {"maximumWaterSpeed", &settings.maximumWaterSpeed},
        {"fuelBurnRate", &settings.fuelBurnRate}, {"ignitionTemperature", &settings.ignitionTemperature},
        {"heatYield", &settings.heatYield}, {"coolingRate", &settings.coolingRate}, {"sourceTemperature", &settings.sourceTemperature},
        {"exposureCompensation", &settings.exposureCompensation}, {"fieldDepth", &settings.fieldDepth}};
    for (const auto& [key, target] : optional)
        if (values.has(key) && !floatSetting(values, key, *target)) return invalid(key);
    if (values.has("model"))
    {
        const auto model = values["model"].string();
        if (model == "Smoke") settings.model = 0;
        else if (model == "FreeSurface") settings.model = 1;
        else if (model == "ShallowWater") settings.model = 2;
        else if (model == "Combustion") settings.model = 3;
        else return invalid("model");
    }
    if (!forces(reader, values, where + ".forces", settings.forces, settings.forceCount, false) ||
        !worldForces(reader, values, indices, where, settings.worldForces, settings.worldForceCount))
        return false;
    if (!gpu::validFluid2DSettings(settings)) return reader.fail(where, "Fluid 2D settings are outside supported limits", Result::UnsupportedBinary);
    return true;
}

// The light on smoke and fire; without the entry it is not lit.
auto light3D(Reader& reader, const json::Value& values, const std::string& where, gpu::Fluid3DLight& light) -> bool
{
    const auto invalid = [&](const char* key) { return reader.fail(where + "." + key, "invalid Fluid 3D light setting", Result::UnsupportedBinary); };
    if (!values.isObject()) return reader.fail(where, "must be an object");
    const auto source = values["source"].string();
    if (source == "None") light.source = 0;
    else if (source == "Scene") light.source = 1;
    else if (source == "Own") light.source = 2;
    else return invalid("source");
    const auto detail = values["detail"].string();
    if (detail != "Fine" && detail != "Coarse") return invalid("detail");
    light.coarse = detail == "Coarse" ? 1u : 0u;
    const std::pair<const char*, float*> numbers[] = {{"directionX", &light.directionX}, {"directionY", &light.directionY},
        {"directionZ", &light.directionZ}, {"colorR", &light.colorR}, {"colorG", &light.colorG}, {"colorB", &light.colorB},
        {"strength", &light.strength}, {"ambientR", &light.ambientR}, {"ambientG", &light.ambientG}, {"ambientB", &light.ambientB},
        {"shadowStrength", &light.shadowStrength}, {"shadowR", &light.shadowR}, {"shadowG", &light.shadowG},
        {"shadowB", &light.shadowB}, {"through", &light.through}, {"smokeR", &light.smokeR}, {"smokeG", &light.smokeG},
        {"smokeB", &light.smokeB}, {"fireStrength", &light.fireStrength}, {"fireReach", &light.fireReach}};
    for (const auto& [key, target] : numbers)
        if (!floatSetting(values, key, *target)) return invalid(key);
    return true;
}

auto settings3D(Reader& reader, const json::Value& values, const json::Value& indices, const std::string& where,
    gpu::Fluid3DSettings& settings) -> bool
{
    settings = gpu::Fluid3DSettings{};
    const auto invalid = [&](const char* key) { return reader.fail(where + "." + key, "invalid Fluid 3D setting", Result::UnsupportedBinary); };
    const auto model = values["model"].string();
    if (model == "Smoke") settings.model = 0;
    else if (model == "Combustion") settings.model = 1;
    else if (model == "Water") settings.model = 2;
    else return invalid("model");
    struct Integer { const char* key; double minimum, maximum; std::uint32_t* target; };
    const Integer integers[] = {{"version", 1, 1, &settings.version}, {"width", 8, 256, &settings.width},
        {"height", 8, 256, &settings.height}, {"depth", 8, 256, &settings.depth},
        {"pressureIterations", 1, 128, &settings.pressureIterations}, {"maximumSubsteps", 1, 64, &settings.maximumSubsteps},
        {"marchSteps", 8, 512, &settings.marchSteps}};
    for (const auto& item : integers)
        if (!unsignedSetting(values, item.key, item.minimum, item.maximum, *item.target)) return invalid(item.key);
    if (!values["sourceEnabled"].isBool()) return invalid("sourceEnabled");
    settings.sourceEnabled = values["sourceEnabled"].boolean();
    const std::pair<const char*, float*> numbers[] = {{"domainWidth", &settings.domainWidth},
        {"domainHeight", &settings.domainHeight}, {"domainDepth", &settings.domainDepth}, {"maximumStep", &settings.maximumStep},
        {"velocityDissipation", &settings.velocityDissipation}, {"densityDissipation", &settings.densityDissipation},
        {"buoyancy", &settings.buoyancy}, {"vorticity", &settings.vorticity}, {"sourceX", &settings.sourceX},
        {"sourceY", &settings.sourceY}, {"sourceZ", &settings.sourceZ}, {"sourceRadius", &settings.sourceRadius},
        {"sourceAmount", &settings.sourceAmount}, {"sourceVelocityX", &settings.sourceVelocityX},
        {"sourceVelocityY", &settings.sourceVelocityY}, {"sourceVelocityZ", &settings.sourceVelocityZ},
        {"fuelBurnRate", &settings.fuelBurnRate}, {"ignitionTemperature", &settings.ignitionTemperature},
        {"heatYield", &settings.heatYield}, {"coolingRate", &settings.coolingRate},
        {"sourceTemperature", &settings.sourceTemperature}, {"gravity", &settings.gravity},
        {"initialWaterLevel", &settings.initialWaterLevel}, {"maximumWaterSpeed", &settings.maximumWaterSpeed},
        {"colorR", &settings.colorR}, {"colorG", &settings.colorG}, {"colorB", &settings.colorB}, {"colorA", &settings.colorA},
        {"absorption", &settings.absorption}, {"emission", &settings.emission}, {"foam", &settings.foam},
        {"publishThreshold", &settings.publishThreshold}};
    for (const auto& [key, target] : numbers)
        if (!floatSetting(values, key, *target)) return invalid(key);
    if (values.has("exposureCompensation") && !floatSetting(values, "exposureCompensation", settings.exposureCompensation))
        return invalid("exposureCompensation");
    if (values.has("sourceSeconds") && !floatSetting(values, "sourceSeconds", settings.sourceSeconds)) return invalid("sourceSeconds");
    if (values.has("light") && !light3D(reader, values["light"], where + ".light", settings.light)) return false;
    if (!forces(reader, values, where + ".forces", settings.forces, settings.forceCount, true) ||
        !worldForces(reader, values, indices, where, settings.worldForces, settings.worldForceCount))
        return false;
    if (!gpu::validFluid3DSettings(settings)) return reader.fail(where, "Fluid 3D settings are outside supported limits", Result::UnsupportedBinary);
    return true;
}

// surfaceEvents: { set, points, amount, fromSpeed } for each Point Set that the water fills (#399).
auto surfaceEvents(Reader& reader, const json::Value& entry, const std::string& where, const gpu::Fluid3DSettings& settings,
    std::vector<SurfaceEvents>& out) -> bool
{
    out.clear();
    const auto& list = entry["surfaceEvents"];
    if (list.isNull()) return true;
    if (!list.isArray() || list.size() == 0 || list.size() > kLbMaxPointSetPublishes) return reader.fail(where, "1 to 8 Point Sets");
    for (auto index = 0u; index < list.size(); ++index)
    {
        const auto& item = list.at(index);
        const auto at = path(where, index);
        auto row = SurfaceEvents{};
        auto set = std::int64_t{}, points = std::int64_t{};
        if (!item.isObject() || !reader.whole(item["set"], 0, 63, set) || !reader.whole(item["points"], 1, gpu_point_set::kLbMaxPoints, points) ||
            !floatSetting(item, "amount", row.events.amount) || !floatSetting(item, "fromSpeed", row.events.fromSpeed))
            return reader.fail(at, "needs a set below 64, points, amount and fromSpeed");
        row.events.set = row.publish.set = static_cast<std::uint32_t>(set);
        if (!gpu::validFluid3DEvents(settings, row.events)) return reader.fail(at, "needs water, and an amount and a fromSpeed within their limits");
        if (points != gpu::fluid3DEventPoints(settings)) return reader.fail(at, "a water gives one point for each block of 4 x 4 x 4 cells");
        for (const auto& other : out)
            if (other.publish.set == row.publish.set) return reader.fail(at, "publishes a Point Set twice");
        row.publish.points = row.publish.slots = static_cast<std::uint32_t>(points);
        row.publish.regionWords = static_cast<std::uint32_t>(gpu_point_set::regionWords(row.publish.points, 0));
        row.publish.scratchWords = static_cast<std::uint32_t>(gpu_point_set::scratchWords(row.publish.slots, 0));
        out.push_back(row);
    }
    return true;
}

} // namespace gpu_payload_fluid_detail
using namespace gpu_payload_fluid_detail;

auto fluid2D(Reader& reader, const json::Value& entry, const std::string& where, Fluid2D& out) -> bool
{
    const auto& renderer = entry["renderer"];
    if (!entry.isObject() || !nodeId(entry["nodeId"], out.nodeId) || !entry["settings"].isObject() || !renderer.isObject())
        return reader.fail(where, "a Fluid 2D program needs nodeId, settings and renderer");
    if (entry.has("automaticPlane"))
    {
        if (!entry["automaticPlane"].isBool()) return reader.fail(where + ".automaticPlane", "must be a boolean");
        out.automaticPlane = entry["automaticPlane"].boolean();
    }
    const auto& indices = entry["worldFieldIndices"];
    if (entry.has("worldFieldIndices") && (!indices.isArray() || indices.size() == 0))
        return reader.fail(where + ".worldFieldIndices", "must be a non-empty array", Result::UnsupportedBinary);
    if (!settings2D(reader, entry["settings"], indices, where + ".settings", out.settings) ||
        !fieldGrid(reader, entry, where + ".fieldGrid", gpu::kLbFluid2DFieldGrid(out.settings),
            gpu::kLbFluid2DFieldGrid(out.settings, gpu::kLbFluidFieldGpuLimit), out.field))
        return false;
    // The model's own built-in material.
    const auto* expected = out.settings.model == 3 ? "builtin:fluid-fire"
        : out.settings.model == 1 || out.settings.model == 2 ? "builtin:fluid-water" : "builtin:fluid-alpha";
    out.material = std::string(renderer["material"].string());
    if (out.material != expected) return reader.fail(where + ".renderer.material", std::string("expected ") + expected, Result::UnsupportedBinary);
    if (!reader.finite(renderer["sizeScale"], out.sizeScale) || out.sizeScale <= 0 || out.sizeScale > 10000)
        return reader.fail(where + ".renderer.sizeScale", "must be in (0, 10000]", Result::UnsupportedBinary);
    return true;
}

auto fluid3D(Reader& reader, const json::Value& entry, const std::string& where, Fluid3D& out) -> bool
{
    if (!entry.isObject() || !nodeId(entry["nodeId"], out.nodeId) || !entry["settings"].isObject())
        return reader.fail(where, "a Fluid 3D program needs nodeId and settings");
    const auto& indices = entry["worldFieldIndices"];
    if (entry.has("worldFieldIndices") && (!indices.isArray() || indices.size() > 4))
        return reader.fail(where + ".worldFieldIndices", "must be an array of up to 4 Field indices", Result::UnsupportedBinary);
    return settings3D(reader, entry["settings"], indices, where + ".settings", out.settings) &&
        surfaceEvents(reader, entry, where + ".surfaceEvents", out.settings, out.surfaceEvents) &&
        fieldSource(reader, entry, where + ".fieldSource", out.fieldSource) &&
        fieldGrid(reader, entry, where + ".fieldGrid", gpu::kLbFluid3DFieldGrid(out.settings),
            gpu::kLbFluid3DFieldGrid(out.settings, gpu::kLbFluidFieldGpuLimit), out.field);
}

} // namespace liberafx::gpu_payload::detail
