// #139 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): a program's topology draws (GPU Ribbon Renderers with their Custom
// Topology and Ribbon Render Graph packets), World Field source and Particle Field rows.
#include "LbGpuPayloadDetail.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/Gpu/LbGpuEventSpawn.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Fields/LbParticleField.h"
#include "liberafx/engine/Renderer/LbRibbonUv.h"
#include "liberafx/renderer/Ribbon.h"

#include <algorithm>
#include <utility>

namespace liberafx::gpu_payload::detail {

namespace gpu_payload_topology_detail {

constexpr std::uint32_t kLbMaxNeighbourCapacity = 8192;  // spatial, shortest path, propagation and custom rules
constexpr std::uint32_t kLbMaxTopologyCapacity = 65536;
constexpr std::uint64_t kLbMaxTrailPoints = 2ull * 1024 * 1024; // capacity x trail points

auto topologyRule(blocks::GpuTopologyRule rule) noexcept -> TopologyRule
{
    return rule == blocks::GpuTopologyRule::SurfaceEdges ? TopologyRule::SurfaceEdges : static_cast<TopologyRule>(rule);
}

// #225: what the points hold of their particles, a lane each.
auto pointValues(const BlockReader& in, const blocks::GpuTopologyDrawRecord& entry, const std::string& where, std::uint32_t particleLayout, TopologyDraw& draw) -> bool
{
    const auto entries = in.rows(entry.pointValues);
    if (entries.size() == 0) return true;
    if (entries.size() > gpu::kLbGpuMaxPointValues || draw.publishOnly)
        return in.fail(where, "a drawn ribbon's points hold 1 to 16 particle values");
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        const auto& value = entries[index];
        if (value.slot > gpu::kLbGpuPointValueNone || value.type > 3 || !gpu::validGpuPointValue(gpu::gpuPointValue(value.slot, value.type), particleLayout))
            return in.fail(path(where, index), "expected the slot and the type of a scalar attribute, or of a word of a named one");
        draw.pointValues.push_back(gpu::gpuPointValue(value.slot, value.type));
    }
    draw.valueRows = gpu::gpuPointValueRows(draw.pointValues.size());
    return true;
}

auto topologyDraw(const BlockReader& in, const blocks::GpuTopologyDrawRecord& entry, const std::string& where, std::uint32_t capacity,
    std::uint32_t particleLayout, TopologyDraw& draw) -> bool
{
    auto& reader = in.reader;
    draw.nodeId = entry.nodeId;
    draw.rule = topologyRule(entry.rule);
    const auto real = [](float value, float minimum, float maximum, float& out) {
        out = value;
        return within(value, minimum, maximum);
    };
    draw.includeSelf = entry.includeSelf != 0;
    if (!real(entry.radius, 0, 1e15f, draw.radius) || !whole(entry.maxNeighbors, 0, 64, draw.maxNeighbors) ||
        !real(entry.maxDistance, 0, 1e15f, draw.maxDistance) || !whole(entry.metric, 0, 1, draw.metric) || !whole(entry.falloff, 0, 2, draw.falloff) ||
        !whole(entry.aggregate, 0, 3, draw.aggregate) || !whole(entry.passes, 0, 255, draw.passes) || !real(entry.blendWeight, 0, 1, draw.blendWeight) ||
        !real(entry.filterLength, 0, 1e15f, draw.filterLength) ||
        (draw.neighbours() && (draw.radius <= 0 || draw.maxNeighbors < 1 || capacity > kLbMaxNeighbourCapacity)) ||
        (draw.rule == TopologyRule::Propagation && draw.passes < 1) ||
        (draw.rule == TopologyRule::Custom && capacity > kLbMaxNeighbourCapacity))
        return reader.fail(where, "neighbour rules need a radius above 0, 1..64 neighbours, capacity up to 8192, and Propagation passes 1..255");
    if (entry.joinGroup != 0) // #524
    {
        if (!draw.neighbours() || entry.joinGroup > LIBERA_RIBBON_JOIN_SAME_GROUP || entry.joinSlot > gpu::kLbGpuPointValueNone || entry.joinType > 3 ||
            !gpu::validGpuPointValue(gpu::gpuPointValue(entry.joinSlot, entry.joinType), particleLayout))
            return reader.fail(where + ".joinGroup", "a neighbour rule joins by the slot and the type of a scalar attribute");
        draw.joinGroup = gpu::gpuJoinGroup(entry.joinGroup, entry.joinSlot, entry.joinType);
    }
    const auto vector = [](const auto& values, auto& out) {
        std::copy(values.begin(), values.end(), out.begin());
        return std::all_of(values.begin(), values.end(), [](float value) { return within(value, -3.0e38f, 3.0e38f); });
    };
    draw.cameraFacing = entry.cameraFacing != 0;
    draw.crossRibbon = entry.crossRibbon != 0;
    if (!whole(entry.subdivisions, 1, LIBERA_RIBBON_TOPOLOGY_MAX_SUBDIVISIONS, draw.subdivisions) ||
        !whole(entry.curve, 0, LIBERA_RIBBON_CURVE_LINEAR, draw.curve) || (draw.curve != 0 && draw.subdivisions == 1) ||
        !real(entry.maxAge, 0, 1e6f, draw.maxAge) || !real(entry.maxSegment, 0, 1e15f, draw.maxSegment) ||
        !real(entry.tailWidth, 0, 1e6f, draw.tailWidth) || !real(entry.tailAlpha, 0, 1, draw.tailAlpha) ||
        !real(entry.minDistance, 0, 1e6f, draw.minDistance) || !real(entry.width, 0, 1e6f, draw.width) ||
        !real(entry.sizeScale, 1e-6f, 10000, draw.sizeScale) || !real(entry.maxLength, 0, 1e15f, draw.maxLength) ||
        !real(entry.exposureCompensation, 0, 1, draw.exposureCompensation) ||
        !vector(entry.center, draw.center) || !vector(entry.tint, draw.tint) || !vector(entry.up, draw.up) ||
        !whole(entry.uvMode, 0, 4, draw.uvMode) || !vector(entry.uvParams, draw.uv) || !ribbon::validGpuUv(draw.uvMode, draw.uv.data()))
        return reader.fail(where, "invalid ribbon settings");
    draw.publishOnly = entry.publishOnly != 0;
    draw.loop = entry.loop != 0;
    draw.direct = entry.direct != 0;
    if (const auto* problem = draw::detail::viewDependenceProblem(entry.viewDependent, true, false)) // #285
        return reader.fail(where + ".viewDependent", problem);
    draw.viewDependent = entry.viewDependent;
    if (!whole(entry.links, 0, 3, draw.links)) return reader.fail(where + ".links", "expected 0, 1 (Stretch), 2 (Bend) or 3 (Tether)");
    if (!whole(entry.constraint, 0, 7, draw.constraint) || !whole(entry.group, 0, 7, draw.group))
        return reader.fail(where + ".constraint", "expected the index of a Constraint and the number of Constraints that run before");

    if (!within(entry.surface, -1, 255) || (draw.rule == TopologyRule::SurfaceEdges) != (entry.surface >= 0))
        return reader.fail(where + ".surface", "Surface Edges (and only it) names a Point Set by its index 0..255");
    if (draw.rule == TopologyRule::SurfaceEdges) draw.surfaceSet = entry.surface;

    draw.material = in.string(entry.material);
    draw.proceduralMaterial = optionalId(entry.proceduralMaterial);
    if (!resources(in, entry.materials, entry.textures, entry.inputs, where, draw.materials, draw.textures, draw.inputs)) return false;
    const auto knownMaterial = (draw.material == "builtin:default-ribbon" && !draw.proceduralMaterial && draw.materials.empty()) ||
        (draw.material == "builtin:procedural-material" && draw.proceduralMaterial && draw.materials.empty()) ||
        (draw.material == "builtin:engine-material" && !draw.proceduralMaterial && draw.materials.size() == 1 &&
            draw.materials[0].slot == 0);
    if (!knownMaterial)
        return reader.fail(where + ".material", "a GPU ribbon draws builtin:default-ribbon, a procedural material "
            "(proceduralMaterial) or exactly one engine material");
    const auto trailPoints = entry.trailPoints;
    if (draw.rule == TopologyRule::Trail)
    {
        if (trailPoints < 2 || trailPoints > 4096 || draw.maxAge <= 0 ||
            std::uint64_t{capacity} * trailPoints > kLbMaxTrailPoints)
            return reader.fail(where, "a trail needs 2..4096 points, a max age above 0 and capacity x points up to 2Mi");
        draw.trailPoints = trailPoints;
    }
    else if (draw.rule == TopologyRule::Chain && trailPoints != 0)
    {
        // The particles lie in a ring of capacity slots: only whole lines keep their places when it starts again.
        if (trailPoints < 2 || capacity % trailPoints != 0)
            return reader.fail(where + ".trailPoints", "the lines of a chain need 2 or more points each, and a capacity that is a multiple of them");
        draw.trailPoints = trailPoints;
    }
    else if (trailPoints != 0)
    {
        return reader.fail(where + ".trailPoints", "only a trail has trail points, and a chain the points of a line");
    }
    if (draw.rule != TopologyRule::Trail && draw.maxLength != 0)
        return reader.fail(where + ".maxLength", "only a trail has a max length");
    if (capacity < 1 || capacity > kLbMaxTopologyCapacity) return reader.fail(where, "topology draws need a capacity of 1..65536");
    if (draw.subdivisions > 1)
    {
        const auto loop = std::exchange(draw.loop, false);
        const auto points = draw.pointCapacity(capacity);
        draw.loop = loop;
        if (points > kLbMaxInterpolatedPoints || draw.links != 0)
            return reader.fail(where + ".subdivisions", "Interpolate makes at most 1,048,576 points of a ribbon and none for a Constraint's links");
    }
    const auto* custom = in.row(entry.custom);
    if ((draw.rule == TopologyRule::Custom) != (custom != nullptr))
        return reader.fail(where, "a Custom Topology (and only it) carries its compiled rule graph");
    if (custom && !customTopology(in, *custom, where + ".custom", draw.custom.emplace())) return false;
    if (!pointValues(in, entry, where + ".pointValues", particleLayout, draw)) return false;
    if (const auto* graph = in.row(entry.renderGraph);
        graph && !renderProgram(reader, graphSource(in, *graph), where + ".renderGraph", RendererKind::Sprite, true, draw.renderGraph.emplace(),
            static_cast<std::uint32_t>(draw.pointValues.size())))
        return false;
    const auto& matrix = entry.drawMatrixRowNodeIds;
    if (const auto given = std::count_if(matrix.begin(), matrix.end(), isId); given == 4)
        draw.drawMatrix = MatrixRows{matrix[0], matrix[1], matrix[2], matrix[3]};
    else if (given != 0)
        return reader.fail(where + ".drawMatrixRowNodeIds", "expected four row node ids");
    if (isId(entry.lookNodeIds[0]) != isId(entry.lookNodeIds[1])) return reader.fail(where + ".lookNodeIds", "expected a node for Width and one for Tint");
    if (isId(entry.lookNodeIds[0])) draw.look = entry.lookNodeIds;
    return target(in, entry.target, where, draw.target) && bounds(in, entry.bounds, where, draw.bounds);
}

} // namespace gpu_payload_topology_detail
using namespace gpu_payload_topology_detail;

auto topologyDraws(const BlockReader& in, const blocks::GpuProgramRecord& record, const std::string& where, std::uint32_t capacity,
    std::uint32_t particleLayout, std::vector<TopologyDraw>& out) -> bool
{
    out.clear();
    const auto entries = in.rows(record.topologyDraws);
    if (entries.size() > kLbMaxTopologyDraws) return in.fail(where, "at most 8 topology draws");
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        auto draw = TopologyDraw{};
        if (!topologyDraw(in, entries[index], path(where, index), capacity, particleLayout, draw)) return false;
        for (const auto& other : out)
            if (other.nodeId == draw.nodeId) return in.fail(path(where, index), "duplicate topology draw");
        out.push_back(std::move(draw));
    }
    return true;
}

// #140 pointSetPublishes: { set, topology (-1: the particles), points, primitives }. The capacities must be what the
// source can produce, capped at the region limits, so Core's reservation and the engine's snapshot agree.
auto pointSetPublishes(const BlockReader& in, const blocks::GpuProgramRecord& record, const std::string& where, std::uint32_t capacity,
    const std::vector<TopologyDraw>& draws, std::vector<PointSetPublish>& out) -> bool
{
    out.clear();
    auto& reader = in.reader;
    const auto entries = in.rows(record.pointSetPublishes);
    if (entries.size() > kLbMaxPointSetPublishes) return reader.fail(where, "at most 8 Point Sets");
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        const auto topology = entry.topology;
        const auto events = entry.events, names = entry.names;
        if (entry.set > 63 || !within(topology, -1, static_cast<std::int32_t>(kLbMaxTopologyDraws) - 1) ||
            !within(entry.points, 1u, gpu_point_set::kLbMaxPoints) || entry.primitives > gpu_point_set::kLbMaxPrimitives)
            return reader.fail(path(where, index), "needs a set below 64, a topology draw or -1, and 1..65536 points");
        if (events > gpu_point_set::kLbEventLinks || (events != 0 && topology >= 0))
            return reader.fail(path(where, index), "events are 1 (deaths), 2 (Emit Event), 3 or 4 (broken links), of the particles");
        // #347 values: the attribute slots of the particles that the region stores. Only Velocity is known.
        const auto values = in.rows(entry.values);
        const auto links = events == gpu_point_set::kLbEventLinks;
        if (!values.empty() && (topology >= 0 || links || values.size() != 1 || values[0].slot != gpu_point_set::kLbValueVelocity))
            return reader.fail(path(where, index), "values are [1] (Velocity), of the particles or their events");
        // #347 names: the mask of the Emit Event names that the set reads (none: all of them).
        if (names != 0 && ((events & 2) == 0 || names > 254))
            return reader.fail(path(where, index), "names are a mask of 1..254 with the events 2 or 3");
        auto row = PointSetPublish{};
        row.set = entry.set;
        row.points = entry.points;
        row.primitives = entry.primitives;
        row.events = events | names << gpu_point_set::kLbPublishNames | (values.empty() ? 0u : gpu_point_set::kLbPublishVelocity);
        if (topology < 0)
        {
            // #175: Event Points walk 2 x capacity copies (Emit Event, then deaths) into the same region; #193 broken links
            // 10 x capacity (the eight links a particle are the last of them).
            row.slots = capacity * gpu_point_set::publishCopies(row.events);
            if (row.points != (links ? std::min(capacity * 8, gpu_point_set::kLbMaxBrokenLinks) : std::min(capacity, gpu_point_set::kLbMaxPoints)) ||
                row.primitives != 0)
                return reader.fail(path(where, index), "particles publish min(capacity, 65536) points, broken links min(8 x capacity, 4096), and no primitives");
        }
        else
        {
            if (static_cast<std::size_t>(topology) >= draws.size() || !draws[static_cast<std::size_t>(topology)].publishOnly)
                return reader.fail(path(where, index), "names a topology draw that is not publish-only");
            row.topology = static_cast<std::uint32_t>(topology);
            row.slots = draws[row.topology].pointCapacity(capacity);
            const auto kept = std::min(row.slots, gpu_point_set::kLbMaxPoints);
            if (row.points != kept || row.primitives != std::min(row.slots, gpu_point_set::kLbMaxPrimitives))
                return reader.fail(path(where, index), "a topology publishes min(point capacity, 65536) points and segments");
        }
        for (const auto& other : out)
            if (other.set == row.set) return reader.fail(path(where, index), "publishes a Point Set twice");
        row.regionWords = static_cast<std::uint32_t>(gpu_point_set::regionWords(row.points, row.primitives, gpu_point_set::publishColumns(row.events)));
        row.scratchWords = static_cast<std::uint32_t>(gpu_point_set::scratchWords(row.slots, row.topology == kLbNoTopologyDraw ? 0u : row.slots));
        out.push_back(row);
    }
    for (const auto& draw : draws)
        if (draw.publishOnly && draw.links == 0 && std::none_of(out.begin(), out.end(), [&](const PointSetPublish& row) { return row.topology == static_cast<std::uint32_t>(&draw - draws.data()); }))
            return reader.fail(where, "a publish-only topology draw needs a pointSetPublishes entry");
    return true;
}

auto recordsEvents(Reader& reader, const std::string& where, const Program& program) -> bool
{
    const auto wanted = std::any_of(program.pointSetPublishes.begin(), program.pointSetPublishes.end(),
        [](const PointSetPublish& row) { return (row.events & 3) != 0; });
    for (const auto& kernel : program.kernels)
    {
        const auto& packet = kernel.packet;
        const auto flag = packet.size() >= 60 ? std::uint32_t{packet[56]} | std::uint32_t{packet[57]} << 8 |
                                                    std::uint32_t{packet[58]} << 16 | std::uint32_t{packet[59]} << 24 : 0u;
        if (((flag & 1u) != 0) != wanted)
            return reader.fail(where + ".registerKernels", "the packets record events only for Event Points (pointSetPublishes events)");
    }
    return true;
}

// #212 eventSpawn: { set, perEvent }. The scope checks that the set is a GPU Event Points set (readGpuPayload).
auto eventSpawn(const BlockReader& in, const blocks::GpuProgramRecord& record, const std::string& where, Program& program) -> bool
{
    program.eventSpawn.reset();
    const auto* entry = in.row(record.eventSpawn);
    if (!entry) return true;
    if (entry->set > 63 || !within(entry->perEvent, 1u, std::uint32_t{gpu::event_spawn::kLbEventSpawnMaxPerEvent}))
        return in.fail(where, "needs a set below 64 and 1..1024 children per event");
    if (!program.constraints.empty()) return in.fail(where, "GPU constraints count births on the host: no event spawn with constraints");
    program.eventSpawn = EventSpawn{entry->set, entry->perEvent};
    return true;
}

auto fieldSource(const BlockReader& in, blocks::Rows<blocks::GpuFieldSourceRecord> row, const std::string& where, std::optional<FieldSource>& out) -> bool
{
    out.reset();
    const auto* source = in.row(row);
    if (!source) return true;
    auto result = FieldSource{};
    result.cell = source->cell;
    const auto tags = in.rows(source->tags);
    if (tags.empty() || tags.size() > 64 || !within(result.cell, 1e-3, 1e4) || source->slots != kLbFieldSourceSlots)
        return in.fail(where, "needs 1 to 64 tags, a cell of 0.001 to 10000 and 1024 slots");
    for (const auto& item : tags)
    {
        if (!tag(in.text(item.tag))) return in.fail(where + ".tags", "a tag is 1..256 bytes");
        result.tags.push_back(in.string(item.tag));
    }
    out = std::move(result);
    return true;
}

auto particleFields(const BlockReader& in, const blocks::GpuProgramRecord& record, const std::string& where, std::uint32_t particleLayout,
    std::vector<ParticleField>& out) -> bool
{
    out.clear();
    const auto entries = in.rows(record.particleFields);
    if (entries.size() > kLbMaxParticleFields) return in.fail(where, "at most 256 Particle Fields");
    for (auto index = std::size_t{}; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        auto row = ParticleField{};
        row.field = entry.field;
        row.channel = entry.channel;
        row.cell = entry.cell;
        auto valid = entry.field <= 255 && entry.channel <= 2 && within(entry.cell, 1e-3, 1e3);
        auto total = std::uint64_t{1};
        for (auto axis = 0u; axis < 3u; ++axis)
        {
            row.boxMin[axis] = entry.boxMin[axis];
            row.dims[axis] = entry.dims[axis];
            valid = valid && within(entry.dims[axis], 1u, std::uint32_t{particle_field::kLbMaxAxisCells});
            total *= valid ? entry.dims[axis] : 1u;
        }
        valid = valid && total <= particle_field::kLbMaxCells;
        if (row.channel == 2)
        {
            row.customOffset = entry.customOffset;
            row.customWidth = entry.customWidth;
            valid = valid && within(entry.customWidth, 1u, 3u) && gpu::validGpuNamedWord(entry.customOffset, entry.customWidth, particleLayout);
        }
        if (!valid)
        {
            out.clear();
            return in.fail(path(where, index), "needs a row below 256, a finite box minimum, a cell of 0.001 to 1000, 1 to 64 "
                "cells an axis (at most 32768), channel 0 to 2 and the words of a named attribute");
        }
        out.push_back(row);
    }
    return true;
}

} // namespace liberafx::gpu_payload::detail
