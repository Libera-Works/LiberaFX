#pragma once

// The ribbon adapter's definition (what a Ribbon draw reads from the payload), its inputs and Trail history.
// The Geometry that builds strips from it is in LbRibbonAdapter.h.

#include "liberafx/engine/PointSets/LbPointSet.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbRibbonUv.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace liberafx::ribbon_adapter {

using Id = std::array<std::uint8_t, 16>;

// The drawing camera in the ribbon's coordinate system (#124). Camera-facing strips turn toward position under a
// perspective camera and along back (the unit direction toward the viewer, -Forward) under an orthographic one.
// projection is the effect-space RenderProjection the ribbon's Render Graph reads.
struct Camera {
    float position[3]{};
    float back[3]{0, 0, 1};
    double projection[4]{kLbDefaultRenderProjection[0], kLbDefaultRenderProjection[1], kLbDefaultRenderProjection[2],
        kLbDefaultRenderProjection[3]};
    auto orthographic() const noexcept -> bool { return projection[0] == 1; }
};

// A perspective camera at a position (the default projection).
inline auto cameraAt(float x, float y, float z) -> Camera
{
    auto camera = Camera{};
    camera.position[0] = x;
    camera.position[1] = y;
    camera.position[2] = z;
    return camera;
}

struct Input {
    std::string id;
    Id source{};
    std::array<double, 4> defaults{};
    std::uint32_t width = 0, component = 0;
    bool connected = false;
};

inline constexpr std::uint32_t kLbMaterialValueFloats = sizeof(LiberaParticleMaterialValues) / sizeof(float);

struct Definition {
    Id source{};
    std::vector<Input> inputs;
    std::vector<LiberaRibbonPoint> points;
    std::uint32_t capacity = 0;
    double maxAge = 0;
    // #149 history: the tail is cut to maxLength (0 off); the newest point follows the source until it is
    // minDistance from the point before it (0 off).
    double maxLength = 0, minDistance = 0;
    LiberaRibbonOptions options{};
    bool history = false;
    bool crossRibbon = false;
    // #186 Loop: every strip this ribbon draws is closed (LIBERA_RIBBON_STRIP_CLOSED), on top of the strips a topology
    // already marks closed. Strips of fewer than three distinct points stay open.
    bool loop = false;
    // Particle source (W3-2): source is the CPU particle system; the topology
    // rule turns its live particles into strips (libera_ribbon_topology_*).
    bool particles = false;
    // #183 a Point Set topology (sourceKind "pointSet", field = kLbPointSetTopologySource + set): the rule runs on the
    // set's points as they are (in the set's space) and only when they change; the Draw Matrix (drawRows x
    // sourceDrawRows) then moves the finished strips every update.
    bool pointSet = false;
    // #193: the topology links Constraints of the source: its strips end at the links they broke (ReadBrokenLinks). Which
    // ones: CpuParticleWorld::readBrokenLinks; 0 none.
    std::uint32_t tear = 0;
    LiberaRibbonTopologyDesc topology{};
    // #479 Surface Edges: the Point Set (its index in the scope) whose edges join the points (ReadSurface); -1 for other rules.
    std::int32_t surface = -1;
    // What libera_ribbon_topology_create takes: the rule, told of this ribbon's Loop (#409: added points round the join).
    auto topologyDesc() const noexcept -> LiberaRibbonTopologyDesc
    {
        auto desc = topology;
        desc.loop = loop ? 1u : 0u;
        return desc;
    }
    // Custom rule: the rule graph (LFTP bytes, decoded from the payload's base64 "program").
    std::vector<std::uint8_t> program;
    // Field topology (W4): >= 0 reads what this Field (index in the effect's
    // Field table) captured instead of a particle system (engines call
    // SpawnableHost::cpuFieldRead); source is then only an identity.
    std::int32_t field = -1;
    // Render Graph: each list / history point, or each strip point of a particle / Field / Point Set topology
    // (#127), is evaluated as a particle (position, size = (width, width), color) and its position, size.x and
    // color outputs replace the point; a nonzero normal output twists the ribbon there (its surface normal), and a nonzero
    // widthDirection is the line its two edges lie on (#494).
    // List / history points are evaluated in the ribbon's own space with the Draw Matrix rows (drawRows) as
    // context; topology strip points are already in effect world (identity context).
    std::shared_ptr<const RenderGraphProgram> renderGraph;
    std::array<Id, 4> drawRows{};
    bool hasDrawRows = false;
    // #92 particle / Field topologies: positions are placed before the rule runs, so strips, distances and Trail
    // history are in effect world. #286: one Draw Matrix per point, the drawer's: a Direct Draw's card uses its own
    // (drawRows) on the producer's simulation positions; a particle's own card uses the producer CPU system's Draw
    // Matrix (sourceDrawRows). Never both (the description reader rejects it).
    std::array<Id, 4> sourceDrawRows{};
    bool hasSourceDrawRows = false;
    // #341 (docs/design/ribbon-materials.md): the Procedural Material reads values of the particles the strip joins
    // (Normalized Age, Age, Life, Random, Custom or a linked parameter). materialSlots: the particle Custom slot of each
    // custom lane when the links moved them (16 or more; the ones past 16 are the table's extra floats), else empty.
    bool particleValues = false;
    std::vector<std::int32_t> materialSlots;
    // #494: the particle Custom slots that the Render Graph reads, ascending (loadRenderGraph). Only a ribbon of a CPU particle
    // system has any.
    std::vector<std::uint32_t> graphSlots;
    auto extraValues() const noexcept -> std::uint32_t
    {
        return materialSlots.size() > 16 ? static_cast<std::uint32_t>(materialSlots.size() - 16) : 0u;
    }
    // What the material takes of a particle's row, at its start: a LiberaParticleMaterialValues and the extra floats.
    auto materialFloats() const noexcept -> std::uint32_t { return particleValues ? kLbMaterialValueFloats + extraValues() : 0u; }
    // Where the graphSlots are in the row: behind the material's floats, and never in the first four, as the topology does not
    // mix lane 3 (Particle Random) between two particles.
    auto graphOffset() const noexcept -> std::uint32_t { return particleValues ? materialFloats() : 4u; }
    // Floats of one particle's row; 0 when nothing reads the particles' values.
    auto valueFloats() const noexcept -> std::uint32_t
    {
        return graphSlots.empty() ? materialFloats() : graphOffset() + static_cast<std::uint32_t>(graphSlots.size());
    }
};

// #479: the rules that join points two by two, each link a strip of its own with its own random value.
constexpr auto joinsPairs(std::uint32_t rule) noexcept -> bool
{
    return rule == LIBERA_RIBBON_TOPOLOGY_SPATIAL || rule == LIBERA_RIBBON_TOPOLOGY_SHORTEST_PATH ||
        rule == LIBERA_RIBBON_TOPOLOGY_PROPAGATION || rule == LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES;
}

inline auto decodeBase64(const std::string& text, std::vector<std::uint8_t>& out) -> bool;

// Loads the payload's base64 "renderGraph" (empty text: none). A ribbon Render Graph declares
// position (3), size (2) and color (4), optionally normal (3, #127) and widthDirection (3, #494). Custom attributes (#494) are read only where the points are
// a CPU particle system's: a list, a Field and a Point Set have none. False: `reason` says why (#517).
inline auto loadRenderGraph(const std::string& base64, Definition& definition, const char** reason = nullptr) -> bool
{
    const auto fail = [reason](const char* text) {
        if (reason) *reason = text;
        return false;
    };
    definition.renderGraph.reset();
    definition.graphSlots.clear();
    if (base64.empty()) return true;
    auto bytes = std::vector<std::uint8_t>{};
    auto program = std::shared_ptr<const RenderGraphProgram>{};
    if (!decodeBase64(base64, bytes)) return fail("bad base64");
    if (RenderGraphProgram::load(bytes.data(), bytes.size(), program) != Result::Ok)
        return fail("this Render Graph is damaged, or another version of the converter wrote it");
    const auto ofParticles = definition.particles && !definition.pointSet && definition.field < 0;
    if (!program->customSlots().empty() && !ofParticles)
        return fail("this ribbon's Render Graph reads custom attributes, but the ribbon does not join the particles of a CPU Particle");
    const auto has = [&program](const char* id, std::uint8_t width) {
        const auto index = program->find(id);
        return index >= 0 && program->output(static_cast<std::size_t>(index))->width == width;
    };
    if (!has("position", 3) || !has("size", 2) || !has("color", 4)) return fail("a ribbon Render Graph needs position, size and color");
    for (const auto* id : {"normal", "widthDirection"})
        if (program->find(id) >= 0 && !has(id, 3)) return fail("the normal and the widthDirection of a ribbon Render Graph have three values");
    definition.graphSlots = program->customSlots();
    definition.renderGraph = std::move(program);
    return true;
}

// The supplied read callback executes on the owning engine thread.
using Read = std::function<LiberaResult(const Id&, double*, std::uint8_t&)>;
// Reads live particles of the definition's system from first (any order); written < capacity ends the read.
using ReadParticles = std::function<LiberaResult(std::uint32_t first, LiberaCpuParticleSnapshot* output,
    std::uint32_t capacity, std::uint32_t& written)>;
// #193: fills the ids of the source's broken links, two a link (SpawnableHost::cpuBrokenLinks). Asked when `tear` is not 0.
using ReadBrokenLinks = std::function<LiberaResult(std::vector<std::uint64_t>& pairs)>;
// #479: the edges of Definition::surface (SpawnableHost::cpuSurfaceEdges); the same object while they have not changed.
using ReadSurface = std::function<LiberaResult(std::shared_ptr<const point_set::SurfaceEdges>& edges)>;

// #341, #494: those particles' rows of Definition::valueFloats() floats, for the same first and capacity (then
// written is equal). A ribbon whose Render Graph has graphSlots needs it. Core's is readRibbonParticleValues (liberafx/engine/Renderer/LbRibbonParticleValues.h).
using ReadParticleValues = std::function<LiberaResult(std::uint32_t first, float* output, std::uint32_t capacity,
    std::uint32_t& written)>;

// #88 (docs/design/topology-backend.md): runs a prepared topology frame on the engine's GPU and fills the readback
// (engine-owned memory, read during the call that follows). Synchronous, on the owner thread.
using TopologyComputeRun = std::function<LiberaResult(const LiberaTopologyComputeFrame&, LiberaTopologyComputeReadback&)>;

// Where a particle topology was built: the host's choice, what the last update used and why it fell back.
struct TopologyStatus {
    std::uint32_t backend = LIBERA_TOPOLOGY_BACKEND_PARENT; // the host's LIBERA_TOPOLOGY_BACKEND_*
    bool lastOnCompute = false;
    std::uint32_t fallback = LIBERA_TOPOLOGY_FALLBACK_NONE; // of the last update (ComputeOnly only)
    std::uint64_t computeUpdates = 0, cpuUpdates = 0;
};

// Standard base64 (the payload's Custom Topology "program"); false on any invalid character or padding.
inline auto decodeBase64(const std::string& text, std::vector<std::uint8_t>& out) -> bool
{
    out.clear();
    if (text.size() % 4 != 0) return false;
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        return c == '+' ? 62 : c == '/' ? 63 : -1;
    };
    out.reserve(text.size() / 4 * 3);
    for (auto index = std::size_t{}; index < text.size(); index += 4)
    {
        int v[4]{};
        auto padding = 0;
        for (auto k = 0; k < 4; ++k)
        {
            const auto c = text[index + k];
            if (c == '=' && index + 4 == text.size() && k >= 2) { ++padding; v[k] = 0; continue; }
            if (padding || (v[k] = value(c)) < 0) return false;
        }
        const auto bits = (v[0] << 18) | (v[1] << 12) | (v[2] << 6) | v[3];
        out.push_back(static_cast<std::uint8_t>(bits >> 16));
        if (padding < 2) out.push_back(static_cast<std::uint8_t>((bits >> 8) & 0xff));
        if (padding < 1) out.push_back(static_cast<std::uint8_t>(bits & 0xff));
    }
    return true;
}

inline auto finiteFloat(double value) -> bool
{
    return std::isfinite(value) && std::abs(value) <= std::numeric_limits<float>::max();
}

inline auto input(const Definition& definition, const std::string& id) -> const Input*
{
    const auto found = std::find_if(definition.inputs.begin(), definition.inputs.end(),
        [&id](const Input& item) { return item.id == id; });
    return found == definition.inputs.end() ? nullptr : &*found;
}

inline auto validate(const Definition& definition) -> bool
{
    const auto has = [&definition](const std::string& id, std::uint32_t width) {
        const auto* item = input(definition, id);
        return item && item->width == width;
    };
    if (std::all_of(definition.source.begin(), definition.source.end(), [](auto value) { return value == 0; }) ||
        !has("width", 1) || !has("tint", 4) || definition.options.facing > 1 ||
        !liberafx::ribbon::validUvOptions(definition.options) || !finiteFloat(definition.options.upX) ||
        !finiteFloat(definition.options.upY) || !finiteFloat(definition.options.upZ))
    {
        return false;
    }
    for (auto index = std::size_t{}; index < definition.inputs.size(); ++index)
    {
        const auto& item = definition.inputs[index];
        if (item.id.empty() || item.width == 0 || item.width > 4 ||
            item.component + item.width > 4 ||
            (item.connected && std::all_of(item.source.begin(), item.source.end(),
                [](auto value) { return value == 0; })) ||
            std::count_if(definition.inputs.begin(), definition.inputs.end(),
                [&item](const Input& other) { return item.id == other.id; }) != 1)
        {
            return false;
        }
        for (auto lane = 0u; lane < item.width; ++lane)
        {
            if (!finiteFloat(item.defaults[lane]))
            {
                return false;
            }
        }
    }
    if (definition.inputs.size() > 256)
    {
        return false;
    }
    if (!definition.particles && definition.hasSourceDrawRows) return false;
    if (definition.particles)
    {
        const auto& topology = definition.topology;
        return !definition.history && definition.points.empty() && definition.capacity == 0 &&
            definition.maxAge == 0 && definition.maxLength == 0 && definition.minDistance == 0 &&
            definition.options.uvOrigin == 0 && topology.rule <= LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES &&
            (topology.rule == LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES) == (definition.surface >= 0) &&
            (topology.rule == LIBERA_RIBBON_TOPOLOGY_CUSTOM) == !definition.program.empty() &&
            topology.maxParticles >= 1 && topology.maxParticles <= LIBERA_RIBBON_TOPOLOGY_MAX_PARTICLES &&
            input(definition, "width")->defaults[0] >= 0;
    }
    if (definition.history)
    {
        return definition.points.empty() && definition.capacity >= 2 && definition.capacity <= 4096 &&
            finiteFloat(definition.maxAge) && definition.maxAge > 0 && definition.inputs.size() >= 5 &&
            std::isfinite(definition.maxLength) && definition.maxLength >= 0 && definition.maxLength <= 1e15 &&
            std::isfinite(definition.minDistance) && definition.minDistance >= 0 && definition.minDistance <= 1e6 &&
            definition.options.uvOrigin == 0 &&
            has("position", 3) && has("pointWidth", 1) && has("pointColor", 4) &&
            input(definition, "width")->defaults[0] >= 0 &&
            input(definition, "pointWidth")->defaults[0] >= 0;
    }
    if (definition.points.size() < 2 || definition.points.size() > 64 ||
        definition.capacity != 0 || definition.maxAge != 0 || definition.maxLength != 0 || definition.minDistance != 0 ||
        definition.options.uvOrigin != 0 ||
        definition.inputs.size() < 2 + std::min<std::size_t>(4, definition.points.size()) ||
        input(definition, "width")->defaults[0] < 0)
    {
        return false;
    }
    for (auto index = std::size_t{}; index < std::min<std::size_t>(4, definition.points.size()); ++index)
    {
        if (!has("position" + std::to_string(index), 3))
        {
            return false;
        }
    }
    for (auto index = std::size_t{4}; index < definition.points.size(); ++index)
    {
        if (const auto* extra = input(definition, "position" + std::to_string(index)); extra && extra->width != 3)
        {
            return false;
        }
    }
    for (const auto& p : definition.points)
    {
        if (!finiteFloat(p.x) || !finiteFloat(p.y) || !finiteFloat(p.z) ||
            !finiteFloat(p.width) || p.width < 0 || !finiteFloat(p.r) ||
            !finiteFloat(p.g) || !finiteFloat(p.b) || !finiteFloat(p.a))
        {
            return false;
        }
    }
    return true;
}

// #574: the value of a renderer's input, of the geometry or a material parameter, for every renderer: width lanes from the
// source's lane component when a source is given, and what output held (the defaults) in the lanes behind them. A value that
// a float cannot hold is NON_FINITE, a source that is too narrow INVALID_BINARY. read(source, double[4], width).
template <class ReadSource>
auto readInputValue(const std::uint8_t* source, std::uint32_t component, std::uint32_t width, const ReadSource& read,
                    std::array<double, 4>& output) -> LiberaResult
{
    if (width > 4) return LIBERA_INVALID_BINARY;
    if (source)
    {
        auto values = std::array<double, 4>{};
        auto given = std::uint8_t{};
        const auto result = read(source, values.data(), given);
        if (result != LIBERA_OK) return result;
        if (given > 4 || component > 4 || component + width > given) return LIBERA_INVALID_BINARY;
        std::copy_n(values.begin() + component, width, output.begin());
    }
    return std::all_of(output.begin(), output.begin() + width, finiteFloat) ? LIBERA_OK : LIBERA_NON_FINITE;
}

inline auto readInput(const Input& item, const Read& read, std::array<double, 4>& output) -> LiberaResult
{
    if (item.connected && !read) return LIBERA_INVALID_ARGUMENT;
    output = item.defaults;
    return readInputValue(item.connected ? item.source.data() : nullptr, item.component, item.width,
        [&](const std::uint8_t*, double* values, std::uint8_t& width) { return read(item.source, values, width); }, output);
}

inline auto readInput(const Definition& definition, const char* name, const Read& read,
                      std::array<double, 4>& output) -> LiberaResult
{
    const auto* item = input(definition, name);
    return item ? readInput(*item, read, output) : LIBERA_INVALID_BINARY;
}

// The distance between two strip points (#149 Render Particle Age along a ribbon).
inline auto pointDistance(const LiberaRibbonPoint& a, const LiberaRibbonPoint& b) -> double
{
    const auto x = static_cast<double>(a.x) - b.x, y = static_cast<double>(a.y) - b.y, z = static_cast<double>(a.z) - b.z;
    return std::sqrt(x * x + y * y + z * z);
}

inline auto sameInput(const Input& a, const Input& b) -> bool
{
    return a.id == b.id && a.source == b.source && a.defaults == b.defaults &&
        a.width == b.width && a.component == b.component && a.connected == b.connected;
}

class HistoryScope final {
    struct Entry {
        LiberaRibbonHistory history{};
        std::vector<LiberaRibbonTimedPoint> storage;
        std::array<Input, 3> inputs;
        LiberaRibbonHistoryLimits limits{};
        double sampleTime = 0;
        LiberaRibbonPoint sample{};
        bool sampled = false;
    };
    std::map<Id, Entry> entries_;
public:
    void reset() { entries_.clear(); }
    // Must be called exactly once before processing all draws in one scope update.
    void beginUpdate()
    {
        for (auto& pair : entries_)
        {
            pair.second.sampled = false;
        }
    }
    // emitted: the length the history has cut off its tail so far (#149 Tile (World) U origin).
    auto sample(const Definition& definition, double time, const LiberaRibbonPoint& point,
                std::vector<LiberaRibbonPoint>& output, std::uint32_t& count, double& emitted) -> LiberaResult
    {
        auto found = entries_.find(definition.source);
        if (found == entries_.end())
        {
            auto entry = Entry{};
            entry.storage.resize(definition.capacity);
            entry.limits = {definition.maxAge, definition.maxLength, definition.minDistance};
            entry.inputs = {*input(definition, "position"), *input(definition, "pointWidth"),
                *input(definition, "pointColor")};
            found = entries_.emplace(definition.source, std::move(entry)).first;
        }
        auto& entry = found->second;
        if (entry.storage.size() != definition.capacity || entry.limits.maxAge != definition.maxAge ||
            entry.limits.maxLength != definition.maxLength || entry.limits.minDistance != definition.minDistance ||
            !sameInput(entry.inputs[0], *input(definition, "position")) ||
            !sameInput(entry.inputs[1], *input(definition, "pointWidth")) ||
            !sameInput(entry.inputs[2], *input(definition, "pointColor")))
        {
            return LIBERA_INVALID_BINARY;
        }
        if (entry.sampled)
        {
            const auto& prior = entry.sample;
            if (entry.sampleTime != time || prior.x != point.x || prior.y != point.y ||
                prior.z != point.z || prior.width != point.width || prior.r != point.r ||
                prior.g != point.g || prior.b != point.b || prior.a != point.a)
            {
                return LIBERA_INVALID_ARGUMENT;
            }
        }
        else
        {
            const auto result = libera_ribbon_history_update(&entry.history, entry.storage.data(),
                static_cast<std::uint32_t>(entry.storage.size()), time, &entry.limits, &point);
            if (result != LIBERA_OK)
            {
                return result;
            }
            entry.sampled = true;
            entry.sampleTime = time;
            entry.sample = point;
        }
        emitted = entry.history.emitted;
        return libera_ribbon_history_copy(&entry.history, entry.storage.data(),
            static_cast<std::uint32_t>(entry.storage.size()), output.data(),
            static_cast<std::uint32_t>(output.size()), &count);
    }
};

} // namespace liberafx::ribbon_adapter
