#include "LbCpuParticlesInternal.h"
#include "liberafx/LbBake.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace liberafx::cpu_particle_detail {
namespace cpu_particle_point_sets_detail {
constexpr std::uint32_t kMaxPointSets = 64, kMaxDefinitionBytes = 4096;

auto readU32(const std::uint8_t*& cursor, std::size_t& left, std::uint32_t& value) noexcept -> bool {
    if (left < 4) return false;
    value = std::uint32_t{cursor[0]} | std::uint32_t{cursor[1]} << 8 | std::uint32_t{cursor[2]} << 16 | std::uint32_t{cursor[3]} << 24;
    cursor += 4;
    left -= 4;
    return true;
}

auto readF32(const std::uint8_t*& cursor, std::size_t& left, float& value) noexcept -> bool {
    auto bits = std::uint32_t{};
    if (!readU32(cursor, left, bits)) return false;
    std::memcpy(&value, &bits, 4);
    return true;
}

auto readF64(const std::uint8_t*& cursor, std::size_t& left, double& value) noexcept -> bool {
    if (left < 8) return false;
    std::memcpy(&value, cursor, 8);
    cursor += 8;
    left -= 8;
    return true;
}

// A topology rule (LiberaRibbonTopologyDesc, field by field), validated by libera_ribbon_topology_create.
auto readTopology(const std::uint8_t*& cursor, std::size_t& left, LiberaRibbonTopologyDesc& desc) noexcept -> bool {
    float center[3]{};
    const auto ok = readU32(cursor, left, desc.rule) && readU32(cursor, left, desc.trailPoints) &&
        readF64(cursor, left, desc.maxAge) && readF32(cursor, left, desc.maxSegment) && readU32(cursor, left, desc.maxParticles) &&
        readF32(cursor, left, desc.tailWidth) && readF32(cursor, left, desc.tailAlpha) && readF32(cursor, left, desc.minDistance) &&
        readU32(cursor, left, desc.subdivisions) && readF32(cursor, left, center[0]) && readF32(cursor, left, center[1]) &&
        readF32(cursor, left, center[2]) && readF32(cursor, left, desc.radius) && readU32(cursor, left, desc.maxNeighbors) &&
        readF32(cursor, left, desc.maxDistance) && readU32(cursor, left, desc.metric) && readU32(cursor, left, desc.falloff) &&
        readU32(cursor, left, desc.aggregate) && readU32(cursor, left, desc.passes) && readF32(cursor, left, desc.blendWeight) &&
        readU32(cursor, left, desc.includeSelf) && readF32(cursor, left, desc.filterLength);
    desc.centerX = center[0];
    desc.centerY = center[1];
    desc.centerZ = center[2];
    return ok;
}

// World Field tags (the CPU package's tag rule): u32 count <= 64, then u32-length names of [A-Za-z0-9_.].
auto readTags(const std::uint8_t*& cursor, std::size_t& left, std::vector<std::string>& tags) -> bool {
    auto count = std::uint32_t{};
    if (!readU32(cursor, left, count) || count > 64) return false;
    for (auto index = 0u; index < count; ++index) {
        auto length = std::uint32_t{};
        if (!readU32(cursor, left, length) || length == 0 || length > 256 || length > left) return false;
        for (auto i = 0u; i < length; ++i) {
            const auto c = cursor[i];
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.')) return false;
        }
        tags.emplace_back(reinterpret_cast<const char*>(cursor), length);
        cursor += length;
        left -= length;
    }
    return true;
}

// After the tags: u8 weighted, then (when 1) u8 attribute, u8 lane, f32 low, f32 high (Point Set Weight); attribute 6
// (bone groups) and 7 (#101 material sections) are followed by u32 count <= 256 names (u32 length <= 256, UTF-8).
auto readWeighting(const std::uint8_t*& cursor, std::size_t& left, PointSetSource& source) -> bool;

// After the weighting: u32 length and the Point Attributes rule (#106, LFPA; 0 = none).
auto readSuffix(const std::uint8_t*& cursor, std::size_t& left, PointSetSource& source) -> bool {
    if (!readWeighting(cursor, left, source)) return false;
    auto length = std::uint32_t{};
    if (!readU32(cursor, left, length) || length > left) return false;
    if (length == 0) return true;
    source.rule = liberafx::point_rule::load(cursor, length);
    cursor += length;
    left -= length;
    source.engineTextures = source.rule && !liberafx::point_rule::textureIdentities(*source.rule).empty();
    return source.rule != nullptr;
}

auto readWeighting(const std::uint8_t*& cursor, std::size_t& left, PointSetSource& source) -> bool {
    if (!readTags(cursor, left, source.tags) || left < 1 || *cursor > 1) return false;
    source.weighted = *cursor == 1;
    ++cursor;
    --left;
    if (!source.weighted) return true;
    if (left < 2) return false;
    source.weighting.attribute = cursor[0];
    source.weighting.lane = cursor[1];
    cursor += 2;
    left -= 2;
    if (!readF32(cursor, left, source.weighting.low) || !readF32(cursor, left, source.weighting.high) ||
        !std::isfinite(source.weighting.low) || !std::isfinite(source.weighting.high) ||
        source.weighting.low > source.weighting.high) return false;
    if (source.weighting.attribute == liberafx::point_set::kLbBoneWeight ||
        source.weighting.attribute == liberafx::point_set::kLbSectionWeight) {
        auto count = std::uint32_t{};
        if (!readU32(cursor, left, count) || count == 0 || count > 256) return false;
        for (auto index = 0u; index < count; ++index) {
            auto length = std::uint32_t{};
            if (!readU32(cursor, left, length) || length == 0 || length > 256 || length > left) return false;
            source.weighting.names.emplace_back(reinterpret_cast<const char*>(cursor), length);
            cursor += length;
            left -= length;
        }
        return true;
    }
    return source.weighting.attribute < 6 && source.weighting.lane < liberafx::point_set::builtInWidth(
               static_cast<liberafx::point_set::Attribute>(source.weighting.attribute));
}
} // namespace cpu_particle_point_sets_detail
using namespace cpu_particle_point_sets_detail;

// The table: "LFPS", u32 count, u8 flags (1: GPU particles read them), then per Point Set a
// u8 source: 0 a u32-length procedural model definition, 1 the 16-byte id of a CPU particle
// system of the scope (Particle Points), 3 an Engine Mesh (a u32-length asset identity the host
// supplies the mesh for), 2 a topology (Topology Points): u8 source kind (0 a
// 16-byte CPU system id, 1 a u32 Field index, 2 a u32 Point Set index), the rule
// (readTopology) and a u32-length custom rule program; 5 a Procedural Spline (#105): u8 type (0 Bezier,
// 1 Catmull-Rom), u8 closed, u32 knots, 16 f32 a knot (point_set::CurveKnot, effect space); then its World
// Field tags. An empty table means the scope has no Point Sets.
auto PointSetLibrary::load(const std::vector<std::uint8_t>& table) -> Result {
    sources.clear();
    gpu = false;
    hasParticles = false;
    hasTopologies = false;
    placed = false;
    lastTime = -1;
    if (table.empty()) return Result::Ok;
    const auto* cursor = table.data();
    auto left = table.size();
    auto count = std::uint32_t{};
    if (left < 4 || std::memcmp(cursor, "LFPS", 4) != 0) return Result::InvalidBinary;
    cursor += 4;
    left -= 4;
    if (!readU32(cursor, left, count) || count == 0 || count > kMaxPointSets || left < 1 || *cursor > 3)
        return Result::InvalidBinary;
    gpu = (*cursor & 1) != 0;
    placed = (*cursor & 2) != 0;
    ++cursor;
    --left;
    if (placed) {
        if (left < 64) return Result::InvalidBinary;
        for (auto& row : placementRows) {
            std::copy_n(cursor, 16, row.begin());
            cursor += 16;
            left -= 16;
        }
    }
    for (auto index = 0u; index < count; ++index) {
        if (left < 1 || *cursor > 8) return Result::InvalidBinary;
        const auto kind = *cursor;
        ++cursor;
        --left;
        if (kind == 8) {
            // #110 Baked Points: u32 length + a Point Set LFBK (bake.md §2.1), built once at load.
            auto length = std::uint32_t{};
            if (!readU32(cursor, left, length) || length == 0 || length > left) return Result::InvalidBinary;
            auto data = bake::Data{};
            if (bake::read(cursor, length, data) != Result::Ok || data.header.kind != bake::Kind::PointSet)
                return Result::InvalidBinary;
            cursor += length;
            left -= length;
            auto source = std::make_unique<PointSetSource>();
            source->frozen = true;
            auto built = std::make_shared<point_set::PointSet>();
            if (const auto status = point_set::thaw(data.values.data(), data.header.dims[0], data.indices.data(),
                    static_cast<std::uint32_t>(data.indices.size()), static_cast<std::uint8_t>(data.primitive), *built);
                status != Result::Ok)
                return status == Result::InsufficientWork ? status : Result::InvalidBinary;
            if (!readSuffix(cursor, left, *source)) return Result::InvalidBinary;
            if (const auto status = source->adopt(std::move(built), textures()); status != Result::Ok) return status;
            sources.push_back(std::move(source));
            continue;
        }
        if (kind == 5) {
            auto knots = std::uint32_t{};
            if (left < 2 || cursor[0] > 1 || cursor[1] > 1) return Result::InvalidBinary;
            const auto type = static_cast<point_set::CurveType>(cursor[0]);
            const auto closed = cursor[1] == 1;
            cursor += 2;
            left -= 2;
            if (!readU32(cursor, left, knots) || knots < 2 || knots > point_set::kLbMaxCurveKnots ||
                left < std::size_t{knots} * sizeof(point_set::CurveKnot)) return Result::InvalidBinary;
            std::vector<point_set::CurveKnot> values(knots);
            std::memcpy(values.data(), cursor, std::size_t{knots} * sizeof(point_set::CurveKnot));
            cursor += std::size_t{knots} * sizeof(point_set::CurveKnot);
            left -= std::size_t{knots} * sizeof(point_set::CurveKnot);
            auto source = std::make_unique<PointSetSource>();
            auto curve = std::make_shared<point_set::PointSet>();
            if (const auto status = curve->configureCurve(values.data(), knots, type, closed); status != Result::Ok)
                return status == Result::NonFinite ? Result::InvalidBinary : status;
            source->curve = true;
            if (!readSuffix(cursor, left, *source)) return Result::InvalidBinary;
            if (const auto status = source->adopt(std::move(curve), textures()); status != Result::Ok) return status;
            sources.push_back(std::move(source));
            continue;
        }
        if (kind == 6 || kind == 7) {
            // Engine Spline (6): u32-length UTF-8 slot, u32 spline index, u32 most splines of the slot.
            // External Points (7): the slot only. Empty until the host supplies them.
            auto length = std::uint32_t{};
            if (!readU32(cursor, left, length) || length == 0 || length > 1024 || length > left) return Result::InvalidBinary;
            auto source = std::make_unique<PointSetSource>();
            source->engineMesh = true;
            source->external = kind == 6 ? 1 : 2;
            source->slot.assign(reinterpret_cast<const char*>(cursor), length);
            cursor += length;
            left -= length;
            if (kind == 6 && (!readU32(cursor, left, source->slotIndex) || !readU32(cursor, left, source->slotCount) ||
                source->slotCount == 0 || source->slotCount > 64 || source->slotIndex >= source->slotCount))
                return Result::InvalidBinary;
            source->meshIdentity = kind == 6 ? pointSetCurveKey(source->slot, source->slotIndex) : pointSetPointsKey(source->slot);
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto status = empty->configure(LiberaProceduralModelView{}); status != Result::Ok) return status;
            source->set = std::move(empty);
            if (!readSuffix(cursor, left, *source)) return Result::InvalidBinary;
            sources.push_back(std::move(source));
            continue;
        }
        if (kind == 3 || kind == 4) {
            // Engine Mesh (3) or Skeletal Mesh (4): a u32-length UTF-8 asset identity; empty until the host
            // supplies the mesh (and, for a skeletal mesh, its skin and each pose).
            auto length = std::uint32_t{};
            if (!readU32(cursor, left, length) || length == 0 || length > 1024 || length > left) return Result::InvalidBinary;
            auto source = std::make_unique<PointSetSource>();
            source->engineMesh = true;
            source->skinned = kind == 4;
            source->meshIdentity.assign(reinterpret_cast<const char*>(cursor), length);
            cursor += length;
            left -= length;
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto status = empty->configure(LiberaProceduralModelView{}); status != Result::Ok) return status;
            source->set = std::move(empty);
            if (!readSuffix(cursor, left, *source)) return Result::InvalidBinary;
            sources.push_back(std::move(source));
            continue;
        }
        if (kind == 2) {
            auto source = std::make_unique<PointSetSource>();
            if (left < 1 || *cursor > 2) return Result::InvalidBinary;
            source->topologyKind = *cursor;
            ++cursor;
            --left;
            if (source->topologyKind == 0) {
                if (left < 16) return Result::InvalidBinary;
                std::copy_n(cursor, 16, source->system.begin());
                cursor += 16;
                left -= 16;
            } else if (!readU32(cursor, left, source->topologyIndex) ||
                       (source->topologyKind == 2 && source->topologyIndex >= count)) return Result::InvalidBinary;
            auto desc = LiberaRibbonTopologyDesc{};
            auto programLength = std::uint32_t{};
            if (!readTopology(cursor, left, desc) || !readU32(cursor, left, programLength) || programLength > left)
                return Result::InvalidBinary;
            if (libera_ribbon_topology_create(&desc, &source->topology) != LIBERA_OK) return Result::InvalidBinary;
            source->topologyMax = desc.maxParticles;
            if (programLength != 0 &&
                libera_ribbon_topology_set_program(source->topology, cursor, programLength) != LIBERA_OK) return Result::InvalidBinary;
            if ((programLength != 0) != (desc.rule == LIBERA_RIBBON_TOPOLOGY_CUSTOM)) return Result::InvalidBinary;
            cursor += programLength;
            left -= programLength;
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto status = empty->configure(LiberaProceduralModelView{}, true); status != Result::Ok) return status;
            source->set = std::move(empty);
            hasTopologies = true;
            if (!readSuffix(cursor, left, *source)) return Result::InvalidBinary;
            sources.push_back(std::move(source));
            continue;
        }
        if (kind == 1) {
            if (left < 16) return Result::InvalidBinary;
            auto source = std::make_unique<PointSetSource>();
            source->particles = true;
            std::copy_n(cursor, 16, source->system.begin());
            cursor += 16;
            left -= 16;
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto status = empty->configure(LiberaProceduralModelView{}); status != Result::Ok) return status;
            source->set = std::move(empty);
            hasParticles = true;
            if (!readSuffix(cursor, left, *source)) return Result::InvalidBinary;
        sources.push_back(std::move(source));
            continue;
        }
        auto length = std::uint32_t{};
        if (!readU32(cursor, left, length) || length == 0 || length > kMaxDefinitionBytes || length > left)
            return Result::InvalidBinary;
        auto source = std::make_unique<PointSetSource>();
        source->bytes.assign(cursor, cursor + length);
        cursor += length;
        left -= length;
        auto status = procedural_adapter::decode(source->bytes.data(), source->bytes.size(), source->definition);
        if (status != LIBERA_OK || source->definition.kind != 0) return Result::InvalidBinary;
        status = libera_procedural_model_create(&source->definition.model, source->definition.modifiers.data(),
            static_cast<std::uint32_t>(source->definition.modifiers.size()), &source->model);
        if (status != LIBERA_OK) return static_cast<Result>(status);
        if (!readSuffix(cursor, left, *source)) return Result::InvalidBinary;
        sources.push_back(std::move(source));
    }
    return left == 0 ? refresh(0) : Result::InvalidBinary;
}

auto PointSetLibrary::refresh(double time) -> Result {
    // #102 a new Engine Texture: colour again (and weigh again) the sets whose rule reads textures, from their sets
    // before the rule. Engine mesh sets are coloured again below when their mesh changed too.
    if (meshes && *meshes)
        for (auto& source : sources) {
            if (!source->engineTextures || source->textureRevision == (*meshes)->textureRevision) continue;
            source->textureRevision = (*meshes)->textureRevision;
            if (!source->raw) continue;
            if (const auto status = source->adopt(std::make_shared<point_set::PointSet>(*source->raw), textures()); status != Result::Ok)
                return status;
            ++revision;
        }
    // Engine meshes change only when the host publishes a new snapshot.
    if (meshes && *meshes)
        for (auto& source : sources) {
            if (!source->engineMesh || source->meshRevision == (*meshes)->revision) continue;
            source->meshRevision = (*meshes)->revision;
            auto found = std::shared_ptr<const point_set::PointSet>{};
            for (const auto& [identity, set] : (*meshes)->sets)
                if (identity == source->meshIdentity) found = set;
            if (found == source->set) continue;
            if (!found) {
                auto empty = std::make_shared<point_set::PointSet>();
                if (const auto status = empty->configure(LiberaProceduralModelView{}); status != Result::Ok) return status;
                found = std::move(empty);
            }
            if (source->engineTextures) source->raw = found;
            // Same geometry, new pose: the GPU block needs only its pose words rewritten.
            const auto poseOnly = source->set && found->animated() && found->geometry() == source->set->geometry();
            if (source->weighted || source->rule) {
                // The host's mesh is shared: colour and weigh a copy (a new pose keeps the colours and weights already made).
                auto copy = std::make_shared<point_set::PointSet>(*found);
                if (source->rule && !(poseOnly && copy->shareColors(*source->set)))
                    if (const auto status = point_rule::apply(*source->rule, *copy, textures()); status != Result::Ok) return status;
                if (source->weighted && !(poseOnly && copy->shareWeights(*source->set)))
                    if (const auto status = copy->weight(source->weighting); status != Result::Ok) return status;
                found = std::move(copy);
            }
            source->set = std::move(found);
            ++(poseOnly ? poseRevision : revision);
        }
    if (time == lastTime) return Result::Ok;
    for (auto& source : sources) {
        if (source->particles || source->topology || source->engineMesh || source->curve || source->frozen) continue;
        auto changed = std::uint32_t{};
        auto status = libera_procedural_model_evaluate(source->model, &source->definition.model,
            source->definition.modifiers.data(), static_cast<std::uint32_t>(source->definition.modifiers.size()), time, &changed);
        if (status != LIBERA_OK) return static_cast<Result>(status);
        auto view = LiberaProceduralModelView{};
        status = libera_procedural_model_view(source->model, &view);
        if (status != LIBERA_OK) return static_cast<Result>(status);
        if (source->set && view.vertexRevision == source->vertexRevision && view.indexRevision == source->indexRevision &&
            std::equal(source->pivot.begin(), source->pivot.end(), view.pivot))
            continue;
        auto snapshot = std::make_shared<point_set::PointSet>();
        auto result = snapshot->configure(view);
        if (result == Result::Ok) result = source->adopt(std::move(snapshot), textures());
        if (result != Result::Ok) return result;
        source->vertexRevision = view.vertexRevision;
        source->indexRevision = view.indexRevision;
        std::copy_n(view.pivot, 3, source->pivot.begin());
        ++revision;
    }
    lastTime = time;
    return Result::Ok;
}
}

namespace liberafx {
// Particle Points (docs/design/point-sets-attributes.md): Position (simulation space), Normal =
// direction of travel (+Y at rest), Color, UV0 = (age / life, the particle's random value),
// UV1 = size. Captured after every advance, so readers see the previous frame.
auto CpuParticleWorld::Impl::capturePointSetParticles() -> Result
{
    for (auto& source : pointSets.sources)
    {
        if (!source->particles) continue;
        const cpu_particle_detail::System* system = nullptr;
        for (const auto& candidate : systems)
            if (candidate->id == source->system) system = candidate.get();
        if (!system) return Result::InvalidBinary;
        const auto& data = system->particleData;
        auto& vertices = source->captured;
        vertices.clear();
        for (const auto slot : system->activeIndices)
        {
            auto vertex = LiberaProceduralModelVertex{};
            auto finite = true;
            double speed = 0;
            for (auto lane = 0u; lane < 3; ++lane)
            {
                vertex.position[lane] = static_cast<float>(data.position[lane][slot]);
                speed += data.velocity[lane][slot] * data.velocity[lane][slot];
            }
            speed = std::sqrt(speed);
            for (auto lane = 0u; lane < 3; ++lane)
                vertex.normal[lane] = speed > 0 ? static_cast<float>(data.velocity[lane][slot] / speed) : (lane == 1 ? 1.0f : 0.0f);
            vertex.tangent[0] = 1; vertex.tangent[3] = 1;
            const auto life = data.life[slot];
            vertex.uv[0] = static_cast<float>(life > 0 ? std::clamp(data.age[slot] / life, 0.0, 1.0) : 0.0);
            auto hash = static_cast<std::uint32_t>(data.id[slot] ^ (data.id[slot] >> 32)) * 0x9E3779B1u;
            hash ^= hash >> 15;
            vertex.uv[1] = static_cast<float>(hash >> 8) * (1.0f / 16777216.0f);
            for (auto lane = 0u; lane < 2; ++lane) vertex.uv2[lane] = static_cast<float>(data.size[lane][slot]);
            for (auto lane = 0u; lane < 4; ++lane) vertex.color[lane] = static_cast<float>(data.color[lane][slot]);
            for (auto lane = 0u; lane < 3; ++lane) finite = finite && std::isfinite(vertex.position[lane]) && std::isfinite(vertex.normal[lane]);
            for (auto lane = 0u; lane < 4; ++lane) finite = finite && std::isfinite(vertex.color[lane]) && (lane >= 2 || std::isfinite(vertex.uv2[lane]));
            if (finite) vertices.push_back(vertex);
            if (vertices.size() >= 1000000) break; // point_set's point limit
        }
        auto view = LiberaProceduralModelView{};
        view.vertices = vertices.data();
        view.vertexCount = static_cast<std::uint32_t>(vertices.size());
        auto set = std::make_shared<point_set::PointSet>();
        if (const auto status = set->configure(view); status != Result::Ok) return status;
        if (const auto status = source->adopt(std::move(set), pointSets.textures()); status != Result::Ok) return status;
        ++pointSets.revision;
    }
    return Result::Ok;
}

// Topology Points (docs/design/point-sets-attributes.md): every strip point is a point
// (Position; Color and UV1.x = width from the source; UV0 = (along the strip 0..1, strip index);
// UV1.y = strip index; Tangent = the strip direction; Normal +Y) and every strip segment a
// primitive, so Surface sampling spreads particles evenly along the lines.
auto CpuParticleWorld::Impl::buildPointSetTopologies(const CpuParticleWorld& world, double time) -> Result
{
    constexpr auto page = std::size_t{1024};
    for (auto& source : pointSets.sources)
    {
        if (!source->topology) continue;
        auto& input = source->topologyInput;
        input.clear();
        // More sources than the rule takes: it keeps the first maxParticles.
        const auto limit = std::size_t{source->topologyMax};
        for (auto first = std::size_t{}; first < limit;)
        {
            const auto want = std::min(page, limit - first);
            input.resize(first + want);
            auto written = std::size_t{};
            const auto status = source->topologyKind == 0
                ? world.read(source->system.data(), first, input.data() + first, nullptr, want, written)
                : world.readField(source->topologyKind == 2 ? kLbPointSetTopologySource + source->topologyIndex : source->topologyIndex,
                      first, input.data() + first, nullptr, want, written);
            if (status != Result::Ok) return status;
            first += written;
            input.resize(first);
            if (written < want) break;
        }
        const auto status = libera_ribbon_topology_update(source->topology, time,
            reinterpret_cast<const LiberaCpuParticleSnapshot*>(input.data()), static_cast<std::uint32_t>(input.size()));
        if (status == LIBERA_INSUFFICIENT_WORK) return Result::InsufficientWork;
        if (status != LIBERA_OK) return static_cast<Result>(status);
        const LiberaRibbonPoint* points = nullptr;
        const std::uint32_t* starts = nullptr;
        auto pointCount = std::uint32_t{}, stripCount = std::uint32_t{};
        if (libera_ribbon_topology_strips(source->topology, &points, &pointCount, &starts, &stripCount) != LIBERA_OK)
            return Result::InvalidArgument;
        auto& vertices = source->topologyVertices;
        auto& indices = source->topologyIndices;
        vertices.clear();
        indices.clear();
        for (auto strip = 0u; strip < stripCount; ++strip)
        {
            const auto begin = starts[strip], end = strip + 1 < stripCount ? starts[strip + 1] : pointCount;
            if (begin > end || end > pointCount) return Result::InvalidBinary;
            const auto base = static_cast<std::uint32_t>(vertices.size());
            for (auto index = begin; index < end; ++index)
            {
                const auto& p = points[index];
                auto vertex = LiberaProceduralModelVertex{};
                vertex.position[0] = p.x;
                vertex.position[1] = p.y;
                vertex.position[2] = p.z;
                vertex.normal[1] = 1;
                const auto& from = points[index + 1 < end ? index : (index > begin ? index - 1 : index)];
                const auto& to = points[index + 1 < end ? index + 1 : index];
                const double direction[3] = {double(to.x) - from.x, double(to.y) - from.y, double(to.z) - from.z};
                const auto length = std::hypot(direction[0], direction[1], direction[2]);
                for (auto lane = 0u; lane < 3; ++lane)
                    vertex.tangent[lane] = length > 0 ? static_cast<float>(direction[lane] / length) : (lane == 0 ? 1.0f : 0.0f);
                vertex.tangent[3] = 1;
                vertex.uv[0] = end - begin > 1 ? static_cast<float>(index - begin) / static_cast<float>(end - begin - 1) : 0.0f;
                vertex.uv[1] = static_cast<float>(strip);
                vertex.uv2[0] = p.width;
                vertex.uv2[1] = static_cast<float>(strip);
                vertex.color[0] = p.r;
                vertex.color[1] = p.g;
                vertex.color[2] = p.b;
                vertex.color[3] = p.a;
                vertices.push_back(vertex);
                if (index > begin) indices.insert(indices.end(), {base + (index - begin) - 1, base + (index - begin), base + (index - begin)});
            }
        }
        auto view = LiberaProceduralModelView{};
        view.vertices = vertices.data();
        view.vertexCount = static_cast<std::uint32_t>(vertices.size());
        view.indices = indices.data();
        view.indexCount = static_cast<std::uint32_t>(indices.size());
        auto set = std::make_shared<point_set::PointSet>();
        if (const auto result = set->configure(view, true); result != Result::Ok) return result;
        if (const auto result = source->adopt(std::move(set), pointSets.textures()); result != Result::Ok) return result;
        ++pointSets.revision;
    }
    return Result::Ok;
}

// The GPU block: the World Field pack (or an identity header with no Fields), then the
// Point Sets, located by header word 26. Engines patch the header rows per consumer.
void CpuParticleWorld::Impl::rebuildGpuData()
{
    if (!pointSets.gpu || pointSets.sources.empty())
    {
        gpuFieldData = gpuFieldPack;
        return;
    }
    gpuFieldData = gpuFieldPack;
    if (gpuFieldData.empty())
    {
        gpuFieldData.assign(world_field::kLbPackHeaderWords, 0u);
        gpuFieldData[0] = world_field::kLbPackMagic;
        auto bits = [](float value) { std::uint32_t word; std::memcpy(&word, &value, 4); return word; };
        for (auto row = 0; row < 3; ++row)
        {
            gpuFieldData[2 + row * 4 + row] = bits(1.0f);
            gpuFieldData[14 + row * 4 + row] = bits(1.0f);
        }
    }
    auto sets = std::vector<const point_set::PointSet*>{};
    for (const auto& source : pointSets.sources) sets.push_back(source->set.get());
    gpuFieldData[point_set::kLbGpuBlockWord] = point_set::packGpu(sets.data(), sets.size(), gpuFieldData);
    packedPointSetRevision = pointSets.revision;
    packedPoseRevision = pointSets.poseRevision;
}

// A new pose of a skinned set keeps its geometry and so its place in the block.
void CpuParticleWorld::Impl::patchGpuPoses() noexcept
{
    packedPoseRevision = pointSets.poseRevision;
    if (gpuFieldData.size() <= point_set::kLbGpuBlockWord) return;
    const auto block = gpuFieldData[point_set::kLbGpuBlockWord];
    for (auto index = std::size_t{}; index < pointSets.sources.size(); ++index)
    {
        const auto& set = pointSets.sources[index]->set;
        if (!set || !set->animated()) continue;
        const auto header = block + 1 + point_set::kLbGpuSetWords * index;
        if (header + point_set::kLbGpuSetWords > gpuFieldData.size()) continue;
        if (set->skinned() && gpuFieldData[header + 15] == set->boneCount())
        {
            const auto pose = block + gpuFieldData[header + 14];
            if (pose + std::size_t{set->boneCount()} * 12 <= gpuFieldData.size()) set->writeGpuPose(gpuFieldData.data() + pose);
        }
        if (set->morphCount() && gpuFieldData[header + 19] == set->morphCount())
        {
            const auto weights = block + gpuFieldData[header + 20];
            if (weights + set->morphCount() <= gpuFieldData.size()) set->writeGpuMorphWeights(gpuFieldData.data() + weights);
        }
    }
}
}
