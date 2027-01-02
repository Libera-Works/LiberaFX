#include "LbCpuParticlesInternal.h"
#include "../Package/LbPackageLibraries.h"
#include "../Package/LbBake.h"
#include "../Vm/LbValueNoteTexts.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

namespace liberafx::cpu_particle_detail {
namespace cpu_particle_point_sets_detail {
constexpr std::uint32_t kMaxPointSets = 64;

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

// A topology rule (LiberaRibbonTopologyDesc, field by field), validated by libera_ribbon_topology_create. A neighbour rule (3 to 5) ends
// with a u32 (#524): LIBERA_RIBBON_JOIN_*, and from bit 2 the Custom slot that is the group.
auto readTopology(const std::uint8_t*& cursor, std::size_t& left, LiberaRibbonTopologyDesc& desc, std::uint32_t& joinSlot) noexcept -> bool {
    float center[3]{};
    auto ok = readU32(cursor, left, desc.rule) && readU32(cursor, left, desc.trailPoints) &&
        readF64(cursor, left, desc.maxAge) && readF32(cursor, left, desc.maxSegment) && readU32(cursor, left, desc.maxParticles) &&
        readF32(cursor, left, desc.tailWidth) && readF32(cursor, left, desc.tailAlpha) && readF32(cursor, left, desc.minDistance) &&
        readU32(cursor, left, desc.subdivisions) && readF32(cursor, left, center[0]) && readF32(cursor, left, center[1]) &&
        readF32(cursor, left, center[2]) && readF32(cursor, left, desc.radius) && readU32(cursor, left, desc.maxNeighbors) &&
        readF32(cursor, left, desc.maxDistance) && readU32(cursor, left, desc.metric) && readU32(cursor, left, desc.falloff) &&
        readU32(cursor, left, desc.aggregate) && readU32(cursor, left, desc.passes) && readF32(cursor, left, desc.blendWeight) &&
        readU32(cursor, left, desc.includeSelf) && readF32(cursor, left, desc.filterLength) &&
        readU32(cursor, left, desc.closed);
    // #409 the curve shares the word of the pieces: u16 pieces, u16 LIBERA_RIBBON_CURVE_* (0 for a rule without one).
    desc.curve = desc.subdivisions >> 16;
    desc.subdivisions &= 0xFFFFu;
    desc.centerX = center[0];
    desc.centerY = center[1];
    desc.centerZ = center[2];
    if (ok && desc.rule >= LIBERA_RIBBON_TOPOLOGY_SPATIAL && desc.rule <= LIBERA_RIBBON_TOPOLOGY_PROPAGATION)
    {
        auto join = std::uint32_t{};
        ok = readU32(cursor, left, join);
        desc.joinGroup = join & 3u;
        joinSlot = join >> 2;
    }
    return ok;
}

// World Field tags (the CPU package's tag rule): u32 count <= 64, then u32-length names of [A-Za-z0-9_.].
auto readTags(const std::uint8_t*& cursor, std::size_t& left, world_field::TagList& tags) -> bool {
    auto count = std::uint32_t{};
    if (!readU32(cursor, left, count) || count > 64) return false;
    for (auto index = 0u; index < count; ++index) {
        auto length = std::uint32_t{};
        if (!readU32(cursor, left, length) || length == 0 || length > 256 || length > left) return false;
        for (auto i = 0u; i < length; ++i) {
            const auto c = cursor[i];
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.')) return false;
        }
        tags.add({reinterpret_cast<const char*>(cursor), length});
        cursor += length;
        left -= length;
    }
    return true;
}

// After the tags: u8 bits, 2: f32 Merge Distance (#479); 1: u8 attribute, u8 lane, f32 low, f32 high (Point Set Weight); attribute 6
// (bone groups) and 7 (#101 material sections) are followed by u32 count <= 256 names (u32 length <= 256, UTF-8).
auto readWeighting(const std::uint8_t*& cursor, std::size_t& left, PointSetSource& source) -> bool;

// #183 after the rule: u8 sorted, then (when 1) u8 key, u8 axis, u8 descending, u8 strips, 3 f32 center, u32 attribute,
// u8 lane, u32 parts, u32 strip attribute, u8 strip lane, f32 strip step (point_set::SortOrder; PointSet::sort checks it).
auto readSort(const std::uint8_t*& cursor, std::size_t& left, PointSetSource& source) -> bool {
    if (left < 1 || *cursor > 1) return false;
    source.sorted = *cursor == 1;
    ++cursor;
    --left;
    if (!source.sorted) return true;
    auto& order = source.sortOrder;
    if (left < 4 || cursor[0] > 4 || cursor[1] > 2 || cursor[2] > 1 || cursor[3] > 2) return false;
    order.key = cursor[0];
    order.axis = cursor[1];
    order.descending = cursor[2] == 1;
    order.strips = cursor[3];
    cursor += 4;
    left -= 4;
    float center[3]{}, step = 0;
    if (!readF32(cursor, left, center[0]) || !readF32(cursor, left, center[1]) || !readF32(cursor, left, center[2]) ||
        !readU32(cursor, left, order.attribute) || left < 1) return false;
    order.lane = *cursor++;
    --left;
    if (!readU32(cursor, left, order.parts) || !readU32(cursor, left, order.stripAttribute) || left < 1) return false;
    order.stripLane = *cursor++;
    --left;
    if (!readF32(cursor, left, step)) return false;
    std::copy_n(center, 3, order.center);
    order.stripStep = step;
    return true;
}

auto readU16(const std::uint8_t*& cursor, std::size_t& left, std::uint32_t& value) -> bool {
    if (left < 2) return false;
    value = std::uint32_t{cursor[0]} | std::uint32_t{cursor[1]} << 8;
    cursor += 2;
    left -= 2;
    return true;
}

// Broken links: the user columns (0-based, two different ones, a u16 each) PointA and PointB go into.
auto readEnds(const std::uint8_t*& cursor, std::size_t& left, PointSetSource& source) -> bool {
    for (auto& column : source.endColumns)
        if (!readU16(cursor, left, column)) return false;
    return source.endColumns[0] != source.endColumns[1] && std::max(source.endColumns[0], source.endColumns[1]) < point_set::kLbMaxUserColumns;
}

// #347 the particle values that a set stores: u16 count, then for each u16 user column (0-based) and u16 value: 0 to 255 the attribute
// slot of Editor/Assets/Gpu/Layout.json, from 256 on a named attribute of the particle. Only Velocity (1) is known.
auto readValues(const std::uint8_t*& cursor, std::size_t& left, PointSetSource& source) -> bool {
    const auto word = [&] {
        const auto value = static_cast<std::uint32_t>(cursor[0] | cursor[1] << 8);
        cursor += 2;
        left -= 2;
        return value;
    };
    if (left < 2) return false;
    const auto count = word();
    if (count > 1 || left < std::size_t{count} * 4) return false;
    if (count == 0) return true;
    source.velocityColumn = word();
    return word() == gpu_point_set::kLbValueVelocity && source.velocityColumn < point_set::kLbMaxUserColumns;
}

// #347 the user column of Velocity: four floats a point, the last one 0.
auto storeVelocity(point_set::PointSet& set, std::uint32_t at, std::vector<float> column) -> Result {
    auto columns = std::vector<std::vector<float>>(at + std::size_t{1});
    columns[at] = std::move(column);
    return set.setUserColumns(std::move(columns));
}

// What a reader's table says of a library: the name of a column of its points, and the user column of this scope.
struct Place
{
    std::string name;
    std::uint32_t column = 0;
};

// #539 after the knots of a curve set (ProceduralCurve.Write): u32 parts, the u32 strips of each, u16 columns (+ 0x8000: they have names,
// in a library); each column a u16 user column (or u8 length and the name), u8 width (+ 128: a place in the part), and 4 f32 a part.
// A named column that `places` does not list is left out; one that it lists is taken from it.
auto readParts(const std::uint8_t*& cursor, std::size_t& left, std::uint32_t strips, std::vector<Place>& places, point_set::CurveParts& parts) -> bool
{
    auto count = std::uint32_t{};
    if (!readU32(cursor, left, count) || count == 0 || count > strips || left / 4 < count)
    {
        return false;
    }
    parts.first.assign(1, 0);
    for (auto part = 0u; part < count; ++part)
    {
        auto own = std::uint32_t{};
        if (!readU32(cursor, left, own) || own == 0 || own > strips - parts.first.back())
        {
            return false;
        }
        parts.first.push_back(parts.first.back() + own);
    }
    const auto byte = [&](std::uint8_t& value)
    {
        if (left == 0)
        {
            return false;
        }
        value = *cursor++;
        --left;
        return true;
    };
    auto columns = std::uint32_t{};
    if (!readU16(cursor, left, columns))
    {
        return false;
    }
    const auto named = (columns & 0x8000u) != 0;
    for (auto i = 0u; i < (columns & 0x7fffu); ++i)
    {
        auto column = point_set::CurveParts::Column{};
        auto target = std::uint32_t{};
        auto length = std::uint8_t{}, width = std::uint8_t{};
        auto wanted = true;
        if (named ? !byte(length) || length == 0 || left < length : !readU16(cursor, left, target))
        {
            return false;
        }
        if (named)
        {
            const auto name = std::string{reinterpret_cast<const char*>(cursor), length};
            cursor += length;
            left -= length;
            const auto found = std::find_if(places.begin(), places.end(), [&](const Place& item) { return item.name == name; });
            wanted = found != places.end();
            if (wanted)
            {
                target = found->column;
                places.erase(found);
            }
        }
        const auto bytes = std::size_t{count} * 4 * sizeof(float);
        if (!byte(width) || (width & 127) == 0 || (width & 127) > 4 || left < bytes)
        {
            return false;
        }
        if (wanted)
        {
            column.column = target;
            column.place = (width & 128) != 0;
            column.values.resize(count);
            std::memcpy(column.values.data(), cursor, bytes);
            parts.columns.push_back(std::move(column));
        }
        cursor += bytes;
        left -= bytes;
    }
    return true;
}

// After the weighting: u32 length and the Point Attributes rule (#106, LFPA; 0 = none), then the sort (readSort), then
// Constrain Points (#193).
auto readSuffix(const std::uint8_t*& cursor, std::size_t& left, PointSetSource& source) -> bool {
    if (!readWeighting(cursor, left, source)) return false;
    auto length = std::uint32_t{};
    if (!readU32(cursor, left, length) || length > left) return false;
    if (length != 0) {
        source.rule = liberafx::point_rule::load(cursor, length);
        cursor += length;
        left -= length;
        source.engineTextures = source.rule && !liberafx::point_rule::textureIdentities(*source.rule).empty();
        if (!source.rule) return false;
    }
    if (!readSort(cursor, left, source)) return false;
    // #193 after the sort: u8 0, or u8 1 and the Constrain Points settings (ConstrainedPoints::read); u8 2 is 1 with a Field.
    if (left < 1 || *cursor > 2) return false;
    const auto constrained = *cursor;
    ++cursor;
    --left;
    if (constrained == 0) return true;
    source.constrained = std::make_unique<ConstrainedPoints>();
    return source.constrained->read(cursor, left, constrained == 2);
}

auto readWeighting(const std::uint8_t*& cursor, std::size_t& left, PointSetSource& source) -> bool {
    if (!readTags(cursor, left, source.tags) || left < 1 || *cursor > 3) return false;
    source.weighted = (*cursor & 1) != 0;
    const auto merged = (*cursor & 2) != 0;
    ++cursor;
    --left;
    if (merged && (!readF32(cursor, left, source.mergeDistance) || !(source.mergeDistance >= 0) || !std::isfinite(source.mergeDistance))) return false;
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
    if (source.weighting.attribute == liberafx::point_set::kLbVolumeWeight) return source.weighting.lane == 0;
    return source.weighting.attribute < 6 && source.weighting.lane < liberafx::point_set::builtInWidth(
               static_cast<liberafx::point_set::Attribute>(source.weighting.attribute));
}

// #153: a procedural Point Set whose model is not animated and whose rule reads no Engine Texture is the same set in
// every host that loads it (it is built once, at load, and never changes), so prepared hosts share one copy instead
// of each holding its points, weights and colours. Keyed by the source's table bytes (definition, tags, weighting,
// rule); the cache holds weak references, so the set goes when the last host does.
std::mutex sharedSetsMutex;
std::unordered_map<std::string, std::weak_ptr<const point_set::PointSet>> sharedSets;
constexpr std::size_t kLbMaxSharedSets = 256;

auto findSharedSet(const std::string& key) -> std::shared_ptr<const point_set::PointSet> {
    const auto lock = std::lock_guard<std::mutex>{sharedSetsMutex};
    const auto found = sharedSets.find(key);
    return found == sharedSets.end() ? nullptr : found->second.lock();
}

void storeSharedSet(const std::string& key, const std::shared_ptr<const point_set::PointSet>& set) {
    const auto lock = std::lock_guard<std::mutex>{sharedSetsMutex};
    if (sharedSets.size() >= kLbMaxSharedSets)
        for (auto item = sharedSets.begin(); item != sharedSets.end();)
            item = item->second.expired() ? sharedSets.erase(item) : std::next(item);
    if (sharedSets.size() < kLbMaxSharedSets) sharedSets[key] = set;
}
} // namespace cpu_particle_point_sets_detail
using namespace cpu_particle_point_sets_detail;

// The table: "LFPS", u32 count, u8 flags (1: GPU particles read them; 2: the 64 bytes of the Owner Matrix rows follow; 4: after
// the sets comes the name of each, u32 length and UTF-8), then per Point Set a
// u8 source: 0 a u32-length procedural model definition, 1 the 16-byte id of a CPU particle
// system of the scope (Particle Points), 11 (#152 Event Points) a u8 event kind mask and that id, 3 an Engine Mesh (a u32-length asset identity the host
// supplies the mesh for), 2 a topology (Topology Points): u8 source kind (0 a
// 16-byte CPU system id, 1 a u32 Field index, 2 a u32 Point Set index), the rule
// (readTopology) and a u32-length custom rule program; 5 a Procedural Spline (#105): u8 type (0 Bezier,
// 1 Catmull-Rom), u8 closed, u32 knots, 16 f32 a knot (point_set::CurveKnot, effect space); 16 bones by slot (#165); then its World
// Field tags. An empty table means the scope has no Point Sets.
auto PointSetLibrary::load(const std::vector<std::uint8_t>& table) -> Result {
    sources.clear();
    gpu = false;
    hasParticles = false;
    hasTopologies = false;
    placed = false;
    movingShapes.clear();
    lastTime = shapeTime = -1;
    if (table.empty()) return Result::Ok;
    const auto* cursor = table.data();
    auto left = table.size();
    auto count = std::uint32_t{};
    if (left < 4 || std::memcmp(cursor, "LFPS", 4) != 0) return Result::InvalidBinary;
    cursor += 4;
    left -= 4;
    if (!readU32(cursor, left, count) || count == 0 || count > kMaxPointSets || left < 1 || *cursor > 7)
        return Result::InvalidBinary;
    gpu = (*cursor & 1) != 0;
    placed = (*cursor & 2) != 0;
    const auto named = (*cursor & 4) != 0;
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
    // One table entry: its source body from (cursor, left), its suffix (tags, weighting, rule, sort, constraint) from
    // (suffix, suffixLeft). They are the same stream except for #215 library sources (kind 17), whose body is the payload
    // the package's library block or a registered library file holds. A library names the columns of its points (#447);
    // places says which user column of this scope each name that the effect reads has.
    auto places = std::vector<Place>{};
    constexpr auto kLbColumnsByName = std::uint32_t{0xffff};
    auto readEntry = [&](std::uint8_t kind, const std::uint8_t*& at, std::size_t& rest, const std::uint8_t*& suffix,
                         std::size_t& suffixLeft) -> Result {
        if (kind == 9 || kind == 10) {
            // #140 GPU Particle Points (9): u32 points; GPU Topology Points (10): u32 points, u32 segments; then u8 flags
            // (1: CPU readers, read back; 2, only on 9: broken links, #193, then u8 the user columns of PointA and PointB;
            // 4, alone and only on 9: spray of water, #399, then the Fluid 3D's name: a u32 length and UTF-8, which nothing reads now);
            // 9 without broken links and spray: the stored values (readValues).
            // The GPU fills a reserved region; `set` is the CPU copy the engine hands back.
            auto source = std::make_unique<PointSetSource>();
            source->gpuSource = kind == 9 ? 1 : 2;
            if (!readU32(at, rest, source->gpuPoints) || (kind == 10 && !readU32(at, rest, source->gpuPrimitives)) ||
                source->gpuPoints == 0 || source->gpuPoints > gpu_point_set::kLbMaxPoints ||
                source->gpuPrimitives > gpu_point_set::kLbMaxPrimitives || (kind == 10 && source->gpuPrimitives == 0) ||
                rest < 1 || *at > (kind == 9 ? 4 : 1))
                return Result::InvalidBinary;
            const auto spray = *at == 4;
            source->gpuReadBack = (*at & 1) != 0;
            source->gpuLinks = (*at & 2) != 0;
            ++at;
            --rest;
            if (spray)
            {
                auto length = std::uint32_t{};
                if (!readU32(at, rest, length) || length == 0 || length > 1024 || length > rest) return Result::InvalidBinary;
                at += length;
                rest -= length;
            }
            if (source->gpuLinks && (source->gpuPoints > gpu_point_set::kLbMaxBrokenLinks || !readEnds(at, rest, *source))) return Result::InvalidBinary;
            if (kind == 9 && !source->gpuLinks && !spray && !readValues(at, rest, *source)) return Result::InvalidBinary;
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto status = empty->configure(LiberaProceduralModelView{}, kind == 10); status != Result::Ok) return status;
            source->set = std::move(empty);
            if (!readSuffix(suffix, suffixLeft, *source) || source->picks() || source->rule || source->sorted || source->constrained)
                return Result::InvalidBinary;
            sources.push_back(std::move(source));
            return Result::Ok;
        }
        if (kind == 8) {
            // #110 Baked Points: u32 length + a Point Set LFBK (bake.md §2.1), built once at load; then u8 count and one
            // u8 user column of the scope for each named column of the LFBK, in its order (#116). A library has
            // kLbColumnsByName for the count and nothing after it.
            auto length = std::uint32_t{};
            if (!readU32(at, rest, length) || length == 0 || length > rest) return Result::InvalidBinary;
            auto data = bake::Data{};
            if (bake::read(at, length, data) != Result::Ok || data.header.kind != bake::Kind::PointSet)
                return Result::InvalidBinary;
            at += length;
            rest -= length;
            auto source = std::make_unique<PointSetSource>();
            source->frozen = true;
            auto built = std::make_shared<point_set::PointSet>();
            if (const auto status = point_set::thaw(data.values.data(), data.header.dims[0], data.indices.data(),
                    static_cast<std::uint32_t>(data.indices.size()), static_cast<std::uint8_t>(data.primitive), *built);
                status != Result::Ok)
                return status == Result::InsufficientWork ? status : Result::InvalidBinary;
            auto named = std::uint32_t{};
            if (!readU16(at, rest, named)) return Result::InvalidBinary;
            const auto byName = named == kLbColumnsByName;
            if (!byName && named != data.columns.size()) return Result::InvalidBinary;
            auto columns = std::vector<std::vector<float>>{};
            for (auto c = std::size_t{}; c < data.columns.size(); ++c) {
                auto column = std::uint32_t{};
                if (byName) {
                    const auto place = std::find_if(places.begin(), places.end(), [&](const Place& item) { return item.name == data.columns[c].name; });
                    if (place == places.end()) continue; // this effect does not read it
                    column = place->column;
                    places.erase(place);
                }
                else if (!readU16(at, rest, column)) return Result::InvalidBinary;
                if (column >= point_set::kLbMaxUserColumns) return Result::InvalidBinary;
                if (columns.size() <= column) columns.resize(column + 1);
                if (!columns[column].empty()) return Result::InvalidBinary; // two names for one column
                const auto& given = data.columns[c];
                columns[column].assign(std::size_t{data.header.dims[0]} * 4, 0.0f);
                for (auto point = std::size_t{}; point < data.header.dims[0]; ++point)
                    std::copy_n(given.values.data() + point * given.width, given.width, columns[column].data() + point * 4);
            }
            if (!columns.empty())
                if (const auto status = built->setUserColumns(std::move(columns)); status != Result::Ok) return status;
            if (!readSuffix(suffix, suffixLeft, *source)) return Result::InvalidBinary;
            if (const auto status = source->adopt(std::move(built), textures()); status != Result::Ok) return status;
            sources.push_back(std::move(source));
            return Result::Ok;
        }
        if (kind == package_libraries::kLbEmptyPointSetSource) { // #581: the slot of a library that cannot be loaded
            places.clear();
            auto source = std::make_unique<PointSetSource>();
            source->frozen = true;
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto status = empty->configure(LiberaProceduralModelView{}); status != Result::Ok) return status;
            if (!readSuffix(suffix, suffixLeft, *source)) return Result::InvalidBinary;
            if (const auto status = source->adopt(std::move(empty), textures()); status != Result::Ok) return status;
            sources.push_back(std::move(source));
            return Result::Ok;
        }
        if (kind == 5) {
            auto knots = std::uint32_t{};
            // u8 type, u8 closed (2: strips follow, #116; + 4: parts follow the knots, #539), u32 knots, [u32 strips, each a u32 knot count
            // and a u8 closed], knots, [readParts].
            if (rest < 2 || at[0] > 1 || (at[1] & 3) == 3 || at[1] > 6) return Result::InvalidBinary;
            const auto type = static_cast<point_set::CurveType>(at[0]);
            const auto stripped = (at[1] & 2) != 0;
            const auto parted = (at[1] & 4) != 0;
            auto counts = std::vector<std::uint32_t>{};
            auto closed = std::vector<std::uint8_t>{static_cast<std::uint8_t>(at[1] & 1)};
            at += 2;
            rest -= 2;
            if (!readU32(at, rest, knots) || knots < 2 || knots > point_set::kLbMaxCurveKnots) return Result::InvalidBinary;
            counts.push_back(knots);
            if (stripped) {
                auto strips = std::uint32_t{};
                if (!readU32(at, rest, strips) || strips < 2 || strips > point_set::kLbMaxStrips || rest / 5 < strips) return Result::InvalidBinary;
                counts.resize(strips);
                closed.resize(strips);
                auto sum = std::uint64_t{};
                for (auto strip = 0u; strip < strips; ++strip) {
                    if (!readU32(at, rest, counts[strip]) || rest < 1 || *at > 1) return Result::InvalidBinary;
                    closed[strip] = *at++;
                    --rest;
                    sum += counts[strip];
                }
                if (sum != knots) return Result::InvalidBinary;
            }
            if (rest < std::size_t{knots} * sizeof(point_set::CurveKnot)) return Result::InvalidBinary;
            std::vector<point_set::CurveKnot> values(knots);
            std::memcpy(values.data(), at, std::size_t{knots} * sizeof(point_set::CurveKnot));
            at += std::size_t{knots} * sizeof(point_set::CurveKnot);
            rest -= std::size_t{knots} * sizeof(point_set::CurveKnot);
            auto source = std::make_unique<PointSetSource>();
            auto curve = std::make_shared<point_set::PointSet>();
            if (const auto status = curve->configureCurves(values.data(), counts.data(), closed.data(),
                    static_cast<std::uint32_t>(counts.size()), type);
                status != Result::Ok)
                return status == Result::NonFinite || status == Result::InvalidArgument ? Result::InvalidBinary : status;
            if (parted) {
                auto parts = point_set::CurveParts{};
                if (!readParts(at, rest, curve->stripCount(), places, parts)) return Result::InvalidBinary;
                if (const auto status = curve->setCurveParts(std::move(parts)); status != Result::Ok)
                    return status == Result::InsufficientWork ? status : Result::InvalidBinary;
            }
            source->curve = true;
            if (!readSuffix(suffix, suffixLeft, *source)) return Result::InvalidBinary;
            if (const auto status = source->adopt(std::move(curve), textures()); status != Result::Ok) return status;
            sources.push_back(std::move(source));
            return Result::Ok;
        }
        if (kind == 12) {
            // #201 Shared Points (docs/design/shared-point-sets.md): u8 names (1..64), each a u32-length UTF-8 shared
            // name; u16 attributes, each a u32-length UTF-8 name, a u16 user column and a u8 conversion
            // (#367, shared_points::AttributeConversion). Empty until the shared
            // effect world supplies the gathered points.
            auto source = std::make_unique<PointSetSource>();
            source->engineMesh = true;
            source->external = 3;
            if (rest < 1 || *at == 0 || *at > shared_points::kLbMaxSharedReadNames) return Result::InvalidBinary;
            const auto names = *at;
            ++at;
            --rest;
            auto key = std::string{};
            auto readText = [&](std::string& out) {
                auto length = std::uint32_t{};
                if (!readU32(at, rest, length) || length == 0 || length > shared_points::kLbMaxSharedNameBytes || length > rest)
                    return false;
                out.assign(reinterpret_cast<const char*>(at), length);
                at += length;
                rest -= length;
                return true;
            };
            for (auto n = 0u; n < names; ++n) {
                auto name = std::string{};
                if (!readText(name) || !shared_points::validName(name.c_str())) return Result::InvalidBinary;
                key += name;
                key += '\x1e';
                source->sharedNames.push_back(sharedName(name));
            }
            auto attributes = std::uint32_t{};
            if (!readU16(at, rest, attributes)) return Result::InvalidBinary;
            key += '\x1d';
            for (auto a = 0u; a < attributes; ++a) {
                auto name = std::string{};
                auto column = std::uint32_t{};
                if (!readText(name) || !readU16(at, rest, column) || column >= point_set::kLbMaxUserColumns || rest < 1 ||
                    *at >= shared_points::kLbAttributeConversions) return Result::InvalidBinary;
                const auto conversion = static_cast<shared_points::AttributeConversion>(*at);
                ++at;
                --rest;
                const auto id = sharedName(name);
                for (const auto& other : source->sharedAttributes)
                    if ((id && other.name == id) || (other.column == column && other.conversion != shared_points::AttributeConversion::Normal &&
                            conversion != shared_points::AttributeConversion::Normal)) return Result::InvalidBinary;
                key += name + '=' + std::to_string(column);
                if (conversion != shared_points::AttributeConversion::None) key += ':' + std::to_string(static_cast<std::uint32_t>(conversion));
                key += ';';
                source->sharedAttributes.push_back({id, column, conversion});
            }
            source->slot = key;
            source->key = pointSetSharedKey(sharedName(key));
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto status = empty->configure(LiberaProceduralModelView{}); status != Result::Ok) return status;
            source->set = std::move(empty);
            if (!readSuffix(suffix, suffixLeft, *source)) return Result::InvalidBinary;
            sources.push_back(std::move(source));
            return Result::Ok;
        }
        if (kind == 16) {
            // #165 Bones and sockets (docs/design/bones.md): u32-length UTF-8 slot; u32-length UTF-8 list, which may be empty; u16
            // the user columns of Alive, Group, Rotation and Velocity (the last two 65535 when nothing reads them); u8 1 for the
            // absolute rotation, 0 for the turn since the rest pose. Empty until the engine gives the bones of its character.
            auto source = std::make_unique<PointSetSource>();
            source->engineMesh = true;
            source->external = 4;
            const auto readText = [&](std::string& text, std::uint32_t least, std::uint32_t most) {
                auto length = std::uint32_t{};
                if (!readU32(at, rest, length) || length < least || length > most || length > rest || std::memchr(at, 0, length)) return false;
                text.assign(reinterpret_cast<const char*>(at), length);
                at += length;
                rest -= length;
                return true;
            };
            auto& bones = source->bones;
            if (!readText(bones.slot, 1, 1024) || !readText(bones.list, 0, bone_points::kLbMaxListBytes)) return Result::InvalidBinary;
            std::uint32_t columns[4] = {};
            for (auto column = 0; column < 4; ++column) {
                if (!readU16(at, rest, columns[column])) return Result::InvalidBinary;
                const auto none = column >= 2 && columns[column] == bone_points::kLbNoColumn;
                if (!none && (columns[column] >= point_set::kLbMaxUserColumns || std::find(columns, columns + column, columns[column]) != columns + column))
                    return Result::InvalidBinary;
            }
            if (rest < 1 || *at > 1) return Result::InvalidBinary;
            bones.columns = {columns[0], columns[1], columns[2], columns[3], *at == 1};
            ++at;
            --rest;
            source->slot = bones.slot;
            bones.name = sharedName(bones.slot);
            source->key = bone_points::setKey(bones);
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto status = empty->configure(LiberaProceduralModelView{}); status != Result::Ok) return status;
            source->set = std::move(empty);
            if (!readSuffix(suffix, suffixLeft, *source)) return Result::InvalidBinary;
            sources.push_back(std::move(source));
            return Result::Ok;
        }
        if (kind == 6 || kind == 7) {
            // Engine Spline (6): u32-length UTF-8 slot, u32 spline index, u32 most splines of the slot.
            // External Points (7): the slot only. Empty until the host supplies them.
            auto length = std::uint32_t{};
            if (!readU32(at, rest, length) || length == 0 || length > 1024 || length > rest) return Result::InvalidBinary;
            auto source = std::make_unique<PointSetSource>();
            source->engineMesh = true;
            source->external = kind == 6 ? 1 : 2;
            source->slot.assign(reinterpret_cast<const char*>(at), length);
            at += length;
            rest -= length;
            if (kind == 6 && (!readU32(at, rest, source->slotIndex) || !readU32(at, rest, source->slotCount) ||
                source->slotCount == 0 || source->slotCount > 64 || source->slotIndex >= source->slotCount))
                return Result::InvalidBinary;
            const auto slot = sharedName(source->slot);
            source->key = kind == 6 ? pointSetCurveKey(slot, source->slotIndex) : pointSetPointsKey(slot);
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto status = empty->configure(LiberaProceduralModelView{}); status != Result::Ok) return status;
            source->set = std::move(empty);
            if (!readSuffix(suffix, suffixLeft, *source)) return Result::InvalidBinary;
            sources.push_back(std::move(source));
            return Result::Ok;
        }
        if (kind == 3 || kind == 4) {
            // Engine Mesh (3) or Skeletal Mesh (4): a u32-length UTF-8 asset identity; empty until the host
            // supplies the mesh (and, for a skeletal mesh, its skin and each pose).
            auto length = std::uint32_t{};
            if (!readU32(at, rest, length) || length == 0 || length > 1024 || length > rest) return Result::InvalidBinary;
            auto source = std::make_unique<PointSetSource>();
            source->engineMesh = true;
            source->skinned = kind == 4;
            source->meshIdentity.assign(reinterpret_cast<const char*>(at), length);
            source->key.name = sharedName(source->meshIdentity);
            at += length;
            rest -= length;
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto status = empty->configure(LiberaProceduralModelView{}); status != Result::Ok) return status;
            source->set = std::move(empty);
            if (!readSuffix(suffix, suffixLeft, *source)) return Result::InvalidBinary;
            sources.push_back(std::move(source));
            return Result::Ok;
        }
        if (kind == 2) {
            auto source = std::make_unique<PointSetSource>();
            // #193: 0x80 = its ◆ links Constraints that can break, u32 which (readBrokenLinks); only particles and Point Sets have one.
            // #350: 0x40 = a Line Velocity Field reads the velocities of its points.
            if (rest < 1 || (*at & 0x3f) > 2 || (*at & 0xbf) == 0x81) return Result::InvalidBinary;
            source->topologyKind = *at & 0x3f;
            if ((*at & 0x40) != 0) source->lineVelocity = std::make_unique<topology::LineVelocity>();
            const auto torn = (*at & 0x80) != 0;
            ++at;
            --rest;
            if (torn && (!readU32(at, rest, source->tear) || source->tear == 0)) return Result::InvalidBinary;
            if (source->topologyKind == 0) {
                if (rest < 16) return Result::InvalidBinary;
                std::copy_n(at, 16, source->system.begin());
                at += 16;
                rest -= 16;
            } else if (!readU32(at, rest, source->topologyIndex) ||
                       (source->topologyKind == 2 && source->topologyIndex >= count)) return Result::InvalidBinary;
            auto desc = LiberaRibbonTopologyDesc{};
            auto programLength = std::uint32_t{};
            if (!readTopology(at, rest, desc, source->joinSlot) || !readU32(at, rest, programLength) || programLength > rest)
                return Result::InvalidBinary;
            source->joinsGroups = desc.joinGroup != 0;
            if (source->joinsGroups && source->topologyKind != 0) return Result::InvalidBinary; // only particles have attributes
            if (libera_ribbon_topology_create(&desc, &source->topology) != LIBERA_OK) return Result::InvalidBinary;
            source->topologyMax = desc.maxParticles;
            if (programLength != 0 &&
                libera_ribbon_topology_set_program(source->topology, at, programLength) != LIBERA_OK) return Result::InvalidBinary;
            if ((programLength != 0) != (desc.rule == LIBERA_RIBBON_TOPOLOGY_CUSTOM)) return Result::InvalidBinary;
            at += programLength;
            rest -= programLength;
            // #479 Surface Edges: u32 the set whose edges join the points.
            if (desc.rule == LIBERA_RIBBON_TOPOLOGY_SURFACE_EDGES && (!readU32(at, rest, source->surface) || source->surface >= count))
                return Result::InvalidBinary;
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto status = empty->configure(LiberaProceduralModelView{}, true); status != Result::Ok) return status;
            source->set = std::move(empty);
            hasTopologies = true;
            if (!readSuffix(suffix, suffixLeft, *source)) return Result::InvalidBinary;
            sources.push_back(std::move(source));
            return Result::Ok;
        }
        if (kind == 14) {
            // 14 #193 Broken links of a constrained Point Set: u32 its index, u16 the user columns of PointA and PointB.
            auto source = std::make_unique<PointSetSource>();
            if (!readU32(at, rest, source->brokenOf) || !readEnds(at, rest, *source)) return Result::InvalidBinary;
            source->events = kLbEventBroken;
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto status = empty->configure(LiberaProceduralModelView{}); status != Result::Ok) return status;
            source->set = std::move(empty);
            if (!readSuffix(suffix, suffixLeft, *source) || source->constrained) return Result::InvalidBinary;
            sources.push_back(std::move(source));
            return Result::Ok;
        }
        if (kind == 1 || kind == 11) {
            // 11 #152 Event Points: u8 event kinds (kLbEvent* mask), u8 the names of the Emit Events (#347), then the system id like Particle Points. Broken links
            // (#193, alone in the mask) have the user columns of PointA and PointB after it, the others the stored values (readValues).
            auto events = std::uint8_t{}, names = kLbAnyEventName;
            if (kind == 11) {
                if (rest < 2 || at[1] == 0 || *at == 0 || (*at != kLbEventBroken && (*at & ~kLbEventKinds) != 0)) return Result::InvalidBinary;
                events = *at;
                names = at[1];
                at += 2;
                rest -= 2;
            }
            if (rest < 16) return Result::InvalidBinary;
            auto source = std::make_unique<PointSetSource>();
            source->particles = true;
            source->events = events;
            source->eventNames = names;
            std::copy_n(at, 16, source->system.begin());
            at += 16;
            rest -= 16;
            if (!(events == kLbEventBroken ? readEnds(at, rest, *source) : readValues(at, rest, *source))) return Result::InvalidBinary;
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto status = empty->configure(LiberaProceduralModelView{}); status != Result::Ok) return status;
            source->set = std::move(empty);
            hasParticles = true;
            if (!readSuffix(suffix, suffixLeft, *source)) return Result::InvalidBinary;
        sources.push_back(std::move(source));
            return Result::Ok;
        }
        // 0 a Procedural Model, 15 (#192) one that reads other sets: u16 how many, the name of this set, then for each slot
        // the u32 index of its set and that one's name. A name is a u32 length and UTF-8, for messages.
        auto read = std::vector<procedural_adapter::PointSetInput>{};
        auto name = std::string{};
        const auto readName = [&](std::string& text) {
            auto bytes = std::uint32_t{};
            if (!readU32(at, rest, bytes) || bytes > 1024 || bytes > rest) return false;
            text.assign(reinterpret_cast<const char*>(at), bytes);
            at += bytes;
            rest -= bytes;
            return true;
        };
        if (kind == 15) {
            auto sets = std::uint32_t{};
            if (!readU16(at, rest, sets) || sets == 0) return Result::InvalidBinary;
            read.resize(sets);
            if (!readName(name)) return Result::InvalidBinary;
            for (auto& input : read)
                if (!readU32(at, rest, input.index) || input.index >= count || !readName(input.name)) return Result::InvalidBinary;
        }
        auto length = std::uint32_t{};
        if (!readU32(at, rest, length) || length == 0 || length > rest)
            return Result::InvalidBinary;
        auto source = std::make_unique<PointSetSource>();
        const auto* entry = at;
        auto definition = procedural_adapter::Definition{};
        // A model of an older converter gives UnsupportedBinary: its effect has to be exported again.
        const auto status = static_cast<Result>(procedural_adapter::decode(at, length, definition));
        if (status == Result::UnsupportedBinary) return status;
        // A model that changes while playing is no Point Set, so it has no rules for each vertex either.
        if (status != Result::Ok || definition.kind != 0 || !definition.vertexRules.empty()) return Result::InvalidBinary;
        at += length;
        rest -= length;
        if (kind == 15) {
            definition.pointSets = std::move(read);
            definition.name = std::move(name);
            definition.isPointSet = true;
            if (procedural_adapter::pointSetProblem(definition) != nullptr) return Result::InvalidBinary;
            auto once = std::vector<bool>(definition.pointSets.size());
            source->followedSlots.resize(once.size());
            for (const auto& step : definition.steps) {
                using geometry_plan::Operation;
                if (step.operation == Operation::Sweep && step.sweep.path == geometry_plan::SweepPath::Given)
                    (step.sweep.moving != 0 ? source->followedSlots : once)[step.sweep.slot] = true;
                if (step.operation == Operation::PointSet) once[step.mesh.slot] = true;
                if (step.operation == Operation::CopyToPoints && step.copies.source == geometry_plan::PointSource::Given)
                    once[step.copies.slot] = true;
            }
            for (auto slot = std::size_t{}; slot < once.size(); ++slot)
                if (once[slot]) source->followedSlots[slot] = false;
            source->reading = std::make_unique<procedural_adapter::Definition>(std::move(definition));
            auto empty = std::make_shared<point_set::PointSet>();
            if (const auto made = empty->configure(LiberaProceduralModelView{}); made != Result::Ok) return made;
            source->set = std::move(empty);
            if (!readSuffix(suffix, suffixLeft, *source)) return Result::InvalidBinary;
            sources.push_back(std::move(source));
            return Result::Ok;
        }
        auto plan = geometry_plan::Plan{};
        if (const auto built = geometry_plan::Plan::create(definition.steps.data(),
                static_cast<std::uint32_t>(definition.steps.size()), {}, plan); built != Result::Ok) return built;
        if (const auto created = geometry_plan::Instance::create(plan, source->model); created != Result::Ok) return created;
        const auto* bodyEnd = at;
        const auto* suffixStart = suffix;
        if (!readSuffix(suffix, suffixLeft, *source)) return Result::InvalidBinary;
        // The body and the suffix are contiguous in the table; a library source's body is the library payload.
        if (definition.counts.changing == 0 && !source->engineTextures) {
            source->sharedKey.assign(reinterpret_cast<const char*>(entry), static_cast<std::size_t>(bodyEnd - entry));
            source->sharedKey.append(reinterpret_cast<const char*>(suffixStart), static_cast<std::size_t>(suffix - suffixStart));
        }
        sources.push_back(std::move(source));
        return Result::Ok;
        };
    for (auto index = 0u; index < count; ++index) {
        if (left < 1 || *cursor > 17) return Result::InvalidBinary;
        const auto kind = *cursor;
        ++cursor;
        --left;
        if (kind == 13) return Result::UnsupportedBinary; // a library before #447: its effect has to be exported again
        if (kind == 17) {
            // #215 Point Set library: the 16-byte content key of a kind 0 / 3 / 5 / 8 source (shared-libraries.md §5.2).
            if (left < 16) return Result::InvalidBinary;
            auto key = std::array<std::uint8_t, 16>{};
            std::copy_n(cursor, 16, key.begin());
            cursor += 16;
            left -= 16;
            // Then u16 count and, for each column of its points that the effect reads, u8 length, the name and u16 the user column.
            auto columnCount = std::uint32_t{};
            if (!readU16(cursor, left, columnCount)) return Result::InvalidBinary;
            places.resize(columnCount);
            for (auto& place : places) {
                const auto length = left < 1 ? std::size_t{} : std::size_t{*cursor};
                if (length == 0 || left < length + 1) return Result::InvalidBinary;
                place.name.assign(reinterpret_cast<const char*>(cursor + 1), length);
                cursor += length + 1;
                left -= length + 1;
                if (!readU16(cursor, left, place.column)) return Result::InvalidBinary;
            }
            auto payload = package_libraries::find(key);
            // A soft library the engine has not registered yet: the world does not start.
            if (!payload) return Result::NotReady;
            const auto* body = payload->data();
            auto bodyLeft = payload->size();
            if (bodyLeft < 1 || (*body != 0 && *body != 3 && *body != 5 && *body != 8 && *body != package_libraries::kLbEmptyPointSetSource))
                return Result::InvalidBinary;
            const auto bodyKind = *body;
            ++body;
            --bodyLeft;
            if (const auto status = readEntry(bodyKind, body, bodyLeft, cursor, left); status != Result::Ok) return status;
            if (bodyLeft != 0 || !places.empty()) return Result::InvalidBinary; // it has not all that the effect reads
            sources.back()->library = payload;
            continue;
        }
        if (const auto status = readEntry(kind, cursor, left, cursor, left); status != Result::Ok) return status;
    }
    if (named)
        for (const auto& source : sources) {
            auto length = std::uint32_t{};
            if (!readU32(cursor, left, length) || length > left) return Result::InvalidBinary;
            source->name.assign(reinterpret_cast<const char*>(cursor), length);
            cursor += length;
            left -= length;
        }
    for (const auto& source : sources) {
        hasConstrained = hasConstrained || source->constrained != nullptr;
        if (source->constrained) addMovingShapes(source->constrained->core.shapes);
        if (source->brokenOf != UINT32_MAX) {
            if (source->brokenOf >= sources.size() || !sources[source->brokenOf]->constrained) return Result::InvalidBinary;
            sources[source->brokenOf]->constrained->core.recordBreaks = true;
        }
        if (source->particles || source->topology || source->gpuSource || source->events != 0) source->unfilled = source->set;
    }
    if (left != 0 || !orderReaders()) return Result::InvalidBinary;
    const auto status = refresh(0);
    loaded = status == Result::Ok;
    return status;
}

auto PointSetLibrary::playsOn(Result status) noexcept -> Result {
    if (!loaded || (status != Result::NonFinite && status != Result::InvalidArgument)) return status;
    if (!toldPoints && messages) {
        toldPoints = true;
        try { messages->add(value_notes::kLbPoints.text); }
        catch (const std::bad_alloc&) {}
    }
    return Result::Ok;
}

auto PointSetLibrary::orderReaders() -> bool {
    auto left = std::vector<std::uint32_t>{};
    for (auto index = 0u; index < sources.size(); ++index)
        if (sources[index]->reading) left.push_back(index);
    const auto waits = [&](std::uint32_t index) {
        const auto& inputs = sources[index]->reading->pointSets;
        return std::any_of(inputs.begin(), inputs.end(), [&](const auto& input) {
            return std::find(left.begin(), left.end(), input.index) != left.end();
        });
    };
    while (!left.empty()) {
        const auto next = std::find_if(left.begin(), left.end(), [&](std::uint32_t index) { return !waits(index); });
        if (next == left.end()) return false;
        readers.push_back(*next);
        left.erase(next);
    }
    return true;
}

// The set of a model that was built: its vertices, and the attributes they have from the Point Sets and the Copy to Points in it.
static auto takeModel(point_set::PointSet& set, const geometry_plan::Instance& model) -> Result {
    if (const auto status = set.configure(model.view()); status != Result::Ok) return status;
    auto columns = model.userColumns();
    return columns.empty() ? Result::Ok : set.setUserColumns(std::move(columns));
}

// The model is built when its sets have points, and again when one of them is replaced. Without them, and when it cannot be
// built with them, its set is empty, as an engine mesh that is not there yet.
auto PointSetLibrary::refreshReader(PointSetSource& source, double time) -> Result {
    const auto& inputs = source.reading->pointSets;
    auto replaced = !source.reader;
    auto moved = false;
    source.readSets.resize(inputs.size());
    for (auto slot = std::size_t{}; slot < inputs.size(); ++slot) {
        const auto& set = sources[inputs[slot].index]->set;
        if (source.readSets[slot] == set) continue;
        (source.followedSlots[slot] ? moved : replaced) = true;
        source.readSets[slot] = set;
    }
    if (!replaced && !moved && time == lastTime) return Result::Ok;
    if (replaced) {
        source.reader = std::make_unique<procedural_adapter::Resource>(*source.reading);
        if (const auto status = source.reader->initialize(); status != LIBERA_OK) return static_cast<Result>(status);
    }
    const auto read = [&](std::uint32_t index, point_set::PointSet& set) {
        set = *sources[index]->set;
        return set.count(point_set::Domain::Point) != 0;
    };
    auto dirty = false;
    if (const auto status = source.reader->update({}, time, dirty, read); status != LIBERA_OK) return static_cast<Result>(status);
    // Only why it cannot be built: the host tells about a mesh that is missing.
    if (auto text = source.reader->takeMessage(); messages && source.reader->refused() && !text.empty()) messages->add(std::move(text));
    if (!dirty && !replaced) return Result::Ok;
    auto view = LiberaProceduralModelView{};
    if (const auto status = source.reader->view(view); status != LIBERA_OK) return static_cast<Result>(status);
    auto snapshot = std::make_shared<point_set::PointSet>();
    auto status = takeModel(*snapshot, source.reader->model());
    if (status == Result::Ok) status = source.adopt(std::move(snapshot), textures());
    if (status == Result::Ok) ++revision;
    return status;
}

auto PointSetLibrary::restart() -> Result {
    for (auto& source : sources) {
        source->eventTotal = 0;
        source->eventsBefore = nullptr;
        source->captured.clear();
        if (source->constrained) source->constrained->restart(*source);
        if (source->topology) libera_ribbon_topology_reset(source->topology);
        if (source->lineVelocity) source->lineVelocity->reset();
        source->lineVelocities.clear();
        // A model along a moving spline keeps its last pose, and the corners and ends of its first one (#429). The next life
        // has a first pose of its own, so refresh makes the model again.
        if (std::find(source->followedSlots.begin(), source->followedSlots.end(), true) != source->followedSlots.end()) source->reader.reset();
        if (!source->unfilled) continue;
        source->set = source->unfilled;
        source->raw.reset();
    }
    droppedEvents = 0;
    ++revision;
    // An animated model has the shape of the last life's end: the one at time 0 again.
    lastTime = shapeTime = -1;
    return refresh(0);
}

auto PointSetLibrary::captureEvents(PointSetSource& source, const std::vector<EventPoint>& events) -> Result {
    auto& vertices = source.captured;
    vertices.clear();
    for (const auto& event : events)
        if (source.holds(event)) vertices.push_back(event.vertex);
    source.eventTotal += static_cast<double>(vertices.size());
    auto view = LiberaProceduralModelView{};
    view.vertices = vertices.data();
    view.vertexCount = static_cast<std::uint32_t>(vertices.size());
    auto set = source.spare.take();
    if (const auto status = set->configure(view); status != Result::Ok) return status;
    if (source.events == kLbEventBroken) {
        auto columns = std::vector<std::vector<float>>(std::max(source.endColumns[0], source.endColumns[1]) + std::size_t{1});
        for (auto end = 0u; end < 2; ++end) {
            auto& column = columns[source.endColumns[end]];
            column.assign(vertices.size() * 4, 0.0f);
            auto point = std::size_t{};
            for (const auto& event : events)
                if (source.holds(event)) column[point++ * 4] = event.ends[end];
        }
        if (const auto status = set->setUserColumns(std::move(columns)); status != Result::Ok) return status;
    } else if (source.storesVelocity()) {
        auto column = std::vector<float>{};
        column.reserve(vertices.size() * 4);
        for (const auto& event : events)
            if (source.holds(event)) column.insert(column.end(), {event.velocity[0], event.velocity[1], event.velocity[2], 0.0f});
        if (const auto status = storeVelocity(*set, source.velocityColumn, std::move(column)); status != Result::Ok) return status;
    }
    source.eventsBefore = source.set;
    if (const auto status = source.adopt(std::move(set), textures()); status != Result::Ok) return status;
    ++revision;
    return Result::Ok;
}

// #102 a new Engine Texture: colour again (and weigh again) a set whose rule reads textures, from the set before the rule.
// Engine mesh sets are coloured again by refreshMesh when their mesh changed too.
auto PointSetLibrary::refreshTextures(PointSetSource& source) -> Result {
    if (!source.engineTextures || source.textureRevision == (*meshes)->textureRevision) return Result::Ok;
    source.textureRevision = (*meshes)->textureRevision;
    if (!source.raw) return Result::Ok;
    if (const auto status = source.adopt(std::make_shared<point_set::PointSet>(*source.raw), textures()); status != Result::Ok) return status;
    ++revision;
    return Result::Ok;
}

// Engine meshes change only when the host publishes a new snapshot.
auto PointSetLibrary::refreshMesh(PointSetSource& source) -> Result {
    if (!source.engineMesh || source.meshRevision == (*meshes)->revision) return Result::Ok;
    source.meshRevision = (*meshes)->revision;
    auto found = std::shared_ptr<const point_set::PointSet>{};
    for (const auto& [key, set] : (*meshes)->sets)
        if (key == source.key) found = set;
    if (found == source.set) return Result::Ok;
    if (!found) {
        auto empty = std::make_shared<point_set::PointSet>();
        if (const auto status = empty->configure(LiberaProceduralModelView{}); status != Result::Ok) return status;
        found = std::move(empty);
    }
    if (source.engineTextures) source.raw = found;
    // Same geometry, new pose: the GPU block needs only its pose words rewritten.
    // #183: a sorted set owns its geometry, so a new pose sorts the posed copy again.
    const auto poseOnly = !source.sorted && source.set && found->animated() && found->geometry() == source.set->geometry();
    if (source.picks() || source.rule || source.sorted) {
        // The host's mesh is shared: colour and weigh a copy (a new pose keeps the colours and weights already made).
        auto copy = std::make_shared<point_set::PointSet>(*found);
        if (source.rule && !(poseOnly && copy->shareColors(*source.set)))
            if (const auto status = point_rule::apply(*source.rule, *copy, textures()); status != Result::Ok) return status;
        if (source.sorted)
            if (const auto status = copy->sort(source.sortOrder); status != Result::Ok) return status;
        if (const auto status = source.choose(*copy, poseOnly ? source.set.get() : nullptr); status != Result::Ok) return status;
        found = std::move(copy);
    }
    source.set = std::move(found);
    ++(poseOnly ? poseRevision : revision);
    return Result::Ok;
}

auto PointSetLibrary::refreshModel(PointSetSource& source, double time) -> Result {
    if (source.reading || source.particles || source.topology || source.engineMesh || source.curve || source.frozen || source.gpuSource ||
        source.brokenOf != UINT32_MAX) return Result::Ok;
    auto changed = std::uint32_t{};
    if (const auto status = source.model.evaluate(nullptr, 0, time, changed); status != Result::Ok) return status;
    const auto view = source.model.view();
    if (source.set && view.vertexRevision == source.vertexRevision && view.indexRevision == source.indexRevision &&
        std::equal(source.pivot.begin(), source.pivot.end(), view.pivot))
        return Result::Ok;
    auto shared = source.sharedKey.empty() ? nullptr : findSharedSet(source.sharedKey);
    if (shared) {
        source.set = std::move(shared);
    } else {
        // A shared set is read by other effects too, for as long as they like.
        auto snapshot = source.sharedKey.empty() ? source.spare.take() : std::make_shared<point_set::PointSet>();
        auto result = takeModel(*snapshot, source.model);
        if (result == Result::Ok) result = source.adopt(std::move(snapshot), textures());
        if (result != Result::Ok) return result;
        if (!source.sharedKey.empty()) storeSharedSet(source.sharedKey, source.set);
    }
    source.vertexRevision = view.vertexRevision;
    source.indexRevision = view.indexRevision;
    std::copy_n(view.pivot, 3, source.pivot.begin());
    ++revision;
    return Result::Ok;
}

auto PointSetLibrary::refresh(double time) -> Result {
    if (meshes && *meshes) {
        for (auto& source : sources)
            if (const auto status = playsOn(refreshTextures(*source)); status != Result::Ok) return status;
        for (auto& source : sources)
            if (const auto status = playsOn(refreshMesh(*source)); status != Result::Ok) return status;
    }
    if (time != lastTime)
        for (auto& source : sources)
            if (const auto status = playsOn(refreshModel(*source, time)); status != Result::Ok) return status;
    for (const auto index : readers)
        if (const auto status = playsOn(refreshReader(*sources[index], time)); status != Result::Ok) return status;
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
    for (auto& source : pointSets->sources)
        if (source->particles)
            if (const auto status = pointSets->playsOn(capturePointSetSource(*source)); status != Result::Ok) return status;
    // Every source has read this advance's events: the next advance records its own.
    for (auto& system : systems) system->eventPoints.clear();
    return Result::Ok;
}

auto CpuParticleWorld::Impl::capturePointSetSource(cpu_particle_detail::PointSetSource& source) -> Result
{
    cpu_particle_detail::System* system = nullptr;
    for (const auto& candidate : systems)
        if (candidate->id == source.system) system = candidate.get();
    if (!system) return Result::InvalidBinary;
    // #152 Event Points: this advance's events of the kinds the set reads, in the order they happened.
    if (source.events != 0) return pointSets->captureEvents(source, system->eventPoints);
    const auto& data = system->particleData;
    auto& vertices = source.captured;
    vertices.clear();
    const auto storesVelocity = source.storesVelocity();
    auto velocities = std::vector<float>{};
    // The live particles are the first `live` active indices (the rest of the table is stale).
    for (auto index = std::size_t{}; index < system->live; ++index)
    {
        const auto slot = system->activeIndices[index];
        // #140: the same point a GPU particle becomes (gpu_point_set::particleVertex, GpuPointSetParticles.lsl).
        const double position[3] = {data.position[0][slot], data.position[1][slot], data.position[2][slot]};
        const double velocity[3] = {data.velocity[0][slot], data.velocity[1][slot], data.velocity[2][slot]};
        const double size[2] = {data.size[0][slot], data.size[1][slot]};
        const double color[4] = {data.color[0][slot], data.color[1][slot], data.color[2][slot], data.color[3][slot]};
        auto vertex = LiberaProceduralModelVertex{};
        const auto finite = gpu_point_set::particleVertex(position, velocity, data.age[slot], data.life[slot],
            math::particleSeed(system->seed, data.id[slot]), size, color, vertex);
        if (finite) vertices.push_back(vertex);
        if (finite && storesVelocity)
            velocities.insert(velocities.end(), {static_cast<float>(velocity[0]), static_cast<float>(velocity[1]), static_cast<float>(velocity[2]), 0.0f});
        if (vertices.size() >= 1000000) break; // point_set's point limit
    }
    auto view = LiberaProceduralModelView{};
    view.vertices = vertices.data();
    view.vertexCount = static_cast<std::uint32_t>(vertices.size());
    auto set = source.spare.take();
    if (const auto status = set->configure(view); status != Result::Ok) return status;
    if (storesVelocity)
        if (const auto status = cpu_particle_detail::storeVelocity(*set, source.velocityColumn, std::move(velocities)); status != Result::Ok) return status;
    if (const auto status = source.adopt(std::move(set), pointSets->textures()); status != Result::Ok) return status;
    ++pointSets->revision;
    return Result::Ok;
}

// #350: the velocity of every point the rule joins, as the rule's values of this update (a Trail keeps those of the
// moment it lays a point). A point without an earlier place takes its particle's Velocity.
auto CpuParticleWorld::Impl::measureLineVelocities(cpu_particle_detail::PointSetSource& source, double time) -> Result
{
    auto& measure = *source.lineVelocity;
    const auto& input = source.topologyInput;
    measure.update(time, input.data(), input.size());
    if (source.topologyKind == 0 && !measure.born().empty())
        for (const auto& system : systems)
        {
            if (system->id != source.system) continue;
            const auto& data = system->particleData;
            // The input is the system's live particles in the order of activeIndices (CpuParticleWorld::read).
            for (std::size_t place = 0; place < measure.born().size(); ++place)
            {
                const auto slot = system->activeIndices[measure.born()[place]];
                const double velocity[3] = {data.velocity[0][slot], data.velocity[1][slot], data.velocity[2][slot]};
                measure.setBorn(place, velocity);
            }
            break;
        }
    return libera_ribbon_topology_set_values(source.topology, measure.values().data(), static_cast<std::uint32_t>(input.size()),
               topology::LineVelocity::kStride) == LIBERA_OK ? Result::Ok : Result::InvalidArgument;
}

// Topology Points (docs/design/point-sets-attributes.md): every strip point is a point
// (Position; Color and UV1.x = width from the source; UV0 = (along the strip 0..1, strip index);
// UV1.y = strip index; Tangent = the strip direction; Normal +Y) and every strip segment a
// primitive, so Surface sampling spreads particles evenly along the lines.
auto CpuParticleWorld::Impl::buildPointSetTopologies(const CpuParticleWorld& world, double time) -> Result
{
    for (auto& source : pointSets->sources)
        if (source->topology && !source->linksOnly)
            if (const auto status = pointSets->playsOn(buildPointSetTopology(world, *source, time)); status != Result::Ok) return status;
    return Result::Ok;
}

auto CpuParticleWorld::Impl::buildPointSetTopology(const CpuParticleWorld& world, cpu_particle_detail::PointSetSource& source, double time) -> Result
{
    constexpr auto page = std::size_t{1024};
    auto& input = source.topologyInput;
    input.clear();
    // More sources than the rule takes: it keeps the first maxParticles.
    const auto limit = std::size_t{source.topologyMax};
    const auto timed = libera_ribbon_topology_reads_timing(source.topology) != 0; // #98
    for (auto first = std::size_t{}; first < limit;)
    {
        const auto want = std::min(page, limit - first);
        input.resize(first + want);
        if (timed) source.timing.resize(first + want);
        auto* timing = timed ? source.timing.data() + first : nullptr;
        auto written = std::size_t{};
        const auto status = source.topologyKind == 0
            ? world.read(source.system.data(), first, input.data() + first, timing, want, written)
            : world.readField(source.topologyKind == 2 ? kLbPointSetTopologySource + source.topologyIndex : source.topologyIndex,
                  first, input.data() + first, timing, want, written);
        if (status != Result::Ok) return status;
        first += written;
        input.resize(first);
        if (written < want) break;
    }
    if (source.tear != 0)
    {
        const auto read = world.readBrokenLinks(source.system.data(), source.topologyKind == 2
            ? static_cast<std::int64_t>(kLbPointSetTopologySource + source.topologyIndex) : -1, source.tear, source.tornPairs);
        if (read != Result::Ok) return read;
        if (libera_ribbon_topology_set_broken_links(source.topology, source.tornPairs.data(),
                static_cast<std::uint32_t>(source.tornPairs.size() / 2)) != LIBERA_OK) return Result::InsufficientWork;
    }
    if (const auto joined = pointSets->updateSurface(source); joined != Result::Ok) return joined;
    if (source.lineVelocity)
        if (const auto measured = measureLineVelocities(source, time); measured != Result::Ok) return measured;
    if (source.joinsGroups)
    {
        source.groups.resize(input.size());
        auto read = std::size_t{};
        if (!input.empty())
            if (const auto status = world.readMaterialCustom(source.system.data(), 0, &source.joinSlot, 1, source.groups.data(), input.size(), read);
                status != Result::Ok || read != input.size()) return status != Result::Ok ? status : Result::InvalidBinary;
        if (const auto status = libera_ribbon_topology_set_groups(source.topology, source.groups.data(), static_cast<std::uint32_t>(read));
            status != LIBERA_OK) return static_cast<Result>(status);
    }
    if (timed)
    {
        static_assert(sizeof(CpuParticleTiming) == sizeof(LiberaCpuParticleTiming));
        if (const auto given = libera_ribbon_topology_set_timing(source.topology,
                reinterpret_cast<const LiberaCpuParticleTiming*>(source.timing.data()), static_cast<std::uint32_t>(input.size())); given != LIBERA_OK)
            return static_cast<Result>(given);
    }
    const auto status = libera_ribbon_topology_update(source.topology, time,
        reinterpret_cast<const LiberaCpuParticleSnapshot*>(input.data()), static_cast<std::uint32_t>(input.size()));
    if (status == LIBERA_INSUFFICIENT_WORK) return Result::InsufficientWork;
    if (status != LIBERA_OK) return static_cast<Result>(status);
    const LiberaRibbonPoint* points = nullptr;
    const std::uint32_t* starts = nullptr;
    auto pointCount = std::uint32_t{}, stripCount = std::uint32_t{};
    if (libera_ribbon_topology_strips(source.topology, &points, &pointCount, &starts, &stripCount) != LIBERA_OK)
        return Result::InvalidArgument;
    auto& vertices = source.topologyVertices;
    auto& indices = source.topologyIndices;
    // #140: the same rule GPU Topology Points follow (gpu_point_set::topologyLines, GpuPointSetTopology.lsl).
    if (const auto result = gpu_point_set::topologyLines(points, pointCount, starts, stripCount, vertices, indices); result != Result::Ok)
        return result;
    auto view = LiberaProceduralModelView{};
    view.vertices = vertices.data();
    view.vertexCount = static_cast<std::uint32_t>(vertices.size());
    view.indices = indices.data();
    view.indexCount = static_cast<std::uint32_t>(indices.size());
    auto set = source.spare.take();
    if (const auto result = set->configure(view, true); result != Result::Ok) return result;
    if (const auto result = source.adopt(std::move(set), pointSets->textures()); result != Result::Ok) return result;
    // With the lines that they belong to: when those stay as they were, so do these.
    if (source.lineVelocity)
    {
        auto& values = source.lineVelocities;
        values.resize(std::size_t{pointCount} * topology::LineVelocity::kStride);
        auto floats = std::uint32_t{};
        if (libera_ribbon_topology_point_values(source.topology, values.data(), static_cast<std::uint32_t>(values.size()), &floats) != LIBERA_OK)
            return Result::InvalidArgument;
        if (floats != values.size()) std::fill(values.begin(), values.end(), 0.0f); // a rule without per-point values
    }
    ++pointSets->revision;
    return Result::Ok;
}

// #140 GPU sources: CPU readers get the region the engine read back (2-3 frames late); the GPU block keeps its reservation.
bool CpuParticleWorld::gpuPointSetReadBack(std::size_t index) const noexcept
{
    const auto& sources = impl_->pointSets->sources;
    return index < sources.size() && sources[index]->gpuSource && sources[index]->gpuReadBack;
}

bool CpuParticleWorld::readsGpuPointSets() const noexcept
{
    const auto& sources = impl_->pointSets->sources;
    return std::any_of(sources.begin(), sources.end(), [](const auto& source) { return source->gpuSource && source->gpuReadBack; });
}

auto CpuParticleWorld::setGpuPointSet(std::size_t index, const std::uint32_t* words, std::uint64_t count) -> Result
{
    auto& library = *impl_->pointSets;
    if (index >= library.sources.size() || !library.sources[index]->gpuSource) return Result::InvalidArgument;
    auto& source = *library.sources[index];
    auto set = source.spare.take();
    if (const auto status = gpu_point_set::decode(words, count, source.gpuPoints, source.gpuPrimitives,
            source.gpuSource == 2 ? gpu_point_set::kLbKindTopology : source.gpuLinks ? gpu_point_set::kLbKindLinks
                : source.storesVelocity() ? gpu_point_set::kLbKindValues : gpu_point_set::kLbKindParticles,
            *set, source.gpuLinks ? source.endColumns : &source.velocityColumn);
        status != Result::Ok)
        return status == Result::NonFinite ? Result::InvalidArgument : status;
    if (const auto status = source.adopt(std::move(set), library.textures()); status != Result::Ok) return status;
    ++library.revision;
    return Result::Ok;
}

// The GPU block: the World Field pack (or an identity header with no Fields), then the
// Point Sets, located by header word 26. Engines patch the header rows per consumer.
void CpuParticleWorld::Impl::rebuildGpuData()
{
    if (!pointSets->gpu || pointSets->sources.empty())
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
    auto& sets = gpuSets;
    auto& reservations = gpuReservations;
    sets.clear();
    reservations.clear();
    for (const auto& source : pointSets->sources)
    {
        sets.push_back(source->eventsBefore ? source->eventsBefore.get() : source->set.get());
        auto& reservation = reservations.emplace_back();
        reservation.reserved = source->gpuSource != 0;
        reservation.lines = source->gpuSource == 2;
        reservation.points = source->gpuPoints;
        reservation.primitives = source->gpuPrimitives;
        const auto stored = source->storesVelocity();
        reservation.userColumns = source->gpuLinks ? 2u : stored ? 1u : 0u;
        if (source->gpuLinks) std::copy_n(source->endColumns, 2, reservation.columns);
        else if (stored) reservation.columns[0] = source->velocityColumn;
    }
    auto tail = std::uint32_t{};
    gpuFieldData[point_set::kLbGpuBlockWord] = point_set::packGpu(sets.data(), sets.size(), gpuFieldData, reservations.data(), &tail);
    // #140 World Field header word 27: the GPU-written regions start here (engines upload only the words before).
    gpuFieldData[point_set::kLbGpuTailWord] = tail < gpuFieldData.size() ? tail : 0u;
    packedPointSetRevision = pointSets->revision;
    packedPoseRevision = pointSets->poseRevision;
}

// A new pose of a skinned set keeps its geometry and so its place in the block.
void CpuParticleWorld::Impl::patchGpuPoses() noexcept
{
    packedPoseRevision = pointSets->poseRevision;
    if (gpuFieldData.size() <= point_set::kLbGpuBlockWord) return;
    const auto block = gpuFieldData[point_set::kLbGpuBlockWord];
    for (auto index = std::size_t{}; index < pointSets->sources.size(); ++index)
    {
        const auto& set = pointSets->sources[index]->set;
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

namespace liberafx::cpu_particle_detail {
// #152 Event Points (docs/design/event-points.md): the particle in `slot` as it is when the event happens, the same point
// Particle Points makes of it. Past kLbMaxEventPoints events in one advance the rest are dropped and counted (#109).
void System::recordEventPoint(std::uint8_t kind, std::uint32_t slot) noexcept
{
    if ((eventPointKinds & kind) == 0) return;
    if (eventPoints.size() >= kLbMaxEventPoints)
    {
        ++droppedEvents;
        return;
    }
    auto event = EventPoint{};
    // Reserved at load (kLbMaxEventPoints), so this never allocates.
    if (makeEventPoint(kind, slot, event)) eventPoints.push_back(event);
}

static auto eventName(double name) noexcept -> std::uint8_t
{
    return static_cast<std::uint8_t>(1u << (name >= 0 && name < kLbMaxEventNames ? static_cast<std::uint32_t>(name) : 0u));
}

void System::recordEmittedEvent(std::uint32_t slot, double name) noexcept
{
    if ((eventPointKinds & kLbEventEmitted) == 0) return;
    if (eventPoints.size() <= runEvents)
    {
        const auto before = eventPoints.size();
        recordEventPoint(kLbEventEmitted, slot);
        if (eventPoints.size() == before) return;
    }
    eventPoints.back().names |= eventName(name);
}

void System::deferEmittedEvent(BatchEvents& blockEvents, std::uint32_t slot, double name) const noexcept
{
    if ((eventPointKinds & kLbEventEmitted) == 0) return;
    // One point for each particle and stage (#347); the commands run particle by particle.
    auto& points = blockEvents.points;
    if (points.size() > blockEvents.stageBegin && points.back().slot == slot)
    {
        points.back().event.names |= eventName(name);
        return;
    }
    if (points.size() >= kLbMaxEventPoints)
    {
        ++blockEvents.extra;
        return;
    }
    auto point = BatchEvents::Point{slot, {}};
    if (!makeEventPoint(kLbEventEmitted, slot, point.event)) return;
    point.event.names = eventName(name);
    points.push_back(point); // reserved by the caller
}

void System::recordBatchEvent(const EventPoint& event) noexcept
{
    if (eventPoints.size() >= kLbMaxEventPoints) ++droppedEvents;
    else eventPoints.push_back(event);
}

void System::recordBrokenLinks() noexcept
{
    const auto& data = particleData;
    for (const auto& card : constraints->cards)
    {
        for (const auto& broken : card.core.breaks)
        {
            const auto a = constraints->order[broken.pointA], b = constraints->order[broken.pointB];
            double color[4];
            for (auto lane = 0u; lane < 4; ++lane) color[lane] = .5 * (static_cast<double>(data.color[lane][a]) + data.color[lane][b]);
            auto event = EventPoint{};
            if (makeBreakEvent(broken, color, seed, static_cast<float>(broken.a), static_cast<float>(broken.b), event)) recordBatchEvent(event);
        }
        droppedEvents += card.core.droppedBreaks;
    }
}

bool System::makeEventPoint(std::uint8_t kind, std::uint32_t slot, EventPoint& event) const noexcept
{
    const auto& data = particleData;
    const double position[3] = {data.position[0][slot], data.position[1][slot], data.position[2][slot]};
    const double velocity[3] = {data.velocity[0][slot], data.velocity[1][slot], data.velocity[2][slot]};
    const double size[2] = {data.size[0][slot], data.size[1][slot]};
    const double color[4] = {data.color[0][slot], data.color[1][slot], data.color[2][slot], data.color[3][slot]};
    event.kind = kind;
    for (auto lane = 0; lane < 3; ++lane) event.velocity[lane] = static_cast<float>(velocity[lane]);
    return gpu_point_set::particleVertex(position, velocity, data.age[slot], data.life[slot],
        particleSeed(seed, data.id[slot]), size, color, event.vertex);
}

auto readPointSetTable(const std::vector<std::uint8_t>& table, std::uint32_t index, std::vector<float>& points,
                       std::vector<std::uint32_t>& indices, std::uint8_t& primitive) -> Result
{
    auto library = PointSetLibrary{};
    if (const auto status = library.load(table); status != Result::Ok) return status;
    if (index >= library.sources.size()) return Result::InvalidArgument;
    const auto& set = library.sources[index]->set;
    if (!set) return Result::NotReady;
    if (!set->curve()) return point_set::freeze(*set, points, indices, primitive);
    points.clear();
    indices.clear();
    primitive = 1;
    for (auto segment = 0u; segment < set->count(point_set::Domain::Primitive); ++segment)
        for (auto step = 0u; step <= point_set::kLbCurveSteps; ++step)
        {
            auto frame = point_set::CurveFrame{};
            const auto along = static_cast<float>(step) / point_set::kLbCurveSteps;
            if (const auto status = set->curveFrame(point_set::Location{0, point_set::Domain::Primitive, segment, along, 0}, frame); status != Result::Ok)
                return status;
            const auto at = static_cast<std::uint32_t>(points.size() / 12);
            for (const auto value : frame.position) points.push_back(static_cast<float>(value));
            points.resize(points.size() + 9);
            if (step > 0) indices.insert(indices.end(), {at - 1, at});
        }
    return Result::Ok;
}
} // namespace liberafx::cpu_particle_detail
