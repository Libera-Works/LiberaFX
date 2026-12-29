#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include "../Math/LbDeterministicMath.h"
#include "../Math/LbRandomMath.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

// GPU particles and GPU topologies as Point Set sources (#140, docs/design/gpu-point-set-sources.md). publishParticles and
// publishTopology are the C++ reference of the shader modules GpuPointSetParticles and GpuPointSetTopology: same chunks,
// same order, float arithmetic. Keep them in step with the .lsl files.
namespace liberafx::gpu_point_set {
namespace lb_gpu_point_set_source_detail {
auto bits(float value) noexcept -> std::uint32_t {
    std::uint32_t word;
    std::memcpy(&word, &value, 4);
    return word;
}

auto real(std::uint32_t word) noexcept -> float {
    float value;
    std::memcpy(&value, &word, 4);
    return value;
}

auto finite(const float* values, int count) noexcept -> bool {
    for (auto i = 0; i < count; ++i)
        if (!std::isfinite(values[i])) return false;
    return true;
}

// Writes point `index` of a region with capacity `capacity`: lanes in column order (3, 3, 4, 2, 2, 4).
void writePoint(std::uint32_t* region, std::uint32_t capacity, std::uint32_t index, const float* position, const float* normal,
    const float* tangent, const float* uv0, const float* uv1, const float* color) noexcept {
    const float* sources[] = {position, normal, tangent, uv0, uv1, color};
    static constexpr std::uint32_t widths[] = {3, 3, 4, 2, 2, 4};
    for (auto column = 0u; column < 6; ++column)
        for (auto lane = 0u; lane < widths[column]; ++lane)
            region[kLbRegionHeaderWords + kLbColumnStart[column] * capacity + index * widths[column] + lane] = bits(sources[column][lane]);
}

auto liveParticle(const gpu::LbGpuParticleValues& p) noexcept -> bool {
    return p.alive && finite(p.position, 3) && finite(p.velocity, 3) && finite(p.color, 4) && finite(p.size, 2);
}

// The topology's kept points: what was built, inside its buffers and the region.
auto keptPoints(std::uint32_t built, std::uint32_t pointCapacity, std::uint32_t pointLimit) noexcept -> std::uint32_t {
    return std::min({built, pointCapacity, pointLimit});
}

auto keptSegment(std::uint32_t start, std::uint32_t kept) noexcept -> bool {
    return start != kLbDroppedSegment && start < kept && start + 1 < kept;
}

auto segmentLength(const TopologyPoint* points, std::uint32_t start) noexcept -> float {
    const auto& a = points[start].positionWidth;
    const auto& b = points[start + 1].positionWidth;
    const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}
} // namespace lb_gpu_point_set_source_detail
using namespace lb_gpu_point_set_source_detail;

auto particleRandom(std::uint32_t seed) noexcept -> float {
    return math::particleRandom(seed);
}

auto particleVertex(const double* position, const double* velocity, double age, double life, std::uint32_t key, const double* size,
    const double* color, LiberaProceduralModelVertex& out) noexcept -> bool {
    out = {};
    double speed = 0;
    for (auto lane = 0u; lane < 3; ++lane) {
        out.position[lane] = static_cast<float>(position[lane]);
        speed += velocity[lane] * velocity[lane];
    }
    speed = std::sqrt(speed);
    for (auto lane = 0u; lane < 3; ++lane)
        out.normal[lane] = speed > 0 ? static_cast<float>(velocity[lane] / speed) : (lane == 1 ? 1.0f : 0.0f);
    out.tangent[0] = 1;
    out.tangent[3] = 1;
    out.uv[0] = static_cast<float>(life > 0 ? std::clamp(age / life, 0.0, 1.0) : 0.0);
    out.uv[1] = particleRandom(key);
    for (auto lane = 0u; lane < 2; ++lane) out.uv2[lane] = static_cast<float>(size[lane]);
    for (auto lane = 0u; lane < 4; ++lane) out.color[lane] = static_cast<float>(color[lane]);
    return finite(out.position, 3) && finite(out.normal, 3) && finite(out.color, 4) && finite(out.uv2, 2);
}

auto topologyLines(const LiberaRibbonPoint* points, std::uint32_t pointCount, const std::uint32_t* starts, std::uint32_t stripCount,
    std::vector<LiberaProceduralModelVertex>& vertices, std::vector<std::uint32_t>& indices) -> Result {
    vertices.clear();
    indices.clear();
    for (auto strip = 0u; strip < stripCount; ++strip) {
        const auto begin = starts[strip], end = strip + 1 < stripCount ? starts[strip + 1] : pointCount;
        if (begin > end || end > pointCount) return Result::InvalidBinary;
        const auto base = static_cast<std::uint32_t>(vertices.size());
        for (auto index = begin; index < end; ++index) {
            const auto& p = points[index];
            auto vertex = LiberaProceduralModelVertex{};
            vertex.position[0] = p.x;
            vertex.position[1] = p.y;
            vertex.position[2] = p.z;
            vertex.normal[1] = 1;
            const auto& from = points[index + 1 < end ? index : (index > begin ? index - 1 : index)];
            const auto& to = points[index + 1 < end ? index + 1 : index];
            const double direction[3] = {double(to.x) - from.x, double(to.y) - from.y, double(to.z) - from.z};
            const auto length = liberafx::math::deterministic::hypot(direction[0], direction[1], direction[2]);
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
    return Result::Ok;
}

void publishParticles(const void* particles, std::uint32_t slots, std::uint32_t points, std::vector<std::uint32_t>& region,
    std::uint32_t events, std::uint32_t layout) {
    const auto kinds = eventKinds(events);
    const auto links = kinds == kLbEventLinks, values = !links && publishColumns(events) != 0;
    region.assign(regionWords(points, 0, publishColumns(events)), 0u);
    // Count, Scan and Write of the shader: chunks of kLbChunk slots, each written from its running offset.
    auto written = std::uint32_t{};
    for (auto slot = 0u; slot < slots; ++slot) {
        const auto p = gpu::readGpuParticle(particles, slot, layout);
        if (!liveParticle(p)) continue;
        if (links ? slot < slots / kLbLinkEventCopies * kLbEventCopies : kinds != 0 && (kinds & (slot < slots / 2 ? 2u : 1u)) == 0) continue;
        const auto names = events >> kLbPublishNames & 0xffu;
        if (names != 0 && !links && slot < slots / 2 && (gpu::gpuEventNames(particles, slot) & names) == 0) continue;
        if (written < points) {
            const auto* velocity = p.velocity;
            const auto speed = std::sqrt(velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]);
            float normal[3] = {0, 1, 0};
            if (speed > 0)
                for (auto lane = 0; lane < 3; ++lane) normal[lane] = velocity[lane] / speed;
            const float tangent[4] = {1, 0, 0, 1};
            // An event copy has the part of its life in its Age already (LiberaEventCopy), a broken link its stretch.
            const float along = kinds != 0 ? p.age : p.lifetime > 0 ? std::clamp(p.age / p.lifetime, 0.0f, 1.0f) : 0.0f;
            const float uv0[2] = {along, particleRandom(p.seed)};
            writePoint(region.data(), points, written, p.position, normal, tangent, uv0, p.size, p.color);
            if (links) {
                const auto ends = kLbRegionHeaderWords + kLbPointWords * points + 4 * written;
                region[ends] = bits(p.lifetime);
                region[ends + 4 * points] = bits(p.rotation);
            }
            if (values)
                for (auto lane = 0u; lane < 3; ++lane) region[kLbRegionHeaderWords + kLbPointWords * points + kLbUserColumnWords * written + lane] = bits(velocity[lane]);
        }
        ++written;
    }
    region[0] = std::min(written, points);
    region[3] = points;
    region[5] = links ? kLbKindLinks : values ? kLbKindValues : kLbKindParticles;
}

void publishTopology(const TopologyPoint* points, std::uint32_t built, const std::uint32_t* segments, std::uint32_t segmentCount,
    std::uint32_t pointCapacity, std::uint32_t pointLimit, std::uint32_t primitiveLimit, std::vector<std::uint32_t>& region) {
    region.assign(regionWords(pointLimit, primitiveLimit), 0u);
    const auto kept = keptPoints(built, pointCapacity, pointLimit);
    // Points: strip numbers count the strip starts up to the point (strips are contiguous runs first..last).
    auto starts = std::uint32_t{};
    for (auto index = 0u; index < kept; ++index) {
        const auto& p = points[index];
        const auto first = bits(p.extra[2]) & 0x7fffffffu; // bit 31: a closed strip (#186)
        auto last = bits(p.extra[3]);
        if (first == index) ++starts;
        last = std::min(last, kept - 1);
        const auto& from = points[index < last ? index : (index > first ? index - 1 : index)].positionWidth;
        const auto& to = points[index < last ? index + 1 : index].positionWidth;
        const float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
        const auto length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float tangent[4] = {length > 0 ? d[0] / length : 1.0f, length > 0 ? d[1] / length : 0.0f,
            length > 0 ? d[2] / length : 0.0f, 1.0f};
        const float normal[3] = {0, 1, 0};
        const auto strip = static_cast<float>(starts == 0 ? 0 : starts - 1);
        const auto span = last > first ? last - first : 0u;
        const float uv0[2] = {span > 0 && index >= first ? static_cast<float>(index - first) / static_cast<float>(span) : 0.0f, strip};
        const float uv1[2] = {p.positionWidth[3], strip};
        writePoint(region.data(), pointLimit, index, p.positionWidth, normal, tangent, uv0, uv1, p.color);
    }
    // Segments: kept ones in buffer order; the running length is the chunk's offset plus its own running sum.
    const auto segmentEnd = std::min(segmentCount, pointCapacity);
    const auto chunkCount = chunks(segmentEnd);
    std::vector<float> chunkLength(chunkCount, 0.0f);
    std::vector<std::uint32_t> chunkKept(chunkCount, 0u);
    for (auto c = 0u; c < chunkCount; ++c)
        for (auto k = c * kLbChunk; k < std::min(segmentEnd, (c + 1) * kLbChunk); ++k)
            if (keptSegment(segments[k], kept)) {
                ++chunkKept[c];
                chunkLength[c] += segmentLength(points, segments[k]);
            }
    auto offset = std::uint32_t{};
    auto running = 0.0f;
    auto total = 0.0f;
    const auto corners = kLbRegionHeaderWords + kLbPointWords * pointLimit;
    const auto table = corners + 3 * primitiveLimit;
    for (auto c = 0u; c < chunkCount; ++c) {
        auto index = offset;
        auto length = running;
        for (auto k = c * kLbChunk; k < std::min(segmentEnd, (c + 1) * kLbChunk); ++k) {
            const auto start = segments[k];
            if (!keptSegment(start, kept)) continue;
            length += segmentLength(points, start);
            if (index < primitiveLimit) {
                region[corners + 3 * index] = start;
                region[corners + 3 * index + 1] = start + 1;
                region[corners + 3 * index + 2] = start + 1;
                region[table + index] = bits(length);
                total = length;
            }
            ++index;
        }
        offset += chunkKept[c];
        running += chunkLength[c];
    }
    region[0] = kept;
    region[1] = std::min(offset, primitiveLimit);
    region[2] = bits(total);
    region[3] = pointLimit;
    region[4] = primitiveLimit;
    region[5] = kLbKindTopology;
}

auto decode(const std::uint32_t* words, std::uint64_t count, std::uint32_t points, std::uint32_t primitives, std::uint32_t kind,
    point_set::PointSet& out, const std::uint32_t* userColumns) -> Result {
    const auto own = kind == kLbKindLinks ? 2u : kind == kLbKindValues ? 1u : 0u;
    if (!words || count != regionWords(points, primitives, own) || words[3] != points || words[4] != primitives || words[5] != kind ||
        words[0] > points || words[1] > primitives || (kind != kLbKindTopology && words[1] != 0) ||
        kind > kLbKindValues || (own != 0 && (!userColumns || std::max(userColumns[0], userColumns[own - 1]) >= point_set::kLbMaxUserColumns)))
        return Result::InvalidArgument;
    try {
        std::vector<LiberaProceduralModelVertex> vertices(words[0]);
        static constexpr std::uint32_t widths[] = {3, 3, 4, 2, 2, 4};
        for (auto index = 0u; index < words[0]; ++index) {
            auto& vertex = vertices[index];
            float* targets[] = {vertex.position, vertex.normal, vertex.tangent, vertex.uv, vertex.uv2, vertex.color};
            for (auto column = 0u; column < 6; ++column)
                for (auto lane = 0u; lane < widths[column]; ++lane) {
                    const auto value = real(words[kLbRegionHeaderWords + kLbColumnStart[column] * points + index * widths[column] + lane]);
                    if (!std::isfinite(value)) return Result::InvalidArgument;
                    targets[column][lane] = value;
                }
        }
        std::vector<std::uint32_t> indices(std::size_t{words[1]} * 3);
        const auto corners = kLbRegionHeaderWords + kLbPointWords * points;
        for (auto index = 0u; index < words[1]; ++index) {
            const auto a = words[corners + 3 * index], b = words[corners + 3 * index + 1], c = words[corners + 3 * index + 2];
            if (a >= words[0] || b >= words[0] || b != c) return Result::InvalidArgument;
            indices[3 * index] = a;
            indices[3 * index + 1] = b;
            indices[3 * index + 2] = c;
        }
        auto view = LiberaProceduralModelView{};
        view.vertices = vertices.data();
        view.vertexCount = words[0];
        view.indices = indices.data();
        view.indexCount = static_cast<std::uint32_t>(indices.size());
        if (const auto status = out.configure(view, kind == kLbKindTopology); status != Result::Ok || own == 0) return status;
        auto columns = std::vector<std::vector<float>>(std::max(userColumns[0], userColumns[own - 1]) + std::size_t{1});
        for (auto end = 0u; end < own; ++end) {
            auto& column = columns[userColumns[end]];
            for (auto lane = 0u; lane < 4 * words[0]; ++lane) {
                column.push_back(real(words[corners + 4 * points * end + lane]));
                if (!std::isfinite(column.back())) return Result::InvalidArgument;
            }
        }
        return out.setUserColumns(std::move(columns));
    } catch (const std::bad_alloc&) {
        return Result::InsufficientWork;
    }
}
}
