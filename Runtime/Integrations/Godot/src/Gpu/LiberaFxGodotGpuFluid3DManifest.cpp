// Fluid 3D programs of the GPU manifest (docs/design/fluid-3d.md), read as Unreal's LiberaFluid3DJson.h:
// camelCase settings with enum names; World force names are lowered to worldFieldIndices.
#include "LiberaFxGodotGpuManifestDetail.h"
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace liberafx::godot_adapter::gpu_detail {

using namespace godot;
using liberafx::gpu::Fluid3DSettings;

namespace {
auto integer(const Dictionary& values, const char* key, double minimum, double maximum, std::uint32_t& out) -> bool
{
    const auto value = number(values.get(key, Variant{}));
    if (!std::isfinite(value) || value < minimum || value > maximum || std::floor(value) != value) return false;
    out = static_cast<std::uint32_t>(value);
    return true;
}

auto readSettings(const Dictionary& values, const Array* worldFieldIndices, Fluid3DSettings& settings) -> bool
{
    static const std::unordered_set<std::string> known{
        "domainWidth", "domainHeight", "domainDepth", "maximumStep", "velocityDissipation", "densityDissipation", "buoyancy",
        "vorticity", "sourceX", "sourceY", "sourceZ", "sourceRadius", "sourceAmount", "sourceVelocityX", "sourceVelocityY",
        "sourceVelocityZ", "fuelBurnRate", "ignitionTemperature", "heatYield", "coolingRate", "sourceTemperature", "gravity",
        "initialWaterLevel", "maximumWaterSpeed", "colorR", "colorG", "colorB", "colorA", "absorption", "emission", "foam",
        "publishThreshold", "version", "model", "width", "height", "depth", "pressureIterations", "maximumSubsteps",
        "sourceEnabled", "marchSteps", "forces", "worldForces"};
    const auto keys = values.keys();
    for (auto index = 0; index < keys.size(); ++index)
        if (keys[index].get_type() != Variant::STRING || !known.count(static_cast<String>(keys[index]).utf8().get_data())) return false;
    settings = Fluid3DSettings{};
    const auto model = text(values, "model");
    if (model == "Smoke") settings.model = 0;
    else if (model == "Combustion") settings.model = 1;
    else if (model == "Water") settings.model = 2;
    else return false;
    const auto enabled = values.get("sourceEnabled", Variant{});
    if (!integer(values, "version", 1, 1, settings.version) || !integer(values, "width", 8, 256, settings.width) ||
        !integer(values, "height", 8, 256, settings.height) || !integer(values, "depth", 8, 256, settings.depth) ||
        !integer(values, "pressureIterations", 1, 128, settings.pressureIterations) ||
        !integer(values, "maximumSubsteps", 1, 64, settings.maximumSubsteps) ||
        !integer(values, "marchSteps", 8, 512, settings.marchSteps) || enabled.get_type() != Variant::BOOL)
        return false;
    settings.sourceEnabled = static_cast<bool>(enabled);
    const std::pair<const char*, float*> numbers[] = {
        {"domainWidth", &settings.domainWidth}, {"domainHeight", &settings.domainHeight}, {"domainDepth", &settings.domainDepth},
        {"maximumStep", &settings.maximumStep}, {"velocityDissipation", &settings.velocityDissipation},
        {"densityDissipation", &settings.densityDissipation}, {"buoyancy", &settings.buoyancy}, {"vorticity", &settings.vorticity},
        {"sourceX", &settings.sourceX}, {"sourceY", &settings.sourceY}, {"sourceZ", &settings.sourceZ},
        {"sourceRadius", &settings.sourceRadius}, {"sourceAmount", &settings.sourceAmount},
        {"sourceVelocityX", &settings.sourceVelocityX}, {"sourceVelocityY", &settings.sourceVelocityY},
        {"sourceVelocityZ", &settings.sourceVelocityZ}, {"fuelBurnRate", &settings.fuelBurnRate},
        {"ignitionTemperature", &settings.ignitionTemperature}, {"heatYield", &settings.heatYield},
        {"coolingRate", &settings.coolingRate}, {"sourceTemperature", &settings.sourceTemperature}, {"gravity", &settings.gravity},
        {"initialWaterLevel", &settings.initialWaterLevel}, {"maximumWaterSpeed", &settings.maximumWaterSpeed},
        {"colorR", &settings.colorR}, {"colorG", &settings.colorG}, {"colorB", &settings.colorB}, {"colorA", &settings.colorA},
        {"absorption", &settings.absorption}, {"emission", &settings.emission}, {"foam", &settings.foam},
        {"publishThreshold", &settings.publishThreshold}};
    for (const auto& [key, target] : numbers)
        if (!floatSetting(values, key, *target)) return false;

    if (values.has("forces"))
    {
        auto forces = Array{};
        if (!array(values, "forces", forces) || forces.size() > 8) return false;
        auto ordered = std::vector<std::array<std::uint8_t, 16>>{};
        static const char* const kinds[] = {"Acceleration", "Noise", "CurlNoise", "CellPosition", "Time", "Density",
            "Temperature", "Add", "Multiply", "Sine", "Smoothstep"};
        for (auto index = 0; index < forces.size(); ++index)
        {
            auto force = Dictionary{};
            auto id = std::array<std::uint8_t, 16>{};
            if (!object(forces[index], force) ||
                force.size() != 11 + (force.has("inputA") ? 1 : 0) + (force.has("inputB") ? 1 : 0) ||
                !nodeId(text(force, "id"), id) || std::find(ordered.begin(), ordered.end(), id) != ordered.end())
                return false;
            auto& node = settings.forces[static_cast<std::size_t>(index)];
            node.kind = 255;
            for (auto candidate = 0u; candidate < 11u; ++candidate)
                if (text(force, "kind") == kinds[candidate]) node.kind = candidate;
            if (node.kind == 255) return false;
            for (const auto& [key, target] : {std::pair{"inputA", &node.inputA}, std::pair{"inputB", &node.inputB}})
            {
                if (!force.has(key)) continue;
                auto reference = std::array<std::uint8_t, 16>{};
                if (!nodeId(text(force, key), reference)) return false;
                const auto source = std::find(ordered.begin(), ordered.end(), reference);
                if (source == ordered.end()) return false;
                *target = static_cast<std::uint32_t>(source - ordered.begin() + 1);
            }
            ordered.push_back(id);
            for (const auto& [key, target] : {std::pair{"x", &node.x}, std::pair{"y", &node.y}, std::pair{"z", &node.z},
                     std::pair{"strength", &node.strength}, std::pair{"frequency", &node.frequency},
                     std::pair{"roughness", &node.roughness}, std::pair{"animationSpeed", &node.animationSpeed}})
                if (!floatSetting(force, key, *target)) return false;
            if (!integer(force, "seed", 0, 16777215, node.seed) || !integer(force, "octaves", 1, 8, node.octaves)) return false;
        }
        settings.forceCount = static_cast<std::uint32_t>(forces.size());
    }
    if (values.has("worldForces"))
    {
        auto forces = Array{};
        if (!array(values, "worldForces", forces) || forces.size() > 4 || !worldFieldIndices ||
            worldFieldIndices->size() != forces.size())
            return false;
        for (auto index = 0; index < forces.size(); ++index)
        {
            auto force = Dictionary{};
            auto& target = settings.worldForces[static_cast<std::size_t>(index)];
            if (!object(forces[index], force) || force.size() != 3 || text(force, "field").is_empty() ||
                !floatSetting(force, "strength", target.strength))
                return false;
            const auto output = text(force, "output");
            if (output == "Force") target.output = 0;
            else if (output == "Pull") target.output = 1;
            else return false;
            const auto field = number((*worldFieldIndices)[index]);
            if (!std::isfinite(field) || field < 0 || field > 255 || std::floor(field) != field) return false;
            target.fieldIndex = static_cast<std::int32_t>(field);
        }
        settings.worldForceCount = static_cast<std::uint32_t>(forces.size());
    }
    else if (worldFieldIndices && !worldFieldIndices->is_empty())
        return false;
    return liberafx::gpu::validFluid3DSettings(settings);
}
} // namespace

auto readFluid3DPrograms(const Array& entries, std::vector<NodeId>& ids,
    const std::vector<std::pair<NodeId, MatrixRows>>& bindings, std::vector<Fluid3DProgram>& programs, String& error) -> Result
{
    for (auto index = 0; index < entries.size(); ++index)
    {
        auto entry = Dictionary{};
        auto values = Dictionary{};
        auto node = NodeId{};
        if (!object(entries[index], entry) || !nodeId(text(entry, "nodeId"), node) ||
            !object(entry.get("settings", Variant{}), values))
            return fail(error, "Invalid Fluid3D program entry");
        const auto snapshot = std::find(ids.begin(), ids.end(), node);
        if (snapshot == ids.end()) return fail(error, "Duplicate, overlapping or unmatched Fluid3D GPU container ID");
        auto indices = Array{};
        if (entry.has("worldFieldIndices") && (!array(entry, "worldFieldIndices", indices) || indices.size() > 4))
            return fail(error, "Fluid3D worldFieldIndices must be an array of up to 4 Field indices", Result::UnsupportedBinary);
        auto program = Fluid3DProgram{};
        if (!readSettings(values, indices.is_empty() ? nullptr : &indices, program.settings))
            return fail(error, "Invalid Fluid3D program settings or World force lowering", Result::UnsupportedBinary);
        auto source = GpuFieldSourceConfig{};
        const auto read = readFieldSource(entry, source, error);
        if (read != Result::Ok) return read;
        program.fieldTags = source.tags;
        program.fieldCell = source.cell;
        const auto grid = readFluidFieldConfig(entry, liberafx::gpu::kLbFluid3DFieldGrid(program.settings), program.fluidField, error);
        if (grid != Result::Ok) return grid;
        program.nodeId = node;
        const auto binding = std::find_if(bindings.begin(), bindings.end(), [&](const auto& item) { return item.first == node; });
        if (binding != bindings.end())
        {
            program.hasMatrix = true;
            program.matrixRows = binding->second;
        }
        ids.erase(snapshot);
        programs.push_back(std::move(program));
    }
    return Result::Ok;
}

} // namespace liberafx::godot_adapter::gpu_detail
