// #139: a Ribbon renderer entry (cpuParticles[] kind "ribbon") read into ribbon_adapter::Definition (liberafx/engine/Renderer/LbRibbonAdapter.h), the
// description the ribbon geometry and topology code already consumes. ribbon_adapter::validate has the last word on
// ranges, as before.
#include "LbDrawBlockReader.h"

#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/Renderer/LbRibbonUv.h"

#include <algorithm>
#include <utility>

namespace liberafx::draw::detail {

namespace draw_description_ribbon_detail {

static_assert(static_cast<int>(blocks::DrawTopologyRule::Chain) == LIBERA_RIBBON_TOPOLOGY_CHAIN &&
    static_cast<int>(blocks::DrawTopologyRule::SurfaceEdges) == LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES &&
    static_cast<int>(blocks::DrawRibbonUv::TileWorld) == LIBERA_RIBBON_UV_TILE_WORLD);

auto topology(const BlockReader& in, const blocks::DrawRibbonRecord& plane, const std::string& path, ribbon_adapter::Definition& out) -> bool
{
    const auto* value = in.row(plane.topology);
    const auto where = path + ".topology";
    if (!value) return in.fail(where, "a particle, Field or Point Set source needs a topology");
    auto& desc = out.topology;
    desc = {};
    desc.rule = static_cast<std::uint32_t>(value->rule);
    desc.trailPoints = value->trailPoints;
    desc.maxAge = value->maxAge;
    desc.maxSegment = value->maxSegment;
    desc.maxParticles = value->maxParticles;
    desc.tailWidth = value->tailWidth;
    desc.tailAlpha = value->tailAlpha;
    desc.minDistance = value->minDistance;
    desc.subdivisions = value->subdivisions;
    desc.curve = value->curve;
    desc.centerX = value->center[0];
    desc.centerY = value->center[1];
    desc.centerZ = value->center[2];
    desc.radius = value->radius;
    desc.maxNeighbors = value->maxNeighbors;
    desc.maxDistance = value->maxDistance;
    desc.metric = value->metric;
    desc.falloff = value->falloff;
    desc.aggregate = value->aggregate;
    desc.passes = value->passes;
    desc.blendWeight = value->blendWeight;
    desc.includeSelf = value->includeSelf;
    desc.filterLength = value->filterLength;
    desc.maxLength = value->maxLength; // #149 Trail
    desc.closed = value->closed;       // #183 Point Order
    desc.joinGroup = value->joinGroup; // #524 neighbour rules
    out.joinSlot = value->joinSlot;
    out.tear = value->tear; // #193: the strips end at the links these Constraints of the source broke
    out.surface = -1;
    if (desc.rule == LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES) // #479: the Point Set whose edges join the points
    {
        if (!within(value->surface, 0, 255)) return in.fail(where, "Surface Edges needs its Point Set");
        out.surface = value->surface;
    }
    out.program = in.bytes(value->program);
    return true;
}

} // namespace draw_description_ribbon_detail
using namespace draw_description_ribbon_detail;

auto ribbon(const BlockReader& in, const blocks::DrawRendererRecord& item, const std::string& path, Draw& draw) -> bool
{
    draw.kind = Kind::Ribbon;
    draw.nodeId = item.nodeId;
    draw.proceduralMaterial = optionalId(item.proceduralMaterial);
    auto bounds = std::optional<Bounds>{};
    if (!viewDependence(in, item, path, draw) || !target(in, item.target, path, draw.target) || !detail::bounds(in, item.bounds, path, bounds) ||
        !resources(in, item.materials, item.textures, item.inputs, path, draw.materials, draw.textures, draw.inputs) ||
        !materialCustomSlots(in, item, path, draw))
        return false;
    draw.bounds = bounds.value_or(Bounds{BoundsMode::Auto, 0.5, {}, {}});
    draw.material = in.string(item.assetPath);
    // #181, #647: a ribbon's look is its material: builtin:engine-material names its one material, builtin:procedural-material its
    // Procedural Material. The compiler gives a plain one to a ribbon without (docs/design/plain-material.md).
    if (draw.material != "builtin:procedural-material" && draw.material != "builtin:engine-material")
        return in.fail(path + ".assetPath", "a ribbon draws a procedural material or an engine material");
    if (draw.materials.size() > 1) return in.fail(path + ".materials", "a ribbon has at most one material slot");
    if (draw.material == "builtin:engine-material" && draw.materials.size() != 1)
        return in.fail(path + ".materials", "an engine-material ribbon names exactly one material");
    if (draw.material == "builtin:procedural-material" && !draw.proceduralMaterial)
        return in.fail(path + ".proceduralMaterial", "a procedural-material ribbon names its Procedural Material");

    auto definition = ribbon_adapter::Definition{};
    const auto* plane = in.row(item.ribbon);
    const auto where = path + ".ribbon";
    if (!plane) return in.fail(where, "expected an object");
    using Source = blocks::DrawRibbonSource;
    const auto source = plane->sourceKind;
    definition.source = plane->sourceNodeId;
    definition.history = source == Source::History;
    definition.pointSet = source == Source::PointSet;
    definition.particles = source == Source::Particles || source == Source::Field || definition.pointSet;
    if (source == Source::Field || definition.pointSet)
    {
        const auto index = definition.pointSet ? plane->pointSet : plane->field;
        if (!within(index, 0, 255)) return in.fail(where, "the Field or Point Set index must be 0..255");
        // #103: a Point Set source reads like a Field, past the Field indices.
        definition.field = index + (definition.pointSet ? static_cast<std::int32_t>(kLbPointSetTopologySource) : 0);
    }
    if (definition.particles && !topology(in, *plane, where, definition)) return false;
    definition.crossRibbon = plane->ribbonMode == blocks::DrawRibbonMode::Cross;
    definition.loop = plane->loop != 0; // #186: every strip is closed
    definition.capacity = plane->capacity;
    definition.maxAge = plane->maxAge;
    definition.maxLength = plane->maxLength; // #149 history limits (0 off)
    definition.minDistance = plane->minDistance;
    auto& options = definition.options;
    options.facing = static_cast<std::uint32_t>(plane->facing);
    options.uvMode = static_cast<std::uint32_t>(plane->uvMode);
    options.repeatLength = plane->repeatLength;
    options.headLength = plane->headLength;
    options.tailLength = plane->tailLength;
    options.headRatio = plane->headRatio;
    options.tailRatio = plane->tailRatio;
    options.headU = plane->headU;
    options.tailU = plane->tailU;
    options.upX = plane->up[0];
    options.upY = plane->up[1];
    options.upZ = plane->up[2];
    for (const auto& point : in.rows(plane->points))
    {
        if (point.width < 0) return in.fail(where + ".points", "each point needs position, width >= 0 and color");
        definition.points.push_back({point.position[0], point.position[1], point.position[2], point.width, point.color[0], point.color[1],
            point.color[2], point.color[3]});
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
    draw.renderGraphBytes = in.bytes(item.renderGraph);
    const char* reason = "";
    if (!ribbon_adapter::loadRenderGraph(draw.renderGraphBytes.data(), draw.renderGraphBytes.size(), definition, &reason))
        return in.fail(path + ".renderGraph", reason);
    auto sourceRows = std::optional<std::array<Id, 4>>{};
    if (!matrixRows(in, item.drawMatrix, path + ".drawMatrixRowNodeIds", draw.drawMatrix) ||
        !matrixRows(in, item.sourceDrawMatrix, path + ".sourceDrawMatrixRowNodeIds", sourceRows))
        return false;
    definition.hasDrawRows = draw.drawMatrix.has_value();
    definition.hasSourceDrawRows = sourceRows.has_value();
    if (draw.drawMatrix) definition.drawRows = *draw.drawMatrix;
    if (sourceRows) definition.sourceDrawRows = *sourceRows;
    if (definition.hasDrawRows && !definition.renderGraph && !definition.particles)
        return in.fail(path, "a Draw Matrix needs a Render Graph or a particle source");
    if (definition.hasSourceDrawRows && !definition.particles)
        return in.fail(path, "a source Draw Matrix needs a particle source");
    // #286: one Draw Matrix per point, the drawer's: a Direct Draw's card (drawRows) or the producer's (sourceDrawRows).
    if (definition.hasDrawRows && definition.hasSourceDrawRows)
        return in.fail(path, "a ribbon point takes one Draw Matrix: the drawer's");
    if (!ribbon_adapter::validate(definition)) return in.fail(path, "ribbon settings out of range");
    draw.renderGraph = definition.renderGraph;
    draw.ribbon = std::move(definition);
    return true;
}

} // namespace liberafx::draw::detail
