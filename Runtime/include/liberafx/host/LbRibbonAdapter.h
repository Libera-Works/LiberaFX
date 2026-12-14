#pragma once

#include "liberafx/LbRenderGraph.h"
#include "liberafx/LbRibbonDraw.h"
#include "liberafx/LbRibbonUv.h"
#include "liberafx/LbTopologyCompute.h"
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
    LiberaRibbonTopologyDesc topology{};
    // Custom rule: the rule graph (LFTP bytes, decoded from the payload's base64 "program").
    std::vector<std::uint8_t> program;
    // Field topology (W4): >= 0 reads what this Field (index in the effect's
    // Field table) captured instead of a particle system (engines call
    // SpawnableHost::cpuFieldRead); source is then only an identity.
    std::int32_t field = -1;
    // Render Graph: each list / history point, or each strip point of a particle / Field / Point Set topology
    // (#127), is evaluated as a particle (position, size = (width, width), color) and its position, size.x and
    // color outputs replace the point; a nonzero normal output twists the ribbon there (its surface normal).
    // List / history points are evaluated in the ribbon's own space with the Draw Matrix rows (drawRows) as
    // context; topology strip points are already in effect world (identity context).
    std::shared_ptr<const RenderGraphProgram> renderGraph;
    std::array<Id, 4> drawRows{};
    bool hasDrawRows = false;
    // #92 particle / Field topologies: the producer CPU system's Draw Matrix rows (sourceDrawRows, when
    // connected) map its simulation space to effect world; the Ribbon renderer's own Draw Matrix (drawRows,
    // when connected) applies on top. Positions go through drawRows x sourceDrawRows
    // before the rule runs, so strips, distances and Trail history are in effect world.
    std::array<Id, 4> sourceDrawRows{};
    bool hasSourceDrawRows = false;
};

inline auto decodeBase64(const std::string& text, std::vector<std::uint8_t>& out) -> bool;

// Loads the payload's base64 "renderGraph" (empty text: none). A ribbon Render Graph declares
// position (3), size (2) and color (4), optionally normal (3, #127), and reads no custom particle data.
inline auto loadRenderGraph(const std::string& base64, Definition& definition) -> bool
{
    definition.renderGraph.reset();
    if (base64.empty()) return true;
    auto bytes = std::vector<std::uint8_t>{};
    auto program = std::shared_ptr<const RenderGraphProgram>{};
    if (!decodeBase64(base64, bytes) ||
        RenderGraphProgram::load(bytes.data(), bytes.size(), program) != Result::Ok || program->customSlotCount() != 0)
        return false;
    const auto has = [&program](const char* id, std::uint8_t width) {
        const auto index = program->find(id);
        return index >= 0 && program->output(static_cast<std::size_t>(index))->width == width;
    };
    if (!has("position", 3) || !has("size", 2) || !has("color", 4) || program->find("normal") >= 0 && !has("normal", 3))
        return false;
    definition.renderGraph = std::move(program);
    return true;
}

// The supplied read callback executes on the owning engine thread.
using Read = std::function<LiberaResult(const Id&, double*, std::uint8_t&)>;
// Reads live particles of the definition's system from first (any order); written < capacity ends the read.
using ReadParticles = std::function<LiberaResult(std::uint32_t first, LiberaCpuParticleSnapshot* output,
    std::uint32_t capacity, std::uint32_t& written)>;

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
            definition.options.uvOrigin == 0 && topology.rule <= LIBERA_RIBBON_TOPOLOGY_POINT_ORDER &&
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

inline auto readInput(const Definition& definition, const char* name, const Read& read,
                      std::array<double, 4>& output) -> LiberaResult
{
    const auto* item = input(definition, name);
    if (!item)
    {
        return LIBERA_INVALID_BINARY;
    }
    output = item->defaults;
    if (item->connected)
    {
        auto values = std::array<double, 4>{};
        auto width = std::uint8_t{};
        if (!read)
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        const auto result = read(item->source, values.data(), width);
        if (result != LIBERA_OK)
        {
            return result;
        }
        if (width > 4 || item->component + item->width > width)
        {
            return LIBERA_INVALID_BINARY;
        }
        output = {};
        for (auto lane = 0u; lane < item->width; ++lane)
        {
            output[lane] = values[item->component + lane];
        }
    }
    for (auto lane = 0u; lane < item->width; ++lane)
    {
        if (!finiteFloat(output[lane]))
        {
            return LIBERA_NON_FINITE;
        }
    }
    return LIBERA_OK;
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

class Geometry final {
    struct TopologyDeleter {
        void operator()(LiberaRibbonTopology* topology) const { libera_ribbon_topology_destroy(topology); }
    };
    std::vector<LiberaRibbonPoint> points_;
    std::vector<LiberaSpriteVertex> vertices_;
    std::vector<std::uint32_t> indices_;
    LiberaRibbonCounts counts_{};
    std::unique_ptr<LiberaRibbonTopology, TopologyDeleter> topology_;
    std::vector<LiberaCpuParticleSnapshot> particles_;
    LiberaResult created_ = LIBERA_OK;
    std::unique_ptr<RenderGraphEvaluator> evaluator_;
    HostQualitySnapshot quality_{};
    std::vector<RenderParticle> renderParticles_;
    std::vector<double> renderOutputs_;
    std::vector<float> normals_;                 // #127: 3 per point when the graph writes a normal
    std::vector<LiberaRibbonPoint> stripPoints_; // #127: a topology's strip points, then the graph's outputs
    std::vector<float> tangents_;                // #128: 3 per point, Render Particle Tangent
    std::vector<double> alongs_;                 // #149: 2 per point, Render Particle Age / Life along the strip
    std::vector<std::uint32_t> stripFlags_;      // #186: each topology strip's flags with the Loop applied
    TopologyComputeRun computeRun_;              // #88: the engine's executor (empty: no compute)
    TopologyStatus topologyStatus_;
    std::vector<LiberaCpuParticleSnapshot> builtInput_; // #183: the Point Set points the topology was built from
    bool built_ = false;

    // #88: the host's backend picks the CPU rules or the compute kernels; the result is the same.
    auto updateTopology(double time, std::uint32_t count) -> LiberaResult
    {
        auto& status = topologyStatus_;
        if (status.backend == LIBERA_TOPOLOGY_BACKEND_COMPUTE_ONLY)
        {
            auto fallback = std::uint32_t{LIBERA_TOPOLOGY_FALLBACK_NO_COMPUTE};
            if (computeRun_)
            {
                const LiberaTopologyComputeFrame* frame = nullptr;
                const auto prepared = libera_ribbon_topology_compute_prepare(topology_.get(), time, particles_.data(), count,
                    &frame, &fallback);
                if (prepared != LIBERA_OK) return prepared;
                if (frame)
                {
                    auto readback = LiberaTopologyComputeReadback{};
                    readback.structSize = sizeof readback;
                    auto ran = frame->dispatchCount ? computeRun_(*frame, readback) : LIBERA_OK;
                    if (ran == LIBERA_OK) ran = libera_ribbon_topology_compute_complete(topology_.get(), &readback);
                    if (ran == LIBERA_OK)
                    {
                        status.lastOnCompute = true;
                        status.fallback = LIBERA_TOPOLOGY_FALLBACK_NONE;
                        ++status.computeUpdates;
                        return LIBERA_OK;
                    }
                    libera_ribbon_topology_compute_abandon(topology_.get());
                    fallback = LIBERA_TOPOLOGY_FALLBACK_COMPUTE_FAILED;
                }
            }
            status.fallback = fallback;
        }
        else status.fallback = LIBERA_TOPOLOGY_FALLBACK_NONE;
        status.lastOnCompute = false;
        ++status.cpuUpdates;
        return libera_ribbon_topology_update(topology_.get(), time, particles_.data(), count);
    }

    // Places each point with the Render Graph: Draw Matrix context (list / history; identity for topology
    // strips, already in effect world), a view at the camera. Fills normals_ when the graph has a normal.
    // starts / stripCount (#128): the strips the points form (null: one strip), for each point's Tangent.
    // flags (#186, may be null): each strip's LIBERA_RIBBON_STRIP_* (with the Loop already applied).
    auto evaluateRenderGraph(const Definition& definition, const Read& read, LiberaRibbonPoint* points,
                             std::uint32_t count, const Camera& camera, const std::uint32_t* starts = nullptr,
                             std::uint32_t stripCount = 1, const std::uint32_t* flags = nullptr) -> LiberaResult
    {
        const auto& program = *definition.renderGraph;
        if (!evaluator_ || &evaluator_->program() != &program)
        {
            evaluator_.reset();
            if (RenderGraphEvaluator::create(definition.renderGraph, evaluator_) != Result::Ok) return LIBERA_INVALID_BINARY;
        }
        double draw[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (definition.hasDrawRows && !definition.particles)
        {
            if (!read) return LIBERA_INVALID_ARGUMENT;
            for (auto row = 0u; row < 4u; ++row)
            {
                auto values = std::array<double, 4>{};
                auto width = std::uint8_t{};
                const auto result = read(definition.drawRows[row], values.data(), width);
                if (result != LIBERA_OK) return result;
                if (width != 4) return LIBERA_INVALID_BINARY;
                std::copy(values.begin(), values.end(), draw + row * 4);
            }
        }
        // The view: the camera position, Forward = -back, and a roll-free Right / Up around it (#128).
        double forward[3] = {-camera.back[0], -camera.back[1], -camera.back[2]};
        auto length = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
        if (!(length > 1e-12)) { forward[0] = 0; forward[1] = 0; forward[2] = 1; length = 1; }
        for (auto& lane : forward) lane /= length;
        // Right = Up x Forward (X right, Y up, Z forward); a view straight up or down uses Z as the up reference.
        const double upReference[3] = {0, std::abs(forward[1]) > 0.999 ? 0.0 : 1.0, std::abs(forward[1]) > 0.999 ? 1.0 : 0.0};
        double right[3] = {upReference[1] * forward[2] - upReference[2] * forward[1],
            upReference[2] * forward[0] - upReference[0] * forward[2], upReference[0] * forward[1] - upReference[1] * forward[0]};
        const auto rightLength = std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
        for (auto& lane : right) lane /= rightLength;
        const double up[3] = {forward[1] * right[2] - forward[2] * right[1], forward[2] * right[0] - forward[0] * right[2],
            forward[0] * right[1] - forward[1] * right[0]};
        const double view[16] = {right[0], up[0], forward[0], camera.position[0], right[1], up[1], forward[1], camera.position[1],
            right[2], up[2], forward[2], camera.position[2], 0, 0, 0, 1};
        tangents_.assign(static_cast<std::size_t>(count) * 3, 0.0f);
        for (auto strip = 0u; strip < stripCount; ++strip)
        {
            const auto first = starts ? starts[strip] : 0u;
            const auto end = starts && strip + 1 < stripCount ? starts[strip + 1] : count;
            if (first > end || end > count) return LIBERA_INVALID_ARGUMENT;
            const auto result = libera_ribbon_tangents_strip(points + first, end - first, flags ? flags[strip] : 0u,
                tangents_.data() + static_cast<std::size_t>(first) * 3);
            if (result != LIBERA_OK) return result;
        }
        if (evaluator_->setContext(draw, 1.0) != Result::Ok || evaluator_->setView(view, camera.projection) != Result::Ok ||
            evaluator_->setQuality(quality_) != Result::Ok)
            return LIBERA_INVALID_ARGUMENT;
        // #149: Age is the distance along the strip from its newest (last) point and Life the strip's length, so
        // Normalized Age runs 0 (newest) .. 1 (oldest); a strip without length uses the point's place (life 1).
        // #186: a closed strip's length includes its closing segment, and Age counts it too (the last point is that
        // far from the seam). GpuTopologyRender.lsl is the GPU twin.
        alongs_.assign(static_cast<std::size_t>(count) * 2, 0.0);
        for (auto strip = 0u; strip < stripCount; ++strip)
        {
            const auto first = starts ? starts[strip] : 0u;
            const auto end = starts && strip + 1 < stripCount ? starts[strip + 1] : count;
            auto total = 0.0;
            for (auto index = first + 1; index < end; ++index)
                total += liberafx::ribbon_adapter::pointDistance(points[index - 1], points[index]);
            const auto closing = flags && (flags[strip] & LIBERA_RIBBON_STRIP_CLOSED) && end - first >= 3
                ? liberafx::ribbon_adapter::pointDistance(points[end - 1], points[first]) : 0.0;
            total += closing;
            auto before = 0.0;
            for (auto index = first; index < end; ++index)
            {
                if (index > first) before += liberafx::ribbon_adapter::pointDistance(points[index - 1], points[index]);
                const auto span = end - first > 1 ? static_cast<double>(end - 1 - first) : 0.0;
                alongs_[index * 2] = total > 0 ? total - before : span > 0 ? 1.0 - (index - first) / span : 0.0;
                alongs_[index * 2 + 1] = total > 0 ? total : 1.0;
            }
        }
        renderParticles_.resize(count);
        for (auto index = 0u; index < count; ++index)
        {
            const auto& p = points[index];
            auto& particle = renderParticles_[index];
            particle = RenderParticle{};
            particle.age = alongs_[static_cast<std::size_t>(index) * 2];
            particle.life = alongs_[static_cast<std::size_t>(index) * 2 + 1];
            particle.position[0] = p.x; particle.position[1] = p.y; particle.position[2] = p.z;
            particle.color[0] = p.r; particle.color[1] = p.g; particle.color[2] = p.b; particle.color[3] = p.a;
            particle.size[0] = particle.size[1] = p.width;
            particle.id = index;
            for (auto lane = 0u; lane < 3u; ++lane) particle.tangent[lane] = tangents_[static_cast<std::size_t>(index) * 3 + lane];
        }
        const auto stride = program.stride();
        renderOutputs_.resize(static_cast<std::size_t>(count) * stride);
        if (evaluator_->evaluate(renderParticles_.data(), count, nullptr, 0, renderOutputs_.data()) != Result::Ok)
            return LIBERA_NON_FINITE;
        const auto offset = [&program](const char* id) {
            return program.output(static_cast<std::size_t>(program.find(id)))->offset;
        };
        const auto position = offset("position"), size = offset("size"), color = offset("color");
        const auto normal = program.find("normal") >= 0 ? static_cast<int>(offset("normal")) : -1;
        normals_.assign(normal >= 0 ? static_cast<std::size_t>(count) * 3 : 0, 0.0f);
        for (auto index = 0u; index < count; ++index)
        {
            const auto* out = renderOutputs_.data() + static_cast<std::size_t>(index) * stride;
            const auto values = std::array<double, 8>{out[position], out[position + 1], out[position + 2], out[size],
                out[color], out[color + 1], out[color + 2], out[color + 3]};
            if (!std::all_of(values.begin(), values.end(), finiteFloat)) return LIBERA_ARITHMETIC_OVERFLOW;
            if (values[3] < 0) return LIBERA_INVALID_ARGUMENT;
            points[index] = {static_cast<float>(values[0]), static_cast<float>(values[1]), static_cast<float>(values[2]),
                static_cast<float>(values[3]), static_cast<float>(values[4]), static_cast<float>(values[5]),
                static_cast<float>(values[6]), static_cast<float>(values[7])};
            for (auto lane = 0; normal >= 0 && lane < 3; ++lane)
            {
                if (!finiteFloat(out[normal + lane])) return LIBERA_ARITHMETIC_OVERFLOW;
                normals_[index * 3 + lane] = static_cast<float>(out[normal + lane]);
            }
        }
        return LIBERA_OK;
    }

    // Four FloatX4 rows of a Draw Matrix (row-major, translation at 3, 7, 11), read from the draw's scope.
    static auto readMatrix(const std::array<Id, 4>& rows, const Read& read, double out[16]) -> LiberaResult
    {
        if (!read) return LIBERA_INVALID_ARGUMENT;
        for (auto row = 0u; row < 4u; ++row)
        {
            auto values = std::array<double, 4>{};
            auto width = std::uint8_t{};
            const auto result = read(rows[row], values.data(), width);
            if (result != LIBERA_OK) return result;
            if (width != 4) return LIBERA_INVALID_BINARY;
            for (auto column = 0u; column < 4u; ++column)
            {
                if (!std::isfinite(values[column])) return LIBERA_NON_FINITE;
                out[row * 4 + column] = values[column];
            }
        }
        return LIBERA_OK;
    }

    // drawRows x sourceDrawRows (the top three rows), or false when neither is connected.
    static auto placement(const Definition& definition, const Read& read, double m[12], bool& placed) -> LiberaResult
    {
        placed = definition.hasSourceDrawRows || definition.hasDrawRows;
        if (!placed) return LIBERA_OK;
        double source[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        double own[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        auto result = definition.hasSourceDrawRows ? readMatrix(definition.sourceDrawRows, read, source) : LIBERA_OK;
        if (result == LIBERA_OK && definition.hasDrawRows) result = readMatrix(definition.drawRows, read, own);
        if (result != LIBERA_OK) return result;
        for (auto row = 0u; row < 3u; ++row)
            for (auto column = 0u; column < 4u; ++column)
                m[row * 4 + column] = own[row * 4] * source[column] + own[row * 4 + 1] * source[4 + column] +
                    own[row * 4 + 2] * source[8 + column] + own[row * 4 + 3] * source[12 + column];
        return LIBERA_OK;
    }

    // #183: a Point Set's strips in effect world: the strip points moved by the placement into stripPoints_.
    auto placeStrips(const Definition& definition, const Read& read, bool& placed) -> LiberaResult
    {
        double m[12]{};
        const auto result = placement(definition, read, m, placed);
        if (result != LIBERA_OK || !placed) return result;
        const LiberaRibbonPoint* strips = nullptr;
        const std::uint32_t* starts = nullptr;
        auto pointCount = 0u, stripCount = 0u;
        if (libera_ribbon_topology_strips(topology_.get(), &strips, &pointCount, &starts, &stripCount) != LIBERA_OK)
            return LIBERA_INVALID_ARGUMENT;
        stripPoints_.assign(strips, strips + pointCount);
        for (auto& point : stripPoints_)
        {
            const double p[3] = {point.x, point.y, point.z};
            double out[3];
            for (auto row = 0u; row < 3u; ++row)
                out[row] = m[row * 4] * p[0] + m[row * 4 + 1] * p[1] + m[row * 4 + 2] * p[2] + m[row * 4 + 3];
            if (!finiteFloat(out[0]) || !finiteFloat(out[1]) || !finiteFloat(out[2])) return LIBERA_ARITHMETIC_OVERFLOW;
            point.x = static_cast<float>(out[0]);
            point.y = static_cast<float>(out[1]);
            point.z = static_cast<float>(out[2]);
        }
        return LIBERA_OK;
    }

    // #183: whether the Point Set's points are those the topology was last built from (then it is not built again).
    auto samePointSet(const Definition& definition, std::uint32_t count) const -> bool
    {
        if (!built_ || definition.topology.rule == LIBERA_RIBBON_TOPOLOGY_TRAIL || builtInput_.size() != count) return false;
        for (auto index = 0u; index < count; ++index)
        {
            const auto& a = particles_[index];
            const auto& b = builtInput_[index];
            if (a.id != b.id || std::memcmp(a.position, b.position, sizeof a.position) != 0 ||
                std::memcmp(a.color, b.color, sizeof a.color) != 0 || std::memcmp(a.size, b.size, sizeof a.size) != 0)
                return false;
        }
        return true;
    }

    // #92: particles in effect world (see Definition::sourceDrawRows).
    auto placeParticles(const Definition& definition, const Read& read, std::uint32_t count) -> LiberaResult
    {
        double m[12]{};
        auto placed = false;
        const auto result = placement(definition, read, m, placed);
        if (result != LIBERA_OK || !placed) return result;
        for (auto index = 0u; index < count; ++index)
        {
            auto& particle = particles_[index];
            const double p[3] = {particle.position[0], particle.position[1], particle.position[2]};
            for (auto row = 0u; row < 3u; ++row)
                particle.position[row] = m[row * 4] * p[0] + m[row * 4 + 1] * p[1] + m[row * 4 + 2] * p[2] + m[row * 4 + 3];
        }
        return LIBERA_OK;
    }

    auto updateParticles(const Definition& definition, const Read& read, const ReadParticles& readParticles,
                         double time, const LiberaRibbonOptions& options, const Camera& camera) -> LiberaResult
    {
        if (created_ != LIBERA_OK) return created_;
        if (!readParticles) return LIBERA_INVALID_ARGUMENT;
        // Read one past the limit so too many particles is an error, not a silent cut.
        constexpr auto page = 256u;
        const auto limit = definition.topology.maxParticles + 1u;
        auto count = 0u;
        while (count < limit)
        {
            const auto want = std::min(page, limit - count);
            if (particles_.size() < count + want) particles_.resize(count + want);
            auto written = 0u;
            const auto result = readParticles(count, particles_.data() + count, want, written);
            if (result != LIBERA_OK) return result;
            if (written > want) return LIBERA_INVALID_BINARY;
            count += written;
            if (written < want) break;
        }
        auto result = LiberaResult{LIBERA_OK};
        auto placedStrips = false;
        if (definition.pointSet)
        {
            // #183: build only when the set changed; place the finished strips every update.
            if (!samePointSet(definition, count))
            {
                result = updateTopology(time, count);
                built_ = result == LIBERA_OK;
                if (built_) builtInput_.assign(particles_.begin(), particles_.begin() + count);
            }
            if (result == LIBERA_OK) result = placeStrips(definition, read, placedStrips);
        }
        else
        {
            result = placeParticles(definition, read, count);
            if (result == LIBERA_OK) result = updateTopology(time, count);
        }
        auto width = std::array<double, 4>{}, tint = std::array<double, 4>{};
        if (result == LIBERA_OK) result = readInput(definition, "width", read, width);
        if (result == LIBERA_OK) result = readInput(definition, "tint", read, tint);
        if (result != LIBERA_OK) return result;
        if (width[0] < 0) return LIBERA_INVALID_ARGUMENT;
        float color[4] = {static_cast<float>(tint[0]), static_cast<float>(tint[1]),
            static_cast<float>(tint[2]), static_cast<float>(tint[3])};
        auto widthScale = static_cast<float>(width[0]);
        const auto mode = definition.crossRibbon ? 1u : 0u;
        const auto loopFlags = definition.loop ? static_cast<std::uint32_t>(LIBERA_RIBBON_STRIP_CLOSED) : 0u;
        // #127: the Render Graph sees each strip point after Width and Tint (as list ribbons do), then replaces it.
        const LiberaRibbonPoint* points = nullptr;
        auto pointCount = 0u;
        normals_.clear();
        if (definition.renderGraph)
        {
            const LiberaRibbonPoint* strips = nullptr;
            const std::uint32_t* starts = nullptr;
            auto stripCount = 0u;
            result = libera_ribbon_topology_strips(topology_.get(), &strips, &pointCount, &starts, &stripCount);
            if (result != LIBERA_OK) return result;
            const std::uint32_t* flags = nullptr;
            auto flagCount = 0u;
            result = libera_ribbon_topology_strip_flags(topology_.get(), &flags, &flagCount);
            if (result != LIBERA_OK) return result;
            if (flagCount != stripCount) return LIBERA_INTERNAL_ERROR;
            stripFlags_.resize(stripCount);
            for (auto strip = 0u; strip < stripCount; ++strip) stripFlags_[strip] = flags[strip] | loopFlags;
            if (!placedStrips) stripPoints_.assign(strips, strips + pointCount);
            for (auto& p : stripPoints_)
            {
                const double values[5] = {p.width * width[0], p.r * tint[0], p.g * tint[1], p.b * tint[2], p.a * tint[3]};
                if (!std::all_of(values, values + 5, finiteFloat)) return LIBERA_ARITHMETIC_OVERFLOW;
                p.width = static_cast<float>(values[0]);
                p.r = static_cast<float>(values[1]); p.g = static_cast<float>(values[2]);
                p.b = static_cast<float>(values[3]); p.a = static_cast<float>(values[4]);
            }
            result = evaluateRenderGraph(definition, read, stripPoints_.data(), pointCount, camera, starts, stripCount,
                stripFlags_.data());
            if (result != LIBERA_OK) return result;
            points = stripPoints_.data();
            widthScale = 1;
            color[0] = color[1] = color[2] = color[3] = 1;
        }
        else if (placedStrips)
        {
            points = stripPoints_.data();
            pointCount = static_cast<std::uint32_t>(stripPoints_.size());
        }
        const auto* normals = normals_.empty() ? nullptr : normals_.data();
        result = libera_ribbon_topology_generate_strips(topology_.get(), points, pointCount, normals, &options, mode,
            loopFlags, widthScale, color, nullptr, 0, nullptr, 0, &counts_);
        if (result == LIBERA_INSUFFICIENT_WORK)
        {
            if (vertices_.size() < counts_.vertices) vertices_.resize(counts_.vertices);
            if (indices_.size() < counts_.indices) indices_.resize(counts_.indices);
            result = libera_ribbon_topology_generate_strips(topology_.get(), points, pointCount, normals, &options, mode,
                loopFlags, widthScale, color, vertices_.data(), static_cast<std::uint32_t>(vertices_.size()), indices_.data(),
                static_cast<std::uint32_t>(indices_.size()), &counts_);
        }
        if (result != LIBERA_OK) counts_ = {};
        return result;
    }
public:
    explicit Geometry(const Definition& definition)
    {
        if (definition.particles)
        {
            auto* topology = static_cast<LiberaRibbonTopology*>(nullptr);
            created_ = libera_ribbon_topology_create(&definition.topology, &topology);
            topology_.reset(topology);
            if (created_ == LIBERA_OK && !definition.program.empty())
                created_ = libera_ribbon_topology_set_program(topology, definition.program.data(),
                    static_cast<std::uint32_t>(definition.program.size()));
            return;
        }
        const auto capacity = definition.history ? definition.capacity : definition.points.size();
        // A Loop (#186) adds the closing segment: one more vertex ring and one more quad per plane.
        const auto planes = definition.crossRibbon ? 2u : 1u;
        const auto rings = capacity + (definition.loop ? 1u : 0u);
        points_.resize(capacity);
        vertices_.resize(rings * 2 * planes);
        indices_.resize((rings - 1) * 6 * planes);
    }
    // #109: the host quality the Render Graph's Scalability / Quality Tier nodes read from the next
    // update on (High until set, or when the tier is not Known).
    void setQuality(const HostQualitySnapshot& quality) noexcept { quality_ = quality; }
    // #88: the host's topology backend (SpawnableHost::topologyBackend, LIBERA_TOPOLOGY_BACKEND_*) and the engine's
    // compute executor (empty when the engine cannot run compute: ComputeOnly then builds on the CPU with
    // TopologyStatus::fallback NO_COMPUTE). Applies from the next update; GPU particle topologies never come here.
    void setTopologyBackend(std::uint32_t backend) noexcept { topologyStatus_.backend = backend; }
    void setTopologyCompute(TopologyComputeRun run) { computeRun_ = std::move(run); }
    auto topologyStatus() const noexcept -> const TopologyStatus& { return topologyStatus_; }
    // Seek, reuse or a restarted system.
    void reset()
    {
        if (topology_) libera_ribbon_topology_reset(topology_.get());
        built_ = false;
        builtInput_.clear();
    }
    // Camera facing under an orthographic camera faces every point along the view direction (facing 2).
    static auto withCamera(LiberaRibbonOptions options, const Camera& camera) noexcept -> LiberaRibbonOptions
    {
        const auto direction = options.facing == 1 && camera.orthographic();
        const auto* source = direction ? camera.back : camera.position;
        if (direction) options.facing = 2;
        options.cameraX = source[0];
        options.cameraY = source[1];
        options.cameraZ = source[2];
        return options;
    }
    auto vertices() const -> const std::vector<LiberaSpriteVertex>& { return vertices_; }
    auto indices() const -> const std::vector<std::uint32_t>& { return indices_; }
    auto counts() const -> LiberaRibbonCounts { return counts_; }

    auto update(const Definition& definition, HistoryScope& history, const Read& read, double time,
                const Camera& camera, const ReadParticles& readParticles = {}) -> LiberaResult
    {
        if (!std::isfinite(time) || !std::all_of(camera.position, camera.position + 3, finiteFloat) ||
            !std::all_of(camera.back, camera.back + 3, finiteFloat) || !validRenderProjection(camera.projection))
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        if (definition.particles)
        {
            return updateParticles(definition, read, readParticles, time, withCamera(definition.options, camera), camera);
        }
        auto position = std::array<double, 4>{}, color = std::array<double, 4>{}, width = std::array<double, 4>{};
        auto count = std::uint32_t{};
        auto emitted = 0.0;
        auto result = LiberaResult{LIBERA_OK};
        if (definition.history)
        {
            result = readInput(definition, "position", read, position);
            if (result == LIBERA_OK)
            {
                result = readInput(definition, "pointWidth", read, width);
            }
            if (result == LIBERA_OK)
            {
                result = readInput(definition, "pointColor", read, color);
            }
            if (result != LIBERA_OK || width[0] < 0)
            {
                return result == LIBERA_OK ? LIBERA_INVALID_ARGUMENT : result;
            }
            auto point = LiberaRibbonPoint{static_cast<float>(position[0]), static_cast<float>(position[1]),
                static_cast<float>(position[2]), static_cast<float>(width[0]), static_cast<float>(color[0]),
                static_cast<float>(color[1]), static_cast<float>(color[2]), static_cast<float>(color[3])};
            result = history.sample(definition, time, point, points_, count, emitted);
            if (result != LIBERA_OK)
            {
                return result;
            }
        }
        else
        {
            std::copy(definition.points.begin(), definition.points.end(), points_.begin());
            count = static_cast<std::uint32_t>(definition.points.size());
            for (auto index = 0u; index < count; ++index)
            {
                const auto name = "position" + std::to_string(index);
                if (index >= 4u && !input(definition, name))
                {
                    continue;
                }
                result = readInput(definition, name.c_str(), read, position);
                if (result != LIBERA_OK)
                {
                    return result;
                }
                points_[index].x = static_cast<float>(position[0]);
                points_[index].y = static_cast<float>(position[1]);
                points_[index].z = static_cast<float>(position[2]);
            }
        }
        result = readInput(definition, "width", read, width);
        if (result == LIBERA_OK)
        {
            result = readInput(definition, "tint", read, color);
        }
        if (result != LIBERA_OK || width[0] < 0)
        {
            return result == LIBERA_OK ? LIBERA_INVALID_ARGUMENT : result;
        }
        for (auto index = 0u; index < count; ++index)
        {
            auto& p = points_[index];
            const auto values = std::array<double, 5>{p.width * width[0], p.r * color[0],
                p.g * color[1], p.b * color[2], p.a * color[3]};
            if (!std::all_of(values.begin(), values.end(), finiteFloat))
            {
                return LIBERA_ARITHMETIC_OVERFLOW;
            }
            p.width = static_cast<float>(values[0]);
            p.r = static_cast<float>(values[1]);
            p.g = static_cast<float>(values[2]);
            p.b = static_cast<float>(values[3]);
            p.a = static_cast<float>(values[4]);
        }
        normals_.clear();
        const auto loopFlags = definition.loop ? static_cast<std::uint32_t>(LIBERA_RIBBON_STRIP_CLOSED) : 0u;
        if (definition.renderGraph)
        {
            const std::uint32_t starts[1] = {0};
            result = evaluateRenderGraph(definition, read, points_.data(), count, camera, starts, 1, &loopFlags);
            if (result != LIBERA_OK) return result;
        }
        auto options = withCamera(definition.options, camera);
        options.uvOrigin = liberafx::ribbon::uvOriginOf(options, emitted);
        return libera_ribbon_generate_strip(points_.data(), count, normals_.empty() ? nullptr : normals_.data(),
            &options, definition.crossRibbon ? 1u : 0u, loopFlags, vertices_.data(),
            static_cast<std::uint32_t>(vertices_.size()), indices_.data(),
            static_cast<std::uint32_t>(indices_.size()), &counts_);
    }
};
}
