#pragma once

#include "liberafx/engine/Math/LbRandom.generated.h"
#include "liberafx/engine/Renderer/LbRibbonAdapterDefinition.h"
#include "liberafx/engine/Renderer/LbRibbonPointGroups.h"
#include <utility>

namespace liberafx::ribbon_adapter {

// #341: what a ribbon's Procedural Material reads of the particles, for one built strip: a row per point of it (values,
// with extraCount extra floats each in extra) and two floats per vertex (rows): the row its segment starts at and the
// place along the segment, 0 to 1; the segment ends at the next row. Vertices are then not shared between segments: four
// per quad (A left, A right, B left, B right). All empty when the material reads none.
struct MaterialRows {
    std::vector<LiberaParticleMaterialValues> values;
    std::vector<float> extra, rows;
    std::uint32_t extraCount = 0;
    void clear() { values.clear(); extra.clear(); rows.clear(); extraCount = 0; }
};

class Geometry final {
    struct TopologyDeleter {
        void operator()(LiberaRibbonTopology* topology) const { libera_ribbon_topology_destroy(topology); }
    };
    std::vector<LiberaRibbonPoint> points_;
    std::vector<LiberaSpriteVertex> vertices_;
    std::vector<std::uint32_t> indices_;
    std::vector<float> surfaceNormals_; // #501: 3 per vertex while wantsNormals_, else empty
    bool wantsNormals_ = false;
    LiberaRibbonCounts counts_{};
    std::unique_ptr<LiberaRibbonTopology, TopologyDeleter> topology_;
    std::vector<LiberaCpuParticleSnapshot> particles_;
    LiberaResult created_ = LIBERA_OK;
    std::unique_ptr<RenderGraphEvaluator> evaluator_;
    HostQualitySnapshot quality_{};
    ScopeClock clock_{};
    std::vector<RenderParticle> renderParticles_;
    PointGroups groups_;                         // #487: which of renderParticles_ are the same point
    bool grouped_ = false;                       // groups_ belongs to the topology as last built (a Point Set's only)
    std::vector<double> renderOutputs_;
    std::vector<float> normals_;                 // #127: 3 per point when the graph writes a normal
    std::vector<float> widthDirections_;         // #494: the same for a width direction
    std::vector<LiberaRibbonPoint> stripPoints_; // #127: a topology's strip points, then the graph's outputs
    std::vector<float> tangents_;                // #128: 3 per point, Render Particle Tangent
    std::vector<double> alongs_;                 // #149: 2 per point, Render Particle Age / Life along the strip
    std::vector<std::uint32_t> stripFlags_;      // #186: each topology strip's flags with the Loop applied
    TopologyComputeRun computeRun_;              // #88: the engine's executor (empty: no compute)
    TopologyStatus topologyStatus_;
    std::uint32_t toldFallback_ = LIBERA_TOPOLOGY_FALLBACK_NONE; // takeFallback
    std::vector<std::uint64_t> brokenLinks_, builtBroken_; // #193: the source's broken links now, and as last built
    std::vector<LiberaCpuParticleSnapshot> builtInput_; // #183: the Point Set points the topology was built from
    std::shared_ptr<const point_set::SurfaceEdges> surface_; // #479: what the topology has
    bool built_ = false;
    // Whether the next update builds the mesh (#254: false keeps Trail history and the topology running but builds and
    // draws nothing), and what the strip for another camera (#285, buildView) needs from the last built update. points:
    // the strip's points, or null where the topology's own are drawn.
    bool buildMesh_ = true;
    struct Pending { // what the first half of an update leaves for the second: the strip of a ribbon somebody sees (buildPending)
        bool valid = false, placed = false;
        std::uint32_t count = 0;
        double time = 0, emitted = 0;
        std::array<double, 4> width{}, tint{};
    } pending_;
    struct LastMesh {
        bool valid = false, topology = false, graph = false;
        LiberaRibbonOptions options{};
        std::uint32_t facing = 0, mode = 0, loopFlags = 0, count = 0;
        const LiberaRibbonPoint* points = nullptr;
        float width = 1, color[4]{1, 1, 1, 1};
    } last_;
    std::vector<double> variantOutputs_;
    std::vector<LiberaRibbonPoint> variantPoints_;
    std::vector<float> variantNormals_, variantDirections_;
    // #341: rows of the last update; particleRows_ as read, pointValues_ per strip point, the rest scratch.
    MaterialRows material_;
    std::vector<float> particleRows_, pointValues_, joinGroups_;
    std::vector<LiberaCpuParticleTiming> timing_; // #98
    std::vector<double> graphValues_; // #494: what the Render Graph reads of pointValues_, a row of customSlotCount per strip point
    std::vector<std::uint32_t> rings_;
    std::vector<LiberaSpriteVertex> quads_;
    std::vector<float> quadNormals_;
    std::vector<std::uint32_t> quadIndices_;
    std::uint32_t valueFloats_ = 0;    // of the last update; 0: no values
    std::uint32_t materialFloats_ = 0; // of them, the material's; 0: no material rows
    bool materialRows_ = true, pointValuesRead_ = false;

    // A row of `stride` numbers for each of the particles just read.
    template <typename Reader, typename Row>
    static auto readRows(const Reader& read, std::uint32_t count, std::uint32_t stride, std::vector<Row>& rows) -> LiberaResult
    {
        if (rows.size() < static_cast<std::size_t>(count) * stride) rows.resize(static_cast<std::size_t>(count) * stride);
        auto first = 0u;
        while (first < count)
        {
            auto written = 0u;
            const auto result = read(first, rows.data() + static_cast<std::size_t>(first) * stride, count - first, written);
            if (result != LIBERA_OK) return result;
            if (written == 0 || written > count - first) return LIBERA_INVALID_BINARY;
            first += written;
        }
        return LIBERA_OK;
    }

    // #341: the values of those particles, to the topology its next update builds.
    auto readValues(const ReadParticleValues& read, std::uint32_t count) -> LiberaResult
    {
        const auto result = readRows(read, count, valueFloats_, particleRows_);
        return result == LIBERA_OK ? libera_ribbon_topology_set_values(topology_.get(), particleRows_.data(), count, valueFloats_) : result;
    }

    // #524: their groups, for a rule with a Join Group.
    auto readGroups(const ReadParticleGroups& read, std::uint32_t count) -> LiberaResult
    {
        if (!read) return LIBERA_INVALID_ARGUMENT;
        const auto result = readRows(read, count, 1, joinGroups_);
        return result == LIBERA_OK ? libera_ribbon_topology_set_groups(topology_.get(), joinGroups_.data(), count) : result;
    }

    // #98: their ages, for a Custom Topology that reads them. The points of a Point Set have the age 0.
    auto readTiming(const ReadParticleTiming& read, std::uint32_t count, bool pointSet) -> LiberaResult
    {
        if (libera_ribbon_topology_reads_timing(topology_.get()) == 0) return LIBERA_OK;
        if (!pointSet && !read) return LIBERA_INVALID_ARGUMENT;
        auto result = LiberaResult{LIBERA_OK};
        if (pointSet) timing_.assign(count, LiberaCpuParticleTiming{});
        else result = readRows(read, count, 1, timing_);
        return result == LIBERA_OK ? libera_ribbon_topology_set_timing(topology_.get(), timing_.data(), count) : result;
    }

    // #479: a Point Set's points have no age, life or custom values, but each has a random value of its own, so a link of theirs has one.
    auto pointSetValues(std::uint32_t count) -> LiberaResult
    {
        particleRows_.assign(static_cast<std::size_t>(count) * valueFloats_, 0.0f);
        for (auto point = 0u; point < count; ++point)
        {
            const auto id = particles_[point].id;
            particleRows_[static_cast<std::size_t>(point) * valueFloats_ + 3] = math::random_rule::LiberaParticleRandom(
                math::random_rule::LiberaParticleSeed(static_cast<std::uint32_t>(id >> 32), static_cast<std::uint32_t>(id)));
        }
        return libera_ribbon_topology_set_values(topology_.get(), particleRows_.data(), count, valueFloats_);
    }

    // pointValues_: the values at each of the topology's count strip points, once an update.
    auto readPointValues(std::uint32_t count) -> LiberaResult
    {
        if (pointValuesRead_) return LIBERA_OK;
        pointValues_.resize(static_cast<std::size_t>(count) * valueFloats_);
        auto floats = 0u;
        const auto result = libera_ribbon_topology_point_values(topology_.get(), pointValues_.data(),
            static_cast<std::uint32_t>(pointValues_.size()), &floats);
        if (result != LIBERA_OK) return result;
        if (floats != pointValues_.size()) return LIBERA_INTERNAL_ERROR;
        pointValuesRead_ = true;
        return LIBERA_OK;
    }

    // #494: graphValues_ for the count points that the Render Graph is about to read.
    auto readGraphValues(const Definition& definition, std::uint32_t count) -> LiberaResult
    {
        graphValues_.clear();
        if (definition.graphSlots.empty()) return LIBERA_OK;
        const auto result = readPointValues(count);
        if (result != LIBERA_OK) return result;
        const auto stride = static_cast<std::size_t>(definition.renderGraph->customSlotCount());
        graphValues_.resize(count * stride, 0.0);
        for (auto point = std::size_t{}; point < count; ++point)
        {
            const auto* row = pointValues_.data() + point * valueFloats_ + definition.graphOffset();
            for (auto index = std::size_t{}; index < definition.graphSlots.size(); ++index)
                graphValues_[point * stride + definition.graphSlots[index]] = row[index];
        }
        return LIBERA_OK;
    }

    // What a strip of the topology is drawn with: its own flags and the renderer's Loop, which a cut strip does not take (#451).
    static auto drawnFlags(std::uint32_t loopFlags, std::uint32_t own) noexcept -> std::uint32_t
    {
        return (own & LIBERA_RIBBON_STRIP_TORN) != 0 ? 0u : own | loopFlags;
    }

    // #341: gives a built topology mesh its value rows and its quads their own vertices. points: the strip points it was
    // built from.
    auto buildMaterialRows(const LiberaRibbonPoint* points, std::uint32_t count, std::uint32_t mode, std::uint32_t loopFlags,
        std::vector<LiberaSpriteVertex>& vertices, std::vector<std::uint32_t>& indices, std::vector<float>& surfaceNormals,
        LiberaRibbonCounts& counts, MaterialRows& out) -> LiberaResult
    {
        out.clear();
        if (counts.vertices == 0) return LIBERA_OK;
        const LiberaRibbonPoint* own = nullptr;
        const std::uint32_t* starts = nullptr;
        const std::uint32_t* flags = nullptr;
        auto pointCount = 0u, stripCount = 0u, flagCount = 0u;
        auto result = libera_ribbon_topology_strips(topology_.get(), &own, &pointCount, &starts, &stripCount);
        if (result == LIBERA_OK) result = libera_ribbon_topology_strip_flags(topology_.get(), &flags, &flagCount);
        if (result != LIBERA_OK) return result;
        if (!points) points = own;
        else if (count != pointCount) return LIBERA_INTERNAL_ERROR;
        if (flagCount != stripCount) return LIBERA_INTERNAL_ERROR;
        result = readPointValues(pointCount);
        if (result != LIBERA_OK) return result;
        out.extraCount = materialFloats_ - kLbMaterialValueFloats;
        quads_.clear();
        quadNormals_.clear();
        quadIndices_.clear();
        const auto planes = mode == 1 ? 2u : 1u;
        auto vertexBase = 0u;
        for (auto strip = 0u; strip < stripCount; ++strip)
        {
            const auto first = starts[strip];
            const auto size = (strip + 1 < stripCount ? starts[strip + 1] : pointCount) - first;
            rings_.resize(static_cast<std::size_t>(size) + 1);
            auto rings = 0u;
            result = libera_ribbon_strip_rings(points + first, size, drawnFlags(loopFlags, flags[strip]), rings_.data(),
                static_cast<std::uint32_t>(rings_.size()), &rings);
            if (result != LIBERA_OK) return result;
            if (rings == 0) continue;
            if (vertexBase + static_cast<std::uint64_t>(rings) * 2 * planes > counts.vertices) return LIBERA_INTERNAL_ERROR;
            const auto rowBase = static_cast<std::uint32_t>(out.values.size());
            for (auto ring = 0u; ring < rings; ++ring)
            {
                const auto* row = pointValues_.data() + static_cast<std::size_t>(first + rings_[ring]) * valueFloats_;
                auto& values = out.values.emplace_back();
                std::memcpy(&values, row, sizeof values);
                out.extra.insert(out.extra.end(), row + kLbMaterialValueFloats, row + materialFloats_);
            }
            for (auto plane = 0u; plane < planes; ++plane)
                for (auto ring = 0u; ring + 1 < rings; ++ring)
                {
                    const auto fromVertex = std::size_t{vertexBase} + (plane * rings + ring) * 2u;
                    const auto* from = vertices.data() + fromVertex;
                    const auto base = static_cast<std::uint32_t>(quads_.size());
                    quads_.insert(quads_.end(), from, from + 4);
                    if (wantsNormals_)
                    {
                        const auto* normal = surfaceNormals.data() + fromVertex * 3;
                        quadNormals_.insert(quadNormals_.end(), normal, normal + 12);
                    }
                    for (const auto corner : {0u, 1u, 2u, 2u, 1u, 3u}) quadIndices_.push_back(base + corner);
                    for (auto corner = 0u; corner < 4u; ++corner)
                    {
                        out.rows.push_back(static_cast<float>(rowBase + ring));
                        out.rows.push_back(corner < 2u ? 0.0f : 1.0f);
                    }
                }
            vertexBase += rings * 2 * planes;
        }
        if (vertexBase != counts.vertices || quadIndices_.size() != counts.indices) return LIBERA_INTERNAL_ERROR;
        if (quads_.size() > std::numeric_limits<std::uint32_t>::max()) return LIBERA_ARITHMETIC_OVERFLOW;
        vertices.swap(quads_);
        if (wantsNormals_) surfaceNormals.swap(quadNormals_);
        indices.swap(quadIndices_);
        counts.vertices = static_cast<std::uint32_t>(vertices.size());
        return LIBERA_OK;
    }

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

    // The view of a camera: its position, Forward = -back, and a roll-free Right / Up around it (#128).
    static void viewMatrix(const Camera& camera, double out[16]) noexcept
    {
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
        std::copy(view, view + 16, out);
    }

    // Places each point with the Render Graph: Draw Matrix context (list / history; identity for topology
    // strips, already in effect world), a view at the camera. Fills normals_ when the graph has a normal.
    // starts / stripCount (#128): the strips the points form (null: one strip), for each point's Tangent.
    // flags (#186, may be null): each strip's LIBERA_RIBBON_STRIP_* (with the Loop already applied).
    auto evaluateRenderGraph(const Definition& definition, const Read& read, LiberaRibbonPoint* points,
                             std::uint32_t count, double time, const Camera& camera, const std::uint32_t* starts = nullptr,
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
        double view[16];
        viewMatrix(camera, view);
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
            evaluator_->setQuality(quality_) != Result::Ok ||
            (program.readsTime() && evaluator_->setClock(clock_) != Result::Ok))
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
            auto total = 0.0; // #487: one walk; the way up to each point waits in its Age
            for (auto index = first; index < end; ++index)
            {
                if (index > first) total += liberafx::ribbon_adapter::pointDistance(points[index - 1], points[index]);
                alongs_[static_cast<std::size_t>(index) * 2] = total;
            }
            const auto closing = flags && (flags[strip] & LIBERA_RIBBON_STRIP_CLOSED) && end - first >= 3
                ? liberafx::ribbon_adapter::pointDistance(points[end - 1], points[first]) : 0.0;
            total += closing;
            const auto span = end - first > 1 ? static_cast<double>(end - 1 - first) : 0.0;
            for (auto index = first; index < end; ++index)
            {
                const auto before = alongs_[static_cast<std::size_t>(index) * 2];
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
            particle.random = math::random_rule::LiberaParticleRandom(math::random_rule::LiberaParticleSeed(0u, index));
            for (auto lane = 0u; lane < 3u; ++lane) particle.tangent[lane] = tangents_[static_cast<std::size_t>(index) * 3 + lane];
        }
        if (const auto result = readGraphValues(definition, count); result != LIBERA_OK) return result;
        renderOutputs_.resize(static_cast<std::size_t>(count) * program.stride());
        auto groups = RenderParticleGroups{};
        if (evaluator_->evaluate(renderParticles_.data(), count, graphValues_.data(), program.customSlotCount(), renderOutputs_.data(),
                groups_.get(groups)) != Result::Ok)
            return LIBERA_NON_FINITE;
        return applyOutputs(program, renderOutputs_, points, count, normals_, widthDirections_);
    }

    static auto dataOf(const std::vector<float>& values) -> const float* { return values.empty() ? nullptr : values.data(); }

    // The Render Graph's outputs (position, size, color, optional normal and width direction) replace each point; normals and
    // directions get 3 per point when the graph writes them (else they are emptied).
    static auto applyOutputs(const RenderGraphProgram& program, const std::vector<double>& outputs, LiberaRibbonPoint* points,
                             std::uint32_t count, std::vector<float>& normals, std::vector<float>& directions) -> LiberaResult
    {
        const auto stride = program.stride();
        const auto offset = [&program](const char* id) {
            return program.output(static_cast<std::size_t>(program.find(id)))->offset;
        };
        const auto position = offset("position"), size = offset("size"), color = offset("color");
        struct Axis final { int offset; std::vector<float>& target; };
        const auto axisOf = [&](const char* id, std::vector<float>& target) {
            const auto written = program.find(id) >= 0;
            target.assign(written ? static_cast<std::size_t>(count) * 3 : 0, 0.0f);
            return Axis{written ? static_cast<int>(offset(id)) : -1, target};
        };
        const Axis axes[] = {axisOf("normal", normals), axisOf("widthDirection", directions)};
        for (auto index = 0u; index < count; ++index)
        {
            const auto* out = outputs.data() + static_cast<std::size_t>(index) * stride;
            const auto values = std::array<double, 8>{out[position], out[position + 1], out[position + 2], out[size],
                out[color], out[color + 1], out[color + 2], out[color + 3]};
            if (!std::all_of(values.begin(), values.end(), finiteFloat)) return LIBERA_ARITHMETIC_OVERFLOW;
            if (values[3] < 0) return LIBERA_INVALID_ARGUMENT;
            points[index] = {static_cast<float>(values[0]), static_cast<float>(values[1]), static_cast<float>(values[2]),
                static_cast<float>(values[3]), static_cast<float>(values[4]), static_cast<float>(values[5]),
                static_cast<float>(values[6]), static_cast<float>(values[7])};
            for (const auto& axis : axes)
                for (auto lane = 0; axis.offset >= 0 && lane < 3; ++lane)
                {
                    if (!finiteFloat(out[axis.offset + lane])) return LIBERA_ARITHMETIC_OVERFLOW;
                    axis.target[static_cast<std::size_t>(index) * 3 + lane] = static_cast<float>(out[axis.offset + lane]);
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

    // drawRows x sourceDrawRows (the top three rows; #286: descriptions carry one of them, the drawer's), or false when
    // neither is connected.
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
        if (brokenLinks_ != builtBroken_) return false;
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
                         const ReadParticleValues& readParticleValues, const ReadBrokenLinks& readBrokenLinks,
                         const ReadSurface& readSurface, const ReadParticleGroups& readParticleGroups,
                         const ReadParticleTiming& readParticleTiming, double time) -> LiberaResult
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
        if (!definition.graphSlots.empty() && !readParticleValues) return LIBERA_INVALID_ARGUMENT;
        const auto before = valueFloats_;
        materialFloats_ = (readParticleValues || definition.pointSet) && materialRows_ ? definition.materialFloats() : 0u;
        valueFloats_ = materialFloats_ || !definition.graphSlots.empty() ? definition.valueFloats() : 0u;
        pointValuesRead_ = false;
        material_.clear();
        if (definition.pointSet && valueFloats_ != before) built_ = false;
        auto result = valueFloats_ ? definition.pointSet ? LiberaResult{LIBERA_OK} : readValues(readParticleValues, count)
            : definition.valueFloats() ? libera_ribbon_topology_set_values(topology_.get(), nullptr, 0, 0)
            : LiberaResult{LIBERA_OK};
        if (result == LIBERA_OK && definition.topology.joinGroup != 0) result = readGroups(readParticleGroups, count);
        if (result == LIBERA_OK) result = readTiming(readParticleTiming, count, definition.pointSet);
        if (result != LIBERA_OK) return result;
        pending_.placed = false;
        if (definition.tear != 0)
        {
            if (!readBrokenLinks) return LIBERA_INVALID_ARGUMENT;
            result = readBrokenLinks(brokenLinks_);
            if (result == LIBERA_OK)
                result = libera_ribbon_topology_set_broken_links(topology_.get(), brokenLinks_.data(),
                    static_cast<std::uint32_t>(brokenLinks_.size() / 2));
            if (result != LIBERA_OK) return result;
        }
        if (definition.surface >= 0)
        {
            auto surface = std::shared_ptr<const point_set::SurfaceEdges>{};
            if (!readSurface) return LIBERA_INVALID_ARGUMENT;
            result = readSurface(surface);
            if (result != LIBERA_OK) return result;
            if (surface && surface != surface_)
            {
                result = libera_ribbon_topology_set_surface(topology_.get(), surface->edges.empty() ? nullptr : surface->edges[0].data(),
                    static_cast<std::uint32_t>(surface->edges.size()), surface->points, definition.pointSet ? 1u : 0u);
                if (result != LIBERA_OK) return result;
                surface_ = std::move(surface);
                built_ = false;
            }
        }
        if (definition.pointSet)
        {
            // #183: build only when the set changed; place the finished strips every update.
            if (!samePointSet(definition, count))
            {
                grouped_ = false;
                if (valueFloats_) result = pointSetValues(count);
                if (result == LIBERA_OK) result = updateTopology(time, count);
                built_ = result == LIBERA_OK;
                if (built_) builtBroken_ = brokenLinks_;
                if (built_) builtInput_.assign(particles_.begin(), particles_.begin() + count);
            }
            if (result == LIBERA_OK) result = placeStrips(definition, read, pending_.placed);
        }
        else
        {
            result = placeParticles(definition, read, count);
            if (result == LIBERA_OK) result = updateTopology(time, count);
        }
        if (result == LIBERA_OK) result = readInput(definition, "width", read, pending_.width);
        if (result == LIBERA_OK) result = readInput(definition, "tint", read, pending_.tint);
        if (result == LIBERA_OK && pending_.width[0] < 0) result = LIBERA_INVALID_ARGUMENT;
        return result;
    }

    // The second half of updateParticles: the Render Graph and the mesh, from the topology as it is.
    auto buildParticleStrips(const Definition& definition, const Read& read, const LiberaRibbonOptions& options,
                             const Camera& camera) -> LiberaResult
    {
        auto result = LiberaResult{LIBERA_OK};
        const auto placedStrips = pending_.placed;
        const auto &width = pending_.width, &tint = pending_.tint;
        material_.clear();
        float color[4] = {static_cast<float>(tint[0]), static_cast<float>(tint[1]),
            static_cast<float>(tint[2]), static_cast<float>(tint[3])};
        auto widthScale = static_cast<float>(width[0]);
        const auto mode = definition.crossRibbon ? 1u : 0u;
        const auto loopFlags = definition.loop ? static_cast<std::uint32_t>(LIBERA_RIBBON_STRIP_CLOSED) : 0u;
        // #127: the Render Graph sees each strip point after Width and Tint (as list ribbons do), then replaces it.
        const LiberaRibbonPoint* points = nullptr;
        auto pointCount = 0u;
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
            for (auto strip = 0u; strip < stripCount; ++strip)
                stripFlags_[strip] = drawnFlags(loopFlags, flags[strip]);
            // #487: from the topology's own points. Placement, width and tint change them all alike, so what is one point there is
            // one point here, also after a scale of 0; while the topology rests the groups stay. A graph without steps to share needs none.
            if (!grouped_)
            {
                if (stripCount > 1 && (!evaluator_ || evaluator_->stepCounts().group != 0)) groups_.build(strips, pointCount);
                else groups_.clear();
                grouped_ = definition.pointSet;
            }
            if (!placedStrips) stripPoints_.assign(strips, strips + pointCount);
            for (auto& p : stripPoints_)
            {
                const double values[5] = {p.width * width[0], p.r * tint[0], p.g * tint[1], p.b * tint[2], p.a * tint[3]};
                if (!std::all_of(values, values + 5, finiteFloat)) return LIBERA_ARITHMETIC_OVERFLOW;
                p.width = static_cast<float>(values[0]);
                p.r = static_cast<float>(values[1]); p.g = static_cast<float>(values[2]);
                p.b = static_cast<float>(values[3]); p.a = static_cast<float>(values[4]);
            }
            result = evaluateRenderGraph(definition, read, stripPoints_.data(), pointCount, pending_.time, camera, starts, stripCount,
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
        const auto* normals = dataOf(normals_);
        const auto* directions = dataOf(widthDirections_);
        result = libera_ribbon_topology_generate_strips(topology_.get(), points, pointCount, normals, directions, &options, mode,
            loopFlags, widthScale, color, vertices_.data(), static_cast<std::uint32_t>(vertices_.size()), indices_.data(),
            static_cast<std::uint32_t>(indices_.size()), normalsFor(surfaceNormals_, vertices_), &counts_);
        if (result == LIBERA_INSUFFICIENT_WORK)
        {
            if (vertices_.size() < counts_.vertices) vertices_.resize(counts_.vertices);
            if (indices_.size() < counts_.indices) indices_.resize(counts_.indices);
            result = libera_ribbon_topology_generate_strips(topology_.get(), points, pointCount, normals, directions, &options, mode,
                loopFlags, widthScale, color, vertices_.data(), static_cast<std::uint32_t>(vertices_.size()), indices_.data(),
                static_cast<std::uint32_t>(indices_.size()), normalsFor(surfaceNormals_, vertices_), &counts_);
        }
        if (result == LIBERA_OK && materialFloats_)
            result = buildMaterialRows(points, pointCount, mode, loopFlags, vertices_, indices_, surfaceNormals_, counts_, material_);
        if (result != LIBERA_OK) counts_ = {};
        else last_ = {true, true, definition.renderGraph != nullptr, options, definition.options.facing, mode, loopFlags,
            pointCount, points, widthScale, {color[0], color[1], color[2], color[3]}};
        return result;
    }

    // #501: where a strip in vertices writes how its surface looks, or null.
    auto normalsFor(std::vector<float>& normals, const std::vector<LiberaSpriteVertex>& vertices) const -> float*
    {
        normals.resize(wantsNormals_ ? vertices.size() * 3 : 0);
        return wantsNormals_ ? normals.data() : nullptr;
    }

    // After the first half of an update: its strip now, or left for buildPending.
    auto finishUpdate(const Definition& definition, const Read& read, double time, const Camera& camera) -> LiberaResult
    {
        normals_.clear();
        widthDirections_.clear();
        last_.valid = false;
        pending_.time = time;
        pending_.valid = true;
        if (buildMesh_) return buildPending(definition, read, camera);
        counts_ = {};
        return LIBERA_OK;
    }

    // The Render Graph and the mesh of a ribbon from a list of points or a Trail.
    auto buildListStrip(const Definition& definition, const Read& read, const Camera& camera) -> LiberaResult
    {
        const auto count = pending_.count;
        const auto loopFlags = definition.loop ? static_cast<std::uint32_t>(LIBERA_RIBBON_STRIP_CLOSED) : 0u;
        if (definition.renderGraph)
        {
            const std::uint32_t starts[1] = {0};
            const auto result = evaluateRenderGraph(definition, read, points_.data(), count, pending_.time, camera, starts, 1, &loopFlags);
            if (result != LIBERA_OK) return result;
        }
        auto options = withCamera(definition.options, camera);
        options.uvOrigin = liberafx::ribbon::uvOriginOf(options, pending_.emitted);
        const auto mode = definition.crossRibbon ? 1u : 0u;
        const auto result = libera_ribbon_generate_strip(points_.data(), count, dataOf(normals_), dataOf(widthDirections_),
            &options, mode, loopFlags, vertices_.data(), static_cast<std::uint32_t>(vertices_.size()), indices_.data(),
            static_cast<std::uint32_t>(indices_.size()), normalsFor(surfaceNormals_, vertices_), &counts_);
        if (result == LIBERA_OK)
            last_ = {true, false, definition.renderGraph != nullptr, options, definition.options.facing, mode, loopFlags, count,
                points_.data()};
        return result;
    }
public:
    explicit Geometry(const Definition& definition)
    {
        if (definition.particles)
        {
            auto* topology = static_cast<LiberaRibbonTopology*>(nullptr);
            const auto rule = definition.topologyDesc();
            created_ = libera_ribbon_topology_create(&rule, &topology);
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
    void setClock(const ScopeClock& clock) noexcept { clock_ = clock; } // #562: what its Render Graph reads
    // #254: false = the next updates keep Trail history and the topology running but build no mesh (counts are 0), for a
    // ribbon no view draws at its quality tier and LOD band. True again builds from the next update on.
    void setBuildMesh(bool build) noexcept { buildMesh_ = build; }
    // Whether the next updates give materialRows() for a material that reads particle values. An engine that draws such a material
    // without them turns them off; the Render Graph reads its own values either way (#494).
    void setMaterialRows(bool rows) noexcept { materialRows_ = rows; }
    // #501: true = the next updates also give surfaceNormals(), for a material that reads the surface's normal.
    void setSurfaceNormals(bool wanted) noexcept { wantsNormals_ = wanted; }
    static auto valid(const Camera& camera) noexcept -> bool
    {
        return std::all_of(camera.position, camera.position + 3, finiteFloat) &&
            std::all_of(camera.back, camera.back + 3, finiteFloat) && validRenderProjection(camera.projection);
    }
    // #88: the host's topology backend (SpawnableHost::topologyBackend, LIBERA_TOPOLOGY_BACKEND_*) and the engine's
    // compute executor (empty when the engine cannot run compute: ComputeOnly then builds on the CPU with
    // TopologyStatus::fallback NO_COMPUTE). Applies from the next update; GPU particle topologies never come here.
    void setTopologyBackend(std::uint32_t backend) noexcept { topologyStatus_.backend = backend; }
    void setTopologyCompute(TopologyComputeRun run) { computeRun_ = std::move(run); }
    auto topologyStatus() const noexcept -> const TopologyStatus& { return topologyStatus_; }
    // Why a compute-only topology now runs on the CPU, once for each new reason (libera_topology_fallback_name); else
    // LIBERA_TOPOLOGY_FALLBACK_NONE. For the engine's log.
    auto takeFallback() noexcept -> std::uint32_t
    {
        const auto fallback = topologyStatus_.fallback;
        return fallback == std::exchange(toldFallback_, fallback) ? std::uint32_t{LIBERA_TOPOLOGY_FALLBACK_NONE} : fallback;
    }
    // Seek, reuse or a restarted system.
    void reset()
    {
        if (topology_) libera_ribbon_topology_reset(topology_.get());
        built_ = grouped_ = false;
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
    // 3 floats per vertex, or empty (setSurfaceNormals).
    auto surfaceNormals() const -> const std::vector<float>& { return surfaceNormals_; }
    // #341: empty unless the last update got a ReadParticleValues, the definition asks for values and a strip was built.
    auto materialRows() const -> const MaterialRows& { return material_; }

    auto update(const Definition& definition, HistoryScope& history, const Read& read, double time,
                const Camera& camera, const ReadParticles& readParticles = {},
                const ReadParticleValues& readParticleValues = {}, const ReadBrokenLinks& readBrokenLinks = {},
                const ReadSurface& readSurface = {}, const ReadParticleGroups& readParticleGroups = {},
                const ReadParticleTiming& readParticleTiming = {}) -> LiberaResult
    {
        pending_.valid = false;
        if (!std::isfinite(time) || !valid(camera))
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        if (definition.particles)
        {
            const auto result = updateParticles(definition, read, readParticles, readParticleValues, readBrokenLinks, readSurface, readParticleGroups,
                readParticleTiming, time);
            return result == LIBERA_OK ? finishUpdate(definition, read, time, camera) : result;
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
        pending_.count = count;
        pending_.emitted = emitted;
        return finishUpdate(definition, read, time, camera);
    }

    // Whether the last update left its strip unbuilt (setBuildMesh(false)) and buildPending can still build it.
    auto pending() const noexcept -> bool { return pending_.valid; }
    // The strip that the last update did not build, for a view that needs it in the same frame after all: the same strip as with
    // setBuildMesh(true). The Trail history and the topology do not move. INVALID_ARGUMENT when nothing is pending.
    auto buildPending(const Definition& definition, const Read& read, const Camera& camera) -> LiberaResult
    {
        if (!pending_.valid || !valid(camera)) return LIBERA_INVALID_ARGUMENT;
        pending_.valid = false;
        return definition.particles ? buildParticleStrips(definition, read, withCamera(definition.options, camera), camera)
                                    : buildListStrip(definition, read, camera);
    }

    // #285 (camera-views.md, "Per-view evaluation"): the last built update's strip again for another camera, into out: it
    // faces that camera and its Render Graph reads it. Trail history and the topology do not move: the same points are
    // evaluated once more. INVALID_ARGUMENT when the last update built no mesh.
    struct Mesh {
        std::vector<LiberaSpriteVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<float> normals; // #501: 3 per vertex, or empty
        LiberaRibbonCounts counts{};
        MaterialRows material; // #341
    };
    auto buildView(const Camera& camera, Mesh& out) -> LiberaResult
    {
        out.counts = {};
        out.material.clear();
        if (!last_.valid || !valid(camera)) return LIBERA_INVALID_ARGUMENT;
        const auto* points = last_.points;
        const auto* normals = dataOf(normals_);
        const auto* directions = dataOf(widthDirections_);
        auto result = LiberaResult{LIBERA_OK};
        if (last_.graph && evaluator_->program().readsView())
        {
            const auto& program = evaluator_->program();
            double view[16];
            viewMatrix(camera, view);
            variantOutputs_.resize(static_cast<std::size_t>(last_.count) * program.stride());
            auto groups = RenderParticleGroups{};
            // The next update sets its own view again.
            if (evaluator_->setView(view, camera.projection) != Result::Ok ||
                evaluator_->evaluate(renderParticles_.data(), last_.count, graphValues_.data(), program.customSlotCount(),
                    variantOutputs_.data(), groups_.get(groups)) != Result::Ok)
                return LIBERA_NON_FINITE;
            variantPoints_.resize(last_.count);
            result = applyOutputs(program, variantOutputs_, variantPoints_.data(), last_.count, variantNormals_, variantDirections_);
            if (result != LIBERA_OK) return result;
            points = variantPoints_.data();
            normals = dataOf(variantNormals_);
            directions = dataOf(variantDirections_);
        }
        auto options = last_.options;
        options.facing = last_.facing; // withCamera turns 1 into 2 for an orthographic camera
        options = withCamera(options, camera);
        const auto generate = [&](LiberaSpriteVertex* vertices, std::uint32_t vertexCount, std::uint32_t* indices,
                                  std::uint32_t indexCount) {
            auto* surface = normalsFor(out.normals, out.vertices);
            return last_.topology
                ? libera_ribbon_topology_generate_strips(topology_.get(), points, last_.count, normals, directions,
                      &options, last_.mode, last_.loopFlags, last_.width, last_.color, vertices, vertexCount, indices,
                      indexCount, surface, &out.counts)
                : libera_ribbon_generate_strip(points, last_.count, normals, directions, &options, last_.mode,
                      last_.loopFlags, vertices, vertexCount, indices, indexCount, surface, &out.counts);
        };
        out.vertices.resize(std::max(out.vertices.size(), vertices_.size()));
        out.indices.resize(std::max(out.indices.size(), indices_.size()));
        result = generate(out.vertices.data(), static_cast<std::uint32_t>(out.vertices.size()), out.indices.data(),
            static_cast<std::uint32_t>(out.indices.size()));
        if (result == LIBERA_INSUFFICIENT_WORK)
        {
            out.vertices.resize(out.counts.vertices);
            out.indices.resize(out.counts.indices);
            result = generate(out.vertices.data(), static_cast<std::uint32_t>(out.vertices.size()), out.indices.data(),
                static_cast<std::uint32_t>(out.indices.size()));
        }
        if (result == LIBERA_OK && last_.topology && materialFloats_)
            result = buildMaterialRows(points, last_.count, last_.mode, last_.loopFlags, out.vertices, out.indices, out.normals, out.counts,
                out.material);
        if (result != LIBERA_OK) out.counts = {};
        return result;
    }
};
}
