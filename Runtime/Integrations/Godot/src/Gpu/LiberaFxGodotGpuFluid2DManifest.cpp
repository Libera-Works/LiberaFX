// Fluid 2D settings and programs of the GPU manifest.
#include "LiberaFxGodotGpuManifestDetail.h"
#include "LiberaFxGodotCoordinates.h"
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
    String& detail, const Array* worldFieldIndices) -> bool
{
    auto optionalCount = values.has("vorticity") ? 1 : 0;
    for (const auto* key : {"model", "gravity", "initialWaterDepth", "maximumWaterSpeed", "fuelBurnRate",
        "ignitionTemperature", "heatYield", "coolingRate", "sourceTemperature", "forces", "worldForces"})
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
    // World forces (world-layers.md §4.6): names in the settings, Field table indices on the program entry.
    settings.worldForceCount = 0;
    const auto indexCount = worldFieldIndices ? worldFieldIndices->size() : 0;
    if (values.has("worldForces"))
    {
        auto forces = Array{};
        if (!array(values, "worldForces", forces) || forces.size() > 4 || forces.size() != indexCount)
            return invalid("worldForces");
        for (auto index = 0; index < forces.size(); ++index)
        {
            auto force = Dictionary{};
            auto& target = settings.worldForces[index];
            if (!object(forces[index], force) || force.size() != 3 || text(force, "field").is_empty() ||
                !floatSetting(force, "strength", target.strength))
                return invalid("worldForces.entry");
            const auto kind = text(force, "output");
            if (kind == "Force") target.output = 0;
            else if (kind == "Pull") target.output = 1;
            else return invalid("worldForces.output");
            const auto field = number((*worldFieldIndices)[index]);
            if (!std::isfinite(field) || field < 0 || field > 255 || std::floor(field) != field)
                return invalid("worldFieldIndices");
            target.fieldIndex = static_cast<std::int32_t>(field);
        }
        settings.worldForceCount = static_cast<std::uint32_t>(forces.size());
    }
    else if (indexCount != 0)
    {
        return invalid("worldFieldIndices");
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
        auto indices = Array{};
        if (entry.has("worldFieldIndices") && (!array(entry, "worldFieldIndices", indices) || indices.is_empty()))
            return fail(error, "Fluid2D worldFieldIndices must be a non-empty array", Result::UnsupportedBinary);
        if (!readFluid2DSettings(settingsValue, program.settings, settingsError, &indices)) {
            return fail(error, settingsError, Result::UnsupportedBinary);
        }
        const auto grid = readFluidFieldConfig(entry, liberafx::gpu::kLbFluid2DFieldGrid(program.settings), program.fluidField, error);
        if (grid != Result::Ok) return grid;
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

} // namespace liberafx::godot_adapter::gpu_detail
