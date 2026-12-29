// #139 GPU payloads (liberafx/engine/Gpu/LbGpuPayload.h): a program's topology draws (GPU Ribbon Renderers with their Custom
// Topology and Ribbon Render Graph packets), World Field source and Particle Field rows.
#include "../Renderer/LbDrawDescriptionDetail.h"
#include "LbGpuPayloadDetail.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "liberafx/engine/Gpu/LbGpuEventSpawn.h"
#include "liberafx/engine/Gpu/LbGpuParticleLayout.h"
#include "liberafx/engine/Fields/LbParticleField.h"
#include "liberafx/engine/Renderer/LbRibbonUv.h"
#include "liberafx/renderer/Ribbon.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace liberafx::gpu_payload::detail {

namespace gpu_payload_topology_detail {

constexpr std::uint32_t kLbMaxNeighbourCapacity = 8192;  // spatial, shortest path, propagation and custom rules
constexpr std::uint32_t kLbMaxTopologyCapacity = 65536;
constexpr std::uint64_t kLbMaxTrailPoints = 2ull * 1024 * 1024; // capacity x trail points

auto in(double value, double minimum, double maximum) noexcept -> bool
{
    return std::isfinite(value) && value >= minimum && value <= maximum;
}

// #225 pointValues: [{ slot, type }], a lane each.
auto pointValues(Reader& reader, const json::Value& entries, const std::string& where, std::uint32_t customStride, TopologyDraw& draw) -> bool
{
    if (entries.isNull()) return true;
    if (!entries.isArray() || entries.size() < 1 || entries.size() > gpu::kLbGpuMaxPointValues || draw.publishOnly)
        return reader.fail(where, "a drawn ribbon's points hold 1 to 16 particle values");
    for (auto index = 0u; index < entries.size(); ++index)
    {
        const auto& entry = entries.at(index);
        auto slot = std::int64_t{}, type = std::int64_t{};
        if (!entry.isObject() || !reader.whole(entry["slot"], 0, gpu::kLbGpuPointValueNone, slot) || !reader.whole(entry["type"], 0, 3, type) ||
            !gpu::validGpuPointValue(gpu::gpuPointValue(static_cast<std::uint32_t>(slot), static_cast<std::uint32_t>(type)), customStride))
            return reader.fail(path(where, index), "expected the slot and the type of a scalar attribute, or of a word of a named one");
        draw.pointValues.push_back(gpu::gpuPointValue(static_cast<std::uint32_t>(slot), static_cast<std::uint32_t>(type)));
    }
    draw.valueRows = gpu::gpuPointValueRows(draw.pointValues.size());
    return true;
}

auto topologyDraw(Reader& reader, const json::Value& entry, const std::string& where, std::uint32_t capacity,
    std::uint32_t customStride, TopologyDraw& draw) -> bool
{
    if (!entry.isObject() || !nodeId(entry["nodeId"], draw.nodeId)) return reader.fail(where + ".nodeId", "expected a node id");
    static const char* const rules[] = {"chain", "trail", "radial", "spatial", "shortestPath", "propagation", "sequential", "custom", nullptr, "surfaceEdges"};
    auto known = false;
    for (auto rule = 0u; rule < std::size(rules); ++rule)
    {
        if (rules[rule] && entry["rule"].string() == rules[rule])
        {
            draw.rule = static_cast<TopologyRule>(rule);
            known = true;
        }
    }
    if (!known) return reader.fail(where + ".rule", "unknown topology rule");
    const auto number = [&](const char* name) { return entry[name].isNumber() ? entry[name].number() : std::nan(""); };
    const auto whole = [&](const char* name, double maximum, std::uint32_t& out) {
        const auto value = number(name);
        if (!in(value, 0, maximum) || value != std::floor(value)) return false;
        out = static_cast<std::uint32_t>(value);
        return true;
    };
    const auto real = [&](const char* name, double minimum, double maximum, float& out) {
        const auto value = number(name);
        out = static_cast<float>(value);
        return in(value, minimum, maximum);
    };
    const auto flag = [&](const char* name, bool& out) {
        out = entry[name].boolean();
        return entry[name].isBool();
    };
    const auto vector = [&](const char* name, float* out, std::size_t width) {
        const auto& items = entry[name];
        if (!items.isArray() || items.size() != width) return false;
        for (auto lane = 0u; lane < width; ++lane)
        {
            const auto& item = items.at(lane);
            if (!item.isNumber() || !in(item.number(), -3.0e38, 3.0e38)) return false;
            out[lane] = static_cast<float>(item.number());
        }
        return true;
    };
    if (!real("radius", 0, 1e15, draw.radius) || !whole("maxNeighbors", 64, draw.maxNeighbors) ||
        !real("maxDistance", 0, 1e15, draw.maxDistance) || !whole("metric", 1, draw.metric) || !whole("falloff", 2, draw.falloff) ||
        !whole("aggregate", 3, draw.aggregate) || !whole("passes", 255, draw.passes) || !real("blendWeight", 0, 1, draw.blendWeight) ||
        !flag("includeSelf", draw.includeSelf) || !real("filterLength", 0, 1e15, draw.filterLength) ||
        (draw.neighbours() && (draw.radius <= 0 || draw.maxNeighbors < 1 || capacity > kLbMaxNeighbourCapacity)) ||
        ((draw.rule == TopologyRule::ShortestPath || draw.rule == TopologyRule::Propagation) && draw.passes < 1) ||
        (draw.rule == TopologyRule::Custom && capacity > kLbMaxNeighbourCapacity))
        return reader.fail(where, "neighbour rules need a radius above 0, 1..64 neighbours, capacity up to 8192 and passes 1..255");
    if (!whole("subdivisions", LIBERA_RIBBON_TOPOLOGY_MAX_SUBDIVISIONS, draw.subdivisions) || draw.subdivisions < 1 ||
        (entry.has("curve") && (!whole("curve", LIBERA_RIBBON_CURVE_LINEAR, draw.curve) || (draw.curve != 0 && draw.subdivisions == 1))) || !real("maxAge", 0, 1e6, draw.maxAge) ||
        !real("maxSegment", 0, 1e15, draw.maxSegment) || !real("tailWidth", 0, 1e6, draw.tailWidth) ||
        !real("tailAlpha", 0, 1, draw.tailAlpha) || !real("minDistance", 0, 1e6, draw.minDistance) ||
        !real("width", 0, 1e6, draw.width) || !real("sizeScale", 1e-6, 10000, draw.sizeScale) ||
        (entry.has("maxLength") && !real("maxLength", 0, 1e15, draw.maxLength)) ||
        (entry.has("exposureCompensation") && !real("exposureCompensation", 0, 1, draw.exposureCompensation)) ||
        !vector("center", draw.center.data(), 3) || !vector("tint", draw.tint.data(), 4) || !vector("up", draw.up.data(), 3) ||
        !flag("cameraFacing", draw.cameraFacing) || !flag("crossRibbon", draw.crossRibbon) ||
        !whole("uvMode", 4, draw.uvMode) || !vector("uvParams", draw.uv.data(), 4) || !ribbon::validGpuUv(draw.uvMode, draw.uv.data()))
        return reader.fail(where, "invalid ribbon settings");
    if (entry.has("additive")) return reader.fail(where, "only a material decides how it blends now; export the effect again");
    if (entry.has("publishOnly") && !flag("publishOnly", draw.publishOnly)) return reader.fail(where + ".publishOnly", "expected a boolean");
    if (entry.has("loop") && !flag("loop", draw.loop)) return reader.fail(where + ".loop", "expected a boolean");
    if (entry.has("direct") && !flag("direct", draw.direct)) return reader.fail(where + ".direct", "expected a boolean");
    if (const auto* problem = draw::detail::viewDependenceBits(entry, true, draw.viewDependent)) // #285
        return reader.fail(where + ".viewDependent", problem);
    if (entry.has("links") && !whole("links", 2, draw.links)) return reader.fail(where + ".links", "expected 0, 1 (Stretch) or 2 (Bend)");
    if ((entry.has("constraint") && !whole("constraint", 7, draw.constraint)) || (entry.has("group") && !whole("group", 7, draw.group)))
        return reader.fail(where + ".constraint", "expected the index of a Constraint and the number of Constraints that run before");

    if ((draw.rule == TopologyRule::SurfaceEdges) != entry.has("surface"))
        return reader.fail(where + ".surface", "Surface Edges (and only it) names a Point Set");
    if (auto set = std::uint32_t{}; draw.rule == TopologyRule::SurfaceEdges)
    {
        if (!whole("surface", 255, set)) return reader.fail(where + ".surface", "expected the index of a Point Set");
        draw.surfaceSet = static_cast<std::int32_t>(set);
    }

    if (entry.has("texture")) return reader.fail(where + ".texture", "a ribbon takes its texture through its material");
    draw.material = std::string(entry["material"].string());
    if (!entry["material"].isString()) return reader.fail(where + ".material", "expected a material");
    if (!reader.optionalId(entry["proceduralMaterial"], where + ".proceduralMaterial", draw.proceduralMaterial) ||
        !reader.resources(entry, where, draw.materials, draw.textures, draw.inputs))
        return false;
    const auto knownMaterial = (draw.material == "builtin:default-ribbon" && !draw.proceduralMaterial && draw.materials.empty()) ||
        (draw.material == "builtin:procedural-material" && draw.proceduralMaterial && draw.materials.empty()) ||
        (draw.material == "builtin:engine-material" && !draw.proceduralMaterial && draw.materials.size() == 1 &&
            draw.materials[0].slot == 0);
    if (!knownMaterial)
        return reader.fail(where + ".material", "a GPU ribbon draws builtin:default-ribbon, a procedural material "
            "(proceduralMaterial) or exactly one engine material");
    const auto trailPoints = number("trailPoints");
    if (draw.rule == TopologyRule::Trail)
    {
        if (!in(trailPoints, 2, 4096) || trailPoints != std::floor(trailPoints) || draw.maxAge <= 0 ||
            std::uint64_t{capacity} * static_cast<std::uint64_t>(trailPoints) > kLbMaxTrailPoints)
            return reader.fail(where, "a trail needs 2..4096 points, a max age above 0 and capacity x points up to 2Mi");
        draw.trailPoints = static_cast<std::uint32_t>(trailPoints);
    }
    else if (trailPoints != 0)
    {
        return reader.fail(where + ".trailPoints", "only a trail has trail points");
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
    if ((draw.rule == TopologyRule::Custom) != entry.has("custom"))
        return reader.fail(where, "a Custom Topology (and only it) carries its compiled rule graph");
    if (draw.rule == TopologyRule::Custom)
    {
        draw.custom.emplace();
        if (!customTopology(reader, entry["custom"], where + ".custom", *draw.custom)) return false;
    }
    if (!pointValues(reader, entry["pointValues"], where + ".pointValues", customStride, draw)) return false;
    if (entry.has("renderGraph"))
    {
        draw.renderGraph.emplace();
        if (!renderProgram(reader, entry["renderGraph"], where + ".renderGraph", RendererKind::Sprite, true, *draw.renderGraph,
                static_cast<std::uint32_t>(draw.pointValues.size())))
            return false;
    }
    if (entry.has("drawMatrixRowNodeIds"))
    {
        auto ids = std::vector<Id>{};
        if (!rows(entry["drawMatrixRowNodeIds"], 4, ids)) return reader.fail(where + ".drawMatrixRowNodeIds", "expected four row node ids");
        draw.drawMatrix = MatrixRows{ids[0], ids[1], ids[2], ids[3]};
    }
    return reader.target(entry["target"], where, draw.target) && bounds(reader, entry, where, draw.bounds);
}

} // namespace gpu_payload_topology_detail
using namespace gpu_payload_topology_detail;

auto topologyDraws(Reader& reader, const json::Value& delivery, const std::string& where, std::uint32_t capacity,
    std::uint32_t customStride, std::vector<TopologyDraw>& out) -> bool
{
    out.clear();
    const auto& entries = delivery["topologyDraws"];
    if (entries.isNull()) return true;
    if (!entries.isArray() || entries.size() > kLbMaxTopologyDraws) return reader.fail(where, "at most 8 topology draws");
    for (auto index = 0u; index < entries.size(); ++index)
    {
        auto draw = TopologyDraw{};
        if (!topologyDraw(reader, entries.at(index), path(where, index), capacity, customStride, draw)) return false;
        for (const auto& other : out)
            if (other.nodeId == draw.nodeId) return reader.fail(path(where, index), "duplicate topology draw");
        out.push_back(std::move(draw));
    }
    return true;
}

// #140 pointSetPublishes: { set, topology (-1: the particles), points, primitives }. The capacities must be what the
// source can produce, capped at the region limits, so Core's reservation and the engine's snapshot agree.
auto pointSetPublishes(Reader& reader, const json::Value& delivery, const std::string& where, std::uint32_t capacity,
    const std::vector<TopologyDraw>& draws, std::vector<PointSetPublish>& out) -> bool
{
    out.clear();
    const auto& entries = delivery["pointSetPublishes"];
    if (entries.isNull()) return true;
    if (!entries.isArray() || entries.size() > kLbMaxPointSetPublishes) return reader.fail(where, "at most 8 Point Sets");
    for (auto index = 0u; index < entries.size(); ++index)
    {
        const auto& entry = entries.at(index);
        auto set = std::int64_t{}, topology = std::int64_t{}, points = std::int64_t{}, primitives = std::int64_t{}, events = std::int64_t{};
        if (!entry.isObject() || !reader.whole(entry["set"], 0, 63, set) || !reader.whole(entry["topology"], -1, kLbMaxTopologyDraws - 1, topology) ||
            !reader.whole(entry["points"], 1, gpu_point_set::kLbMaxPoints, points) ||
            !reader.whole(entry["primitives"], 0, gpu_point_set::kLbMaxPrimitives, primitives))
            return reader.fail(path(where, index), "needs a set below 64, a topology draw or -1, and 1..65536 points");
        if (!entry["events"].isNull() && (!reader.whole(entry["events"], 1, gpu_point_set::kLbEventLinks, events) || topology >= 0))
            return reader.fail(path(where, index), "events are 1 (deaths), 2 (Emit Event), 3 or 4 (broken links), of the particles");
        // #347 values: the attribute slots of the particles that the region stores. Only Velocity is known.
        const auto& values = entry["values"];
        auto value = std::int64_t{};
        const auto links = events == gpu_point_set::kLbEventLinks;
        if (!values.isNull() && (topology >= 0 || links || !values.isArray() || values.size() != 1 ||
                !reader.whole(values.at(0), gpu_point_set::kLbValueVelocity, gpu_point_set::kLbValueVelocity, value)))
            return reader.fail(path(where, index), "values are [1] (Velocity), of the particles or their events");
        // #347 names: the mask of the Emit Event names that the set reads (none: all of them).
        auto names = std::int64_t{};
        if (!entry["names"].isNull() && ((events & 2) == 0 || !reader.whole(entry["names"], 1, 254, names)))
            return reader.fail(path(where, index), "names are a mask of 1..254 with the events 2 or 3");
        auto row = PointSetPublish{};
        row.set = static_cast<std::uint32_t>(set);
        row.points = static_cast<std::uint32_t>(points);
        row.primitives = static_cast<std::uint32_t>(primitives);
        row.events = static_cast<std::uint32_t>(events) | static_cast<std::uint32_t>(names) << gpu_point_set::kLbPublishNames |
            (values.isNull() ? 0u : gpu_point_set::kLbPublishVelocity);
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
        if ((flag != 0) != wanted)
            return reader.fail(where + ".registerKernels", "the packets record events only for Event Points (pointSetPublishes events)");
    }
    return true;
}

// #212 eventSpawn: { set, perEvent }. The scope checks that the set is a GPU Event Points set (readGpuPayload).
auto eventSpawn(Reader& reader, const json::Value& delivery, const std::string& where, Program& program) -> bool
{
    program.eventSpawn.reset();
    const auto& entry = delivery["eventSpawn"];
    if (entry.isNull()) return true;
    auto set = std::int64_t{}, perEvent = std::int64_t{};
    if (!entry.isObject() || !reader.whole(entry["set"], 0, 63, set) ||
        !reader.whole(entry["perEvent"], 1, gpu::event_spawn::kLbEventSpawnMaxPerEvent, perEvent))
        return reader.fail(where, "needs a set below 64 and 1..1024 children per event");
    if (!program.constraints.empty()) return reader.fail(where, "GPU constraints count births on the host: no event spawn with constraints");
    program.eventSpawn = EventSpawn{static_cast<std::uint32_t>(set), static_cast<std::uint32_t>(perEvent)};
    return true;
}

auto fieldSource(Reader& reader, const json::Value& owner, const std::string& where, std::optional<FieldSource>& out) -> bool
{
    out.reset();
    const auto& source = owner["fieldSource"];
    if (source.isNull()) return true;
    auto result = FieldSource{};
    const auto& tags = source["tags"];
    if (!source.isObject() || !tags.isArray() || tags.size() < 1 || tags.size() > 64 || !reader.finite(source["cell"], result.cell) ||
        result.cell < 1e-3 || result.cell > 1e4 || !source["slots"].isNumber() || source["slots"].number() != kLbFieldSourceSlots)
        return reader.fail(where, "needs 1 to 64 tags, a cell of 0.001 to 10000 and 1024 slots");
    for (const auto& item : tags.items())
    {
        if (!item.isString() || !tag(item.string())) return reader.fail(where + ".tags", "a tag is 1..256 bytes");
        result.tags.emplace_back(item.string());
    }
    out = std::move(result);
    return true;
}

auto particleFields(Reader& reader, const json::Value& delivery, const std::string& where, std::uint32_t customStride,
    std::vector<ParticleField>& out) -> bool
{
    out.clear();
    const auto& entries = delivery["particleFields"];
    if (entries.isNull()) return true;
    const auto invalid = [&](std::size_t index) {
        out.clear();
        return reader.fail(path(where, index), "needs a row below 256, a finite box minimum, a cell of 0.001 to 1000, 1 to 64 "
            "cells an axis (at most 32768), channel 0 to 2 and custom lanes inside the custom data");
    };
    if (!entries.isArray() || entries.size() > kLbMaxParticleFields) return reader.fail(where, "at most 256 Particle Fields");
    for (auto index = 0u; index < entries.size(); ++index)
    {
        const auto& entry = entries.at(index);
        auto row = ParticleField{};
        auto field = std::int64_t{}, channel = std::int64_t{};
        if (!entry.isObject() || !entry["boxMin"].isArray() || entry["boxMin"].size() != 3 || !entry["dims"].isArray() ||
            entry["dims"].size() != 3 || !reader.whole(entry["field"], 0, 255, field) || !reader.finite(entry["cell"], row.cell) ||
            row.cell < 1e-3 || row.cell > 1e3 || !reader.whole(entry["channel"], 0, 2, channel))
            return invalid(index);
        row.field = static_cast<std::uint32_t>(field);
        row.channel = static_cast<std::uint32_t>(channel);
        auto total = std::uint64_t{1};
        for (auto axis = 0u; axis < 3u; ++axis)
        {
            auto cells = std::int64_t{};
            if (!reader.finite(entry["boxMin"].at(axis), row.boxMin[axis]) ||
                !reader.whole(entry["dims"].at(axis), 1, particle_field::kLbMaxAxisCells, cells))
                return invalid(index);
            row.dims[axis] = static_cast<std::uint32_t>(cells);
            total *= row.dims[axis];
        }
        if (total > particle_field::kLbMaxCells) return invalid(index);
        if (row.channel == 2)
        {
            auto offset = std::int64_t{}, width = std::int64_t{};
            if (!reader.whole(entry["customOffset"], 0, customStride, offset) || !reader.whole(entry["customWidth"], 1, 3, width) ||
                offset + width > customStride)
                return invalid(index);
            row.customOffset = static_cast<std::uint32_t>(offset);
            row.customWidth = static_cast<std::uint32_t>(width);
        }
        out.push_back(row);
    }
    return true;
}

} // namespace liberafx::gpu_payload::detail
