// #139 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): Fluid 2D and Fluid 3D programs (fluidPrograms, fluid3DPrograms):
// settings, force graphs, pushing Fields lowered to Field table indices, the coarse Fluid
// Field grid and a Fluid 3D's World Field source.
#include "LbGpuPayloadDetail.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

#include <algorithm>
#include <type_traits>

namespace liberafx::gpu_payload::detail {

namespace gpu_payload_fluid_detail {

// A force graph node (Fluid2DForceNode / Fluid3DForceNode): kind, inputs naming earlier nodes, parameters.
template <typename Node>
auto forces(const BlockReader& in, blocks::Rows<blocks::GpuForceRecord> rows, const std::string& where, std::array<Node, 8>& out,
    std::uint32_t& count) -> bool
{
    constexpr auto volume = std::is_same_v<Node, gpu::Fluid3DForceNode>;
    count = 0;
    const auto list = in.rows(rows);
    if (list.size() > out.size()) return in.fail(where, "at most 8 force nodes");
    for (auto index = std::size_t{}; index < list.size(); ++index)
    {
        const auto& force = list[index];
        const auto at = path(where, index);
        const auto before = blocks::Span<blocks::GpuForceRecord>{list.data(), index};
        // The place of an earlier node, from 1 on; 0: there is none.
        const auto place = [&](const Id& id) {
            const auto* found = std::find_if(before.begin(), before.end(), [&](const auto& other) { return other.id == id; });
            return found == before.end() ? 0u : static_cast<std::uint32_t>(found - before.begin() + 1);
        };
        if (place(force.id) != 0) return in.fail(at + ".id", "invalid or duplicate force node id");
        auto& node = out[index];
        node = Node{};
        node.kind = static_cast<std::uint32_t>(force.kind);
        node.inputA = place(force.inputA);
        node.inputB = place(force.inputB);
        if (isId(force.inputA) && node.inputA == 0) return in.fail(at + ".inputA", "must name an earlier force node");
        if (isId(force.inputB) && node.inputB == 0) return in.fail(at + ".inputB", "must name an earlier force node");
        node.x = force.x;
        node.y = force.y;
        if constexpr (volume) node.z = force.z;
        node.strength = force.strength;
        node.frequency = force.frequency;
        node.seed = force.seed;
        node.octaves = force.octaves;
        node.roughness = force.roughness;
        node.animationSpeed = force.animationSpeed;
        node.eachPlay = force.eachPlay ? 1 : 0;
        if (volume && (force.seed > 16777215 || !within(force.octaves, 1u, 8u))) return in.fail(at, "invalid force parameters");
    }
    count = static_cast<std::uint32_t>(list.size());
    return true;
}

// pushedBy: the Field that pushes the fluid (its index in the Field table, or -1); stepOrder and inLoop: its place among the fluids
// of its effect (docs/design/fluid-fields.md section 6). The compiler writes them on the program entry.
template <typename Record, typename Settings>
auto pushedBy(const BlockReader& in, const Record& entry, const std::string& where, Settings& settings) -> bool
{
    if (!within(entry.pushedBy, -1, 255)) return in.fail(where + ".pushedBy", "must be a Field index 0..255", Result::UnsupportedBinary);
    if (entry.stepOrder >= gpu::kLbFluidSteps) return in.fail(where + ".stepOrder", "must be 0..255", Result::UnsupportedBinary);
    settings.pushedBy = entry.pushedBy;
    settings.stepOrder = entry.stepOrder;
    settings.inLoop = entry.inLoop;
    return true;
}

// fieldGrid: the coarse grid Collect Libera Fluids Fields reads (tags and the fluid's own factor and cells).
auto fieldGrid(const BlockReader& in, blocks::Rows<blocks::GpuFluidGridRecord> row, const std::string& where, const gpu::FluidFieldGrid& expected,
    const gpu::FluidFieldGrid& gpuGrid, FluidField& out) -> bool
{
    out = FluidField{};
    const auto* grid = in.row(row);
    if (!grid) return true;
    const auto tags = in.rows(grid->tags);
    if (tags.empty() || tags.size() > 64 || grid->factor != expected.factor)
        return in.fail(where, "needs 1 to 64 tags and the fluid's coarse factor and cells", Result::UnsupportedBinary);
    if (!std::equal(grid->dims.begin(), grid->dims.end(), std::begin(expected.dims)))
        return in.fail(where + ".dims", "must be the fluid's coarse cells", Result::UnsupportedBinary);
    for (const auto& item : tags)
    {
        if (!tag(in.text(item.tag))) return in.fail(where + ".tags", "a tag is 1..256 bytes", Result::UnsupportedBinary);
        out.tags.push_back(in.string(item.tag));
    }
    out.grid = expected;
    out.gpuGrid = gpuGrid;
    return true;
}

auto settings2D(const BlockReader& in, const blocks::GpuFluid2DSettingsRecord& values, const std::string& where, gpu::Fluid2DSettings& settings) -> bool
{
    settings = gpu::Fluid2DSettings{};
    settings.version = 1;
    settings.model = static_cast<std::uint32_t>(values.model);
    settings.width = values.width;
    settings.height = values.height;
    settings.pressureIterations = values.pressureIterations;
    settings.maximumSubsteps = values.maximumSubsteps;
    settings.sourceEnabled = values.sourceEnabled != 0;
    settings.sourceSetsSpeed = values.sourceSetsSpeed != 0;
    settings.domainWidth = values.domainWidth;
    settings.domainHeight = values.domainHeight;
    settings.maximumStep = values.maximumStep;
    settings.velocityDissipation = values.velocityDissipation;
    settings.densityDissipation = values.densityDissipation;
    settings.sourceX = values.sourceX;
    settings.sourceY = values.sourceY;
    settings.sourceRadius = values.sourceRadius;
    settings.sourceDensity = values.sourceDensity;
    settings.sourceVelocityX = values.sourceVelocityX;
    settings.sourceVelocityY = values.sourceVelocityY;
    settings.buoyancy = values.buoyancy;
    settings.colorR = values.colorR;
    settings.colorG = values.colorG;
    settings.colorB = values.colorB;
    settings.colorA = values.colorA;
    settings.vorticity = values.vorticity;
    settings.gravity = values.gravity;
    settings.initialWaterDepth = values.initialWaterDepth;
    settings.maximumWaterSpeed = values.maximumWaterSpeed;
    settings.fuelBurnRate = values.fuelBurnRate;
    settings.ignitionTemperature = values.ignitionTemperature;
    settings.heatYield = values.heatYield;
    settings.coolingRate = values.coolingRate;
    settings.sourceTemperature = values.sourceTemperature;
    settings.exposureCompensation = values.exposureCompensation;
    settings.fieldDepth = values.fieldDepth;
    settings.sourceRing = values.sourceRing;
    settings.drainX = values.drainX;
    settings.drainY = values.drainY;
    settings.drainRadius = values.drainRadius;
    settings.drainStrength = values.drainStrength;
    if (!forces(in, values.forces, where + ".forces", settings.forces, settings.forceCount)) return false;
    if (!gpu::validFluid2DSettings(settings)) return in.fail(where, "Fluid 2D settings are outside supported limits", Result::UnsupportedBinary);
    return true;
}

// The light on smoke and fire; without the entry it is not lit.
void light3D(const blocks::GpuFluidLightRecord& values, gpu::Fluid3DLight& light)
{
    light.source = static_cast<std::uint32_t>(values.source);
    light.coarse = values.detail == blocks::GpuLightDetail::Coarse ? 1u : 0u;
    light.directionX = values.directionX;
    light.directionY = values.directionY;
    light.directionZ = values.directionZ;
    light.colorR = values.colorR;
    light.colorG = values.colorG;
    light.colorB = values.colorB;
    light.strength = values.strength;
    light.ambientR = values.ambientR;
    light.ambientG = values.ambientG;
    light.ambientB = values.ambientB;
    light.shadowStrength = values.shadowStrength;
    light.shadowR = values.shadowR;
    light.shadowG = values.shadowG;
    light.shadowB = values.shadowB;
    light.through = values.through;
    light.smokeR = values.smokeR;
    light.smokeG = values.smokeG;
    light.smokeB = values.smokeB;
    light.fireStrength = values.fireStrength;
    light.fireReach = values.fireReach;
    light.effectLights = values.effectLights ? 1u : 0u;
}

auto settings3D(const BlockReader& in, const blocks::GpuFluid3DSettingsRecord& values, const std::string& where, gpu::Fluid3DSettings& settings) -> bool
{
    settings = gpu::Fluid3DSettings{};
    settings.version = 1;
    settings.model = static_cast<std::uint32_t>(values.model);
    if (!whole(values.width, 8, 256, settings.width) || !whole(values.height, 8, 256, settings.height) || !whole(values.depth, 8, 256, settings.depth) ||
        !whole(values.pressureIterations, 1, 128, settings.pressureIterations) || !whole(values.maximumSubsteps, 1, 64, settings.maximumSubsteps) ||
        !whole(values.marchSteps, 8, 512, settings.marchSteps))
        return in.fail(where, "needs 8..256 cells an axis, 1..128 pressure iterations, 1..64 substeps and 8..512 march steps", Result::UnsupportedBinary);
    settings.sourceEnabled = values.sourceEnabled != 0;
    settings.sourceSetsSpeed = values.sourceSetsSpeed != 0;
    settings.exposureCompensation = values.exposureCompensation;
    settings.sourceSeconds = values.sourceSeconds;
    settings.domainWidth = values.domainWidth;
    settings.domainHeight = values.domainHeight;
    settings.domainDepth = values.domainDepth;
    settings.maximumStep = values.maximumStep;
    settings.velocityDissipation = values.velocityDissipation;
    settings.densityDissipation = values.densityDissipation;
    settings.buoyancy = values.buoyancy;
    settings.vorticity = values.vorticity;
    settings.sourceX = values.sourceX;
    settings.sourceY = values.sourceY;
    settings.sourceZ = values.sourceZ;
    settings.sourceRadius = values.sourceRadius;
    settings.sourceAmount = values.sourceAmount;
    settings.sourceVelocityX = values.sourceVelocityX;
    settings.sourceVelocityY = values.sourceVelocityY;
    settings.sourceVelocityZ = values.sourceVelocityZ;
    settings.fuelBurnRate = values.fuelBurnRate;
    settings.ignitionTemperature = values.ignitionTemperature;
    settings.heatYield = values.heatYield;
    settings.coolingRate = values.coolingRate;
    settings.sourceTemperature = values.sourceTemperature;
    settings.gravity = values.gravity;
    settings.initialWaterLevel = values.initialWaterLevel;
    settings.maximumWaterSpeed = values.maximumWaterSpeed;
    settings.colorR = values.colorR;
    settings.colorG = values.colorG;
    settings.colorB = values.colorB;
    settings.colorA = values.colorA;
    settings.absorption = values.absorption;
    settings.emission = values.emission;
    settings.foam = values.foam;
    settings.publishThreshold = values.publishThreshold;
    settings.fillAmount = values.fillAmount;
    settings.fillErosion = values.fillErosion;
    settings.fillErosionSize = values.fillErosionSize;
    settings.still = values.still != 0 ? 1 : 0;
    if (const auto* light = in.row(values.light)) light3D(*light, settings.light);
    if (!forces(in, values.forces, where + ".forces", settings.forces, settings.forceCount)) return false;
    if (!gpu::validFluid3DSettings(settings)) return in.fail(where, "Fluid 3D settings are outside supported limits", Result::UnsupportedBinary);
    return true;
}

// surfaceEvents: { set, points, amount, fromSpeed, foam } for each Point Set that the water fills (#399).
auto surfaceEvents(const BlockReader& in, blocks::Rows<blocks::GpuSurfaceEventsRecord> rows, const std::string& where, const gpu::Fluid3DSettings& settings,
    std::vector<SurfaceEvents>& out) -> bool
{
    out.clear();
    const auto list = in.rows(rows);
    if (list.size() > kLbMaxPointSetPublishes) return in.fail(where, "1 to 8 Point Sets");
    for (auto index = std::size_t{}; index < list.size(); ++index)
    {
        const auto& item = list[index];
        const auto at = path(where, index);
        if (item.set > 63 || !within(item.points, 1u, gpu_point_set::kLbMaxPoints))
            return in.fail(at, "needs a set below 64, points, amount and fromSpeed");
        auto row = SurfaceEvents{};
        row.events.amount = item.amount;
        row.events.fromSpeed = item.fromSpeed;
        row.events.foam = item.foam != 0 ? 1 : 0;
        row.events.set = row.publish.set = item.set;
        if (!gpu::validFluid3DEvents(settings, row.events)) return in.fail(at, "needs water, and an amount and a fromSpeed within their limits");
        if (item.points != gpu::fluid3DEventPoints(settings)) return in.fail(at, "a water gives one point for each block of 4 x 4 x 4 cells");
        for (const auto& other : out)
            if (other.publish.set == row.publish.set) return in.fail(at, "publishes a Point Set twice");
        row.publish.points = row.publish.slots = item.points;
        row.publish.regionWords = static_cast<std::uint32_t>(gpu_point_set::regionWords(row.publish.points, 0));
        row.publish.scratchWords = static_cast<std::uint32_t>(gpu_point_set::scratchWords(row.publish.slots, 0));
        out.push_back(row);
    }
    return true;
}

} // namespace gpu_payload_fluid_detail
using namespace gpu_payload_fluid_detail;

auto fluid2D(const BlockReader& in, const blocks::GpuFluid2DRecord& entry, const std::string& where, Fluid2D& out) -> bool
{
    out.nodeId = entry.nodeId;
    out.automaticPlane = entry.automaticPlane != 0;
    if (!settings2D(in, *in.row(entry.settings), where + ".settings", out.settings) || !pushedBy(in, entry, where, out.settings) ||
        !fieldGrid(in, entry.fieldGrid, where + ".fieldGrid", gpu::kLbFluid2DFieldGrid(out.settings),
            gpu::kLbFluid2DFieldGrid(out.settings, gpu::kLbFluidFieldGpuLimit), out.field))
        return false;
    out.texture = in.string(entry.texture);
    if ((out.settings.model == 4) != !out.texture.empty() || (out.settings.model == 4 && (out.automaticPlane || out.settings.pushedBy >= 0)))
        return in.fail(where + ".texture", "a Flow Map, and nothing else, needs a texture; it is not drawn or pushed");
    // The model's own built-in material.
    const auto* expected = out.settings.model == 3 ? "builtin:fluid-fire"
        : out.settings.model == 1 || out.settings.model == 2 ? "builtin:fluid-water" : "builtin:fluid-alpha";
    const auto& look = *in.row(entry.look);
    out.material = in.string(look.material);
    if (out.material != expected) return in.fail(where + ".renderer.material", std::string("expected ") + expected, Result::UnsupportedBinary);
    out.sizeScale = look.sizeScale;
    if (out.sizeScale <= 0 || out.sizeScale > 10000) return in.fail(where + ".renderer.sizeScale", "must be in (0, 10000]", Result::UnsupportedBinary);
    return true;
}

// filledBy: the Field that gives a smoke its shape (docs/design/fluid-fill.md). One that stands still makes no step, so it has nothing for the readers
// of a fluid, which ask in every frame: they read that Field.
auto filledBy(const BlockReader& in, const blocks::GpuFluid3DRecord& entry, const std::string& where, gpu::Fluid3DSettings& settings) -> bool
{
    if (!within(entry.filledBy, -1, 255)) return in.fail(where + ".filledBy", "must be a Field index 0..255", Result::UnsupportedBinary);
    if (entry.filledBy >= 0 && settings.model != 0) return in.fail(where + ".filledBy", "only smoke takes the shape of a Field", Result::UnsupportedBinary);
    if (settings.still != 0 && (in.row(entry.fieldSource) || in.row(entry.fieldGrid)))
        return in.fail(where + ".settings.still", "a fluid that stands still is no Field", Result::UnsupportedBinary);
    settings.filledBy = entry.filledBy;
    return true;
}

auto fluid3D(const BlockReader& in, const blocks::GpuFluid3DRecord& entry, const std::string& where, Fluid3D& out) -> bool
{
    out.nodeId = entry.nodeId;
    return settings3D(in, *in.row(entry.settings), where + ".settings", out.settings) && pushedBy(in, entry, where, out.settings) &&
        filledBy(in, entry, where, out.settings) &&
        surfaceEvents(in, entry.surfaceEvents, where + ".surfaceEvents", out.settings, out.surfaceEvents) &&
        fieldSource(in, entry.fieldSource, where + ".fieldSource", out.fieldSource) &&
        fieldGrid(in, entry.fieldGrid, where + ".fieldGrid", gpu::kLbFluid3DFieldGrid(out.settings),
            gpu::kLbFluid3DFieldGrid(out.settings, gpu::kLbFluidFieldGpuLimit), out.field);
}

} // namespace liberafx::gpu_payload::detail
