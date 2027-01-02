#include "../Host/LbSpawnableHostInternal.h"
#include "liberafx/engine/Math/LbSharedName.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

// #103 Engine and Skeletal Mesh Point Sets and #105 Engine Splines / External Points: what the host supplies.
namespace liberafx {

namespace cpu_particle_host_point_sets_detail {
auto everyIdentity(std::vector<PointSetAsset> assets) -> std::vector<std::string>
{
    auto identities = std::vector<std::string>{};
    for (auto& asset : assets)
        if (std::find(identities.begin(), identities.end(), asset.identity) == identities.end()) identities.push_back(std::move(asset.identity));
    return identities;
}

auto missingText(const PointSetAsset& asset) -> std::string
{
    const auto begin = "The Point Set '" + asset.set + "' ";
    if (asset.kind == PointSetAsset::Kind::Texture)
        return begin + "reads the texture '" + asset.identity + "', which the game does not have. The effect plays on with 0 for what it reads there, until the texture comes.";
    const auto skinned = asset.kind == PointSetAsset::Kind::SkinnedMesh;
    return begin + "is empty: " + (skinned ? "the effect finds no skinned mesh '" : "the game has no mesh '") + asset.identity +
        "' that can be read. The effect plays on, and the points come with the mesh.";
}
} // namespace cpu_particle_host_point_sets_detail
using namespace cpu_particle_host_point_sets_detail;

template <class Takes>
auto SpawnableHost::Impl::pointSetAssets(const Takes& takes) const -> std::vector<PointSetAsset>
{
    auto assets = std::vector<PointSetAsset>{};
    const auto add = [&](const CpuParticleWorld* world) {
        if (!world) return;
        for (auto& asset : world->pointSetAssets())
            if (takes(asset)) assets.push_back(std::move(asset));
    };
    add(cpuParticles.get());
    for (const auto& state : templates) add(state->cpuDescriptorWorld.get());
    return assets;
}

auto SpawnableHost::Impl::lacks(const PointSetAsset& asset) const -> bool
{
    if (asset.kind == PointSetAsset::Kind::Texture)
        return std::none_of(pointSetMeshes->textures.begin(), pointSetMeshes->textures.end(),
            [&](const auto& item) { return item.first == asset.identity; });
    const auto key = PointSetKey{sharedName(asset.identity)};
    return std::none_of(pointSetMeshes->sets.begin(), pointSetMeshes->sets.end(),
        [&](const auto& item) { return item.first == key && item.second && item.second->count(point_set::Domain::Point) != 0; });
}

std::vector<std::string> SpawnableHost::pointSetMeshIdentities() const
{
    return everyIdentity(impl_->pointSetAssets([&](const auto& asset) { return asset.kind != PointSetAsset::Kind::Texture && impl_->lacks(asset); }));
}

std::vector<std::string> SpawnableHost::pointSetTextureIdentities() const
{
    return everyIdentity(impl_->pointSetAssets([&](const auto& asset) { return asset.kind == PointSetAsset::Kind::Texture && impl_->lacks(asset); }));
}

auto SpawnableHost::takePointSetAssetsTurn() -> bool
{
    auto& host = *impl_;
    if (host.realElapsed < host.pointSetAssetsAt) return false;
    const auto lacks = !host.pointSetAssets([&](const auto& asset) { return host.lacks(asset); }).empty();
    host.pointSetAssetsAt = lacks ? host.realElapsed + Impl::kLbPointSetAssetSeconds : std::numeric_limits<double>::infinity();
    return lacks;
}

bool SpawnableHost::nextPointSetMessage(std::string& text, std::size_t most)
{
    if (auto& host = *impl_; host.started && !host.toldPointSetAssets)
    {
        host.toldPointSetAssets = true;
        for (const auto& asset : host.pointSetAssets([&](const auto& item) { return host.lacks(item); })) host.pointSetMessages.add(missingText(asset));
    }
    return nextNameClash(text, most) || impl_->pointSetMessages.next(text, most);
}

auto SpawnableHost::setPointSetTexture(const char* identity, std::uint32_t width, std::uint32_t height, const std::uint8_t* rgba,
    bool srgb) noexcept -> Result
{
    if (!identity || !*identity || std::strlen(identity) > 1024 || width > point_set::kLbMaxPointTextureSize ||
        height > point_set::kLbMaxPointTextureSize || (!rgba && width != 0 && height != 0))
        return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    try
    {
        auto texture = std::shared_ptr<point_set::Texture>{};
        if (width != 0 && height != 0)
        {
            texture = std::make_shared<point_set::Texture>();
            texture->width = width;
            texture->height = height;
            texture->srgb = srgb;
            texture->rgba.assign(rgba, rgba + std::size_t{width} * height * 4);
        }
        // Copy-on-write like meshes, under its own revision.
        auto next = std::make_shared<PointSetMeshes>(*impl_->pointSetMeshes);
        auto& textures = next->textures;
        textures.erase(std::remove_if(textures.begin(), textures.end(), [&](const auto& item) { return item.first == identity; }),
            textures.end());
        if (texture) textures.emplace_back(identity, std::move(texture));
        next->textureRevision = impl_->pointSetMeshes->textureRevision + 1;
        impl_->pointSetMeshes = std::move(next);
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

namespace cpu_particle_host_point_sets_detail {
// '\0'-terminated UTF-8 names filling `bytes` exactly (bone and section names).
bool splitNames(const char* names, std::uint32_t bytes, std::vector<std::string>& out)
{
    for (auto at = std::uint32_t{}; at < bytes;)
    {
        const auto* end = static_cast<const char*>(std::memchr(names + at, 0, bytes - at));
        if (!end) return false;
        out.emplace_back(names + at, end);
        at = static_cast<std::uint32_t>(end - names) + 1;
    }
    return true;
}

// The registry is copy-on-write: each change publishes a new snapshot the worlds pick up at their next step. A snapshot
// that nobody else holds takes the new set itself (#165: a new pose of a known name, every frame).
void publishPointSetMesh(std::shared_ptr<const PointSetMeshes>& slot, const PointSetKey& key, std::shared_ptr<const point_set::PointSet> set)
{
    if (!key.name) return; // "no name" is no set
    if (slot.use_count() == 1)
    {
        std::atomic_thread_fence(std::memory_order_acquire);
        const auto own = std::const_pointer_cast<PointSetMeshes>(slot);
        const auto known = std::find_if(own->sets.begin(), own->sets.end(), [&](const auto& item) { return item.first == key; });
        if (known != own->sets.end())
        {
            known->second = std::move(set);
            ++own->revision;
            return;
        }
    }
    auto next = std::make_shared<PointSetMeshes>(*slot);
    auto replaced = false;
    for (auto& [other, existing] : next->sets)
        if (other == key) { existing = set; replaced = true; }
    if (!replaced) next->sets.emplace_back(key, std::move(set));
    next->revision = slot->revision + 1;
    slot = std::move(next);
}

std::shared_ptr<const point_set::PointSet> findPointSetMesh(const std::shared_ptr<const PointSetMeshes>& slot, const PointSetKey& key)
{
    for (const auto& [other, set] : slot->sets)
        if (other == key) return set;
    return {};
}
// #161: a basis with an odd number of swaps and negated axes mirrors (Godot's right-handed space to the effect's
// left-handed one). Every engine forms the binormal as normal x tangent * tangent.w, and a mirror turns that cross
// product round, so the sign flips with it to keep the binormal pointing where it did on the host mesh.
bool mirrors(const CoordinateBasis& basis) noexcept
{
    auto odd = false;
    for (auto i = 0; i < 3; ++i)
    {
        if (basis.axes[i] < 0) odd = !odd;
        for (auto j = i + 1; j < 3; ++j)
            if (std::abs(basis.axes[i]) > std::abs(basis.axes[j])) odd = !odd;
    }
    return odd;
}
// A name that a call gives as text. False: none, or too long.
bool validText(const char* text) noexcept { return text && *text && std::strlen(text) <= 1024; }
} // namespace cpu_particle_host_point_sets_detail

auto SpawnableHost::setPointSetMesh(const char* identity, const LiberaProceduralModelVertex* vertices, std::uint32_t vertexCount,
    const std::uint32_t* indices, std::uint32_t indexCount) noexcept -> Result
{
    return validText(identity) ? supplyPointSet({sharedName(identity)}, vertices, vertexCount, indices, indexCount) : Result::InvalidArgument;
}

auto SpawnableHost::supplyPointSet(const PointSetKey& key, const LiberaProceduralModelVertex* vertices, std::uint32_t vertexCount,
    const std::uint32_t* indices, std::uint32_t indexCount) noexcept -> Result
{
    if (!key.name) return Result::Ok; // a refused name: no set
    if (impl_->operationActive) return Result::Busy;
    try
    {
        // Host space (the engine's mesh units and axes) to effect space through the host's coordinate basis.
        auto converted = std::vector<LiberaProceduralModelVertex>(vertices, vertices + vertexCount);
        const auto handedness = mirrors(impl_->coordinateBasis) ? -1.0f : 1.0f;
        for (auto& vertex : converted)
        {
            vertex.tangent[3] *= handedness;
            double position[3] = {vertex.position[0], vertex.position[1], vertex.position[2]};
            double normal[3] = {vertex.normal[0], vertex.normal[1], vertex.normal[2]};
            double tangent[3] = {vertex.tangent[0], vertex.tangent[1], vertex.tangent[2]};
            if (convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Position, false, position, 3, position) != Result::Ok ||
                convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Normal, false, normal, 3, normal) != Result::Ok ||
                convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Direction, false, tangent, 3, tangent) != Result::Ok)
                return Result::InvalidArgument;
            for (auto lane = 0; lane < 3; ++lane)
            {
                vertex.position[lane] = static_cast<float>(position[lane]);
                vertex.normal[lane] = static_cast<float>(normal[lane]);
                vertex.tangent[lane] = static_cast<float>(tangent[lane]);
            }
        }
        auto set = std::make_shared<point_set::PointSet>();
        auto view = LiberaProceduralModelView{};
        view.vertices = converted.data();
        view.vertexCount = vertexCount;
        view.indices = indices;
        view.indexCount = indexCount;
        if (const auto result = set->configure(view); result != Result::Ok) return result;
        publishPointSetMesh(impl_->pointSetMeshes, key, std::move(set));
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

// #105 Engine Splines and External Points: published like meshes, under pointSetCurveKey / pointSetPointsKey.
const std::vector<PointSetCurveSlot>& SpawnableHost::pointSetCurveSlots() const noexcept { return impl_->pointSetCurveSlots; }

// Once, in create: the package names them, and an adapter asks in every frame (#394).
void SpawnableHost::Impl::findPointSetCurveSlots()
{
    auto& slots = pointSetCurveSlots;
    auto add = [&](const CpuParticleWorld* world) {
        if (!world) return;
        for (auto& slot : world->pointSetCurveSlots())
        {
            const auto found = std::find_if(slots.begin(), slots.end(), [&](const auto& item) { return item.name == slot.name; });
            if (found == slots.end()) slots.push_back(std::move(slot));
            else found->count = std::max(found->count, slot.count);
        }
    };
    add(cpuParticles.get());
    for (const auto& state : templates) add(state->cpuDescriptorWorld.get());
}

std::vector<bone_points::Read> SpawnableHost::pointSetBoneReads() const
{
    auto reads = std::vector<bone_points::Read>{};
    auto add = [&](const CpuParticleWorld* world) {
        if (!world) return;
        for (auto& read : world->pointSetBoneReads())
        {
            const auto key = bone_points::setKey(read);
            const auto found = std::find_if(reads.begin(), reads.end(), [&](const auto& item) { return bone_points::setKey(item) == key; });
            if (found == reads.end()) reads.push_back(std::move(read));
            else if (found->list.empty()) found->list = std::move(read.list);
        }
    };
    add(impl_->cpuParticles.get());
    for (const auto& state : impl_->templates) add(state->cpuDescriptorWorld.get());
    return reads;
}

std::vector<std::pair<std::string, std::string>> SpawnableHost::pointSetBoneLists() const
{
    auto lists = std::vector<std::pair<std::string, std::string>>{};
    for (auto& read : pointSetBoneReads())
    {
        const auto found = std::find_if(lists.begin(), lists.end(), [&](const auto& item) { return item.first == read.slot; });
        if (found == lists.end()) lists.emplace_back(std::move(read.slot), std::move(read.list));
        else if (found->second.empty()) found->second = std::move(read.list);
    }
    return lists;
}

std::vector<std::string> SpawnableHost::pointSetPointSlots() const
{
    auto slots = std::vector<std::string>{};
    auto add = [&](const CpuParticleWorld* world) {
        if (!world) return;
        for (auto& slot : world->pointSetPointSlots())
            if (std::find(slots.begin(), slots.end(), slot) == slots.end()) slots.push_back(std::move(slot));
    };
    add(impl_->cpuParticles.get());
    for (const auto& state : impl_->templates) add(state->cpuDescriptorWorld.get());
    return slots;
}

void SpawnableHost::Impl::gatherSharedPointReads()
{
    auto& reads = sharedPointReads;
    reads.clear();
    auto add = [&](const CpuParticleWorld* world) {
        if (!world) return;
        for (auto& read : world->sharedPointReads())
            if (std::none_of(reads.begin(), reads.end(), [&](const auto& item) { return item.key == read.key; }))
                reads.push_back(std::move(read));
    };
    add(cpuParticles.get());
    for (const auto& state : templates) add(state->cpuDescriptorWorld.get());
}

const std::vector<shared_points::Read>& SpawnableHost::sharedPointReads() const noexcept
{
    return impl_->sharedPointReads;
}

std::shared_ptr<const point_set::PointSet> SpawnableHost::sharedPointSet(const PointSetKey& key) const
{
    return findPointSetMesh(impl_->pointSetMeshes, key);
}

void SpawnableHost::publishSharedPointSet(const PointSetKey& key, std::shared_ptr<const point_set::PointSet> set)
{
    publishPointSetMesh(impl_->pointSetMeshes, key, std::move(set));
}

namespace cpu_particle_host_point_sets_detail {
// Host space to effect space: positions as positions; offsets (tangent handles) as the difference of two positions,
// so units scale them too; up as a direction.
Result convertPoint(const CoordinateBasis& basis, const float* in, double* out)
{
    double value[3] = {in[0], in[1], in[2]};
    return convertCoordinates(basis, SpatialValueKind::Position, false, value, 3, out);
}
Result convertOffset(const CoordinateBasis& basis, const float* origin, const float* offset, const double* convertedOrigin, float* out)
{
    const float tip[3] = {origin[0] + offset[0], origin[1] + offset[1], origin[2] + offset[2]};
    double converted[3] = {};
    if (const auto result = convertPoint(basis, tip, converted); result != Result::Ok) return result;
    for (auto lane = 0; lane < 3; ++lane) out[lane] = static_cast<float>(converted[lane] - convertedOrigin[lane]);
    return Result::Ok;
}
} // namespace cpu_particle_host_point_sets_detail
using namespace cpu_particle_host_point_sets_detail;

auto SpawnableHost::setPointSetCurve(const char* slot, std::uint32_t index, std::uint32_t type, bool closed, const float* knots,
    std::uint32_t count) noexcept -> Result
{
    return validText(slot) ? setPointSetCurve(sharedName(slot), index, type, closed, knots, count) : Result::InvalidArgument;
}

auto SpawnableHost::setPointSetCurve(NameId slot, std::uint32_t index, std::uint32_t type, bool closed, const float* knots,
    std::uint32_t count) noexcept -> Result
{
    if (index >= 64 || type > 1 || (!knots && count) || count == 1 ||
        count > point_set::kLbMaxCurveKnots)
        return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    try
    {
        auto set = std::make_shared<point_set::PointSet>();
        if (count == 0)
        {
            if (const auto result = set->configure(LiberaProceduralModelView{}); result != Result::Ok) return result;
        }
        else
        {
            auto converted = std::vector<point_set::CurveKnot>(count);
            for (auto k = 0u; k < count; ++k)
            {
                auto knot = point_set::CurveKnot{};
                std::memcpy(&knot, knots + std::size_t{k} * 16, sizeof(knot));
                const auto source = knot;
                double position[3] = {};
                if (convertPoint(impl_->coordinateBasis, source.position, position) != Result::Ok ||
                    convertOffset(impl_->coordinateBasis, source.position, source.arrive, position, knot.arrive) != Result::Ok ||
                    convertOffset(impl_->coordinateBasis, source.position, source.leave, position, knot.leave) != Result::Ok)
                    return Result::InvalidArgument;
                for (auto lane = 0; lane < 3; ++lane) knot.position[lane] = static_cast<float>(position[lane]);
                if (source.up[0] != 0 || source.up[1] != 0 || source.up[2] != 0)
                {
                    double up[3] = {source.up[0], source.up[1], source.up[2]};
                    if (convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Direction, false, up, 3, up) != Result::Ok)
                        return Result::InvalidArgument;
                    for (auto lane = 0; lane < 3; ++lane) knot.up[lane] = static_cast<float>(up[lane]);
                }
                converted[k] = knot;
            }
            if (const auto result = set->configureCurve(converted.data(), count, static_cast<point_set::CurveType>(type), closed);
                result != Result::Ok)
                return result;
        }
        publishPointSetMesh(impl_->pointSetMeshes, pointSetCurveKey(slot, index), std::move(set));
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto SpawnableHost::setPointSetPoints(const char* slot, const LiberaProceduralModelVertex* vertices, std::uint32_t count) noexcept -> Result
{
    return validText(slot) ? setPointSetPoints(sharedName(slot), vertices, count) : Result::InvalidArgument;
}

auto SpawnableHost::setPointSetPoints(NameId slot, const LiberaProceduralModelVertex* vertices, std::uint32_t count) noexcept -> Result
{
    if (!vertices && count) return Result::InvalidArgument;
    // The same conversion as a mesh, without triangles.
    return supplyPointSet(pointSetPointsKey(slot), vertices, count, nullptr, 0);
}

std::vector<std::string> SpawnableHost::pointSetSkinnedMeshIdentities() const
{
    return everyIdentity(impl_->pointSetAssets([](const auto& asset) { return asset.kind == PointSetAsset::Kind::SkinnedMesh; }));
}

auto SpawnableHost::setPointSetMeshSkin(const char* identity, const std::uint16_t* bones, const float* weights,
    std::uint32_t vertexCount, std::uint32_t boneCount, const char* boneNames, std::uint32_t boneNamesBytes) noexcept -> Result
{
    if (!validText(identity) || (!boneNames && boneNamesBytes)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    const auto key = PointSetKey{sharedName(identity)};
    if (!key.name) return Result::Ok; // a refused name: no set
    const auto current = findPointSetMesh(impl_->pointSetMeshes, key);
    if (!current || current->count(point_set::Domain::Point) != vertexCount) return Result::InvalidArgument;
    try
    {
        // Bone names: boneCount '\0'-terminated strings filling boneNamesBytes exactly.
        auto names = std::vector<std::string>{};
        if (!splitNames(boneNames, boneNamesBytes, names) || (boneNamesBytes && names.size() != boneCount)) return Result::InvalidArgument;
        auto set = std::make_shared<point_set::PointSet>(*current);
        if (const auto result = set->setSkin(bones, weights, boneCount, names); result != Result::Ok) return result;
        publishPointSetMesh(impl_->pointSetMeshes, key, std::move(set));
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto SpawnableHost::setPointSetMeshSections(const char* identity, const std::uint32_t* first, std::uint32_t sectionCount,
    const char* names, std::uint32_t namesBytes) noexcept -> Result
{
    if (!validText(identity) || (!first && sectionCount) || (!names && namesBytes)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    const auto key = PointSetKey{sharedName(identity)};
    if (!key.name) return Result::Ok; // a refused name: no set
    const auto current = findPointSetMesh(impl_->pointSetMeshes, key);
    if (!current) return Result::InvalidArgument;
    try
    {
        auto split = std::vector<std::string>{};
        if (!splitNames(names, namesBytes, split) || (namesBytes && split.size() != sectionCount)) return Result::InvalidArgument;
        auto set = std::make_shared<point_set::PointSet>(*current);
        if (const auto result = set->setSections(first, sectionCount, split); result != Result::Ok) return result;
        publishPointSetMesh(impl_->pointSetMeshes, key, std::move(set));
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto SpawnableHost::setPointSetMeshMorphs(const char* identity, const float* deltas, std::uint32_t vertexCount,
    std::uint32_t morphCount) noexcept -> Result
{
    if (!validText(identity) || (!deltas && vertexCount)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    const auto key = PointSetKey{sharedName(identity)};
    if (!key.name) return Result::Ok; // a refused name: no set
    const auto current = findPointSetMesh(impl_->pointSetMeshes, key);
    if (!current || current->count(point_set::Domain::Point) != vertexCount || morphCount == 0 || morphCount > point_set::kLbMaxMorphs)
        return Result::InvalidArgument;
    try
    {
        // Host space to effect space: position deltas are displacements (units), normal deltas directions.
        const auto count = std::size_t{vertexCount} * morphCount;
        auto converted = std::vector<float>(count * 6);
        for (auto i = std::size_t{}; i < count; ++i)
        {
            double position[3], normal[3];
            for (auto lane = 0; lane < 3; ++lane) { position[lane] = deltas[i * 6 + lane]; normal[lane] = deltas[i * 6 + 3 + lane]; }
            if (convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Vector, false, position, 3, position) != Result::Ok ||
                convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Direction, false, normal, 3, normal) != Result::Ok)
                return Result::InvalidArgument;
            for (auto lane = 0; lane < 3; ++lane)
            {
                converted[i * 6 + lane] = static_cast<float>(position[lane]);
                converted[i * 6 + 3 + lane] = static_cast<float>(normal[lane]);
            }
        }
        auto set = std::make_shared<point_set::PointSet>(*current);
        if (const auto result = set->setMorphs(converted.data(), morphCount); result != Result::Ok) return result;
        publishPointSetMesh(impl_->pointSetMeshes, key, std::move(set));
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto SpawnableHost::setPointSetMeshMorphWeights(const char* identity, const float* weights, std::uint32_t morphCount) noexcept -> Result
{
    return validText(identity) ? setPointSetMeshMorphWeights(sharedName(identity), weights, morphCount) : Result::InvalidArgument;
}

auto SpawnableHost::setPointSetMeshMorphWeights(NameId identity, const float* weights, std::uint32_t morphCount) noexcept -> Result
{
    if (!weights) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (!identity) return Result::Ok; // a refused name: no set
    const auto current = findPointSetMesh(impl_->pointSetMeshes, {identity});
    if (!current || current->morphCount() != morphCount) return Result::InvalidArgument;
    try
    {
        auto set = std::make_shared<point_set::PointSet>(*current);
        if (const auto result = set->setMorphWeights(weights, morphCount); result != Result::Ok) return result;
        publishPointSetMesh(impl_->pointSetMeshes, {identity}, std::move(set));
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

auto SpawnableHost::setPointSetMeshPose(const char* identity, const float* matrices, std::uint32_t boneCount) noexcept -> Result
{
    return validText(identity) ? setPointSetMeshPose(sharedName(identity), matrices, boneCount) : Result::InvalidArgument;
}

auto SpawnableHost::setPointSetMeshPose(NameId identity, const float* matrices, std::uint32_t boneCount) noexcept -> Result
{
    if (!matrices) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (!identity) return Result::Ok; // a refused name: no set
    const auto current = findPointSetMesh(impl_->pointSetMeshes, {identity});
    if (!current || !current->skinned() || current->boneCount() != boneCount) return Result::InvalidArgument;
    try
    {
        // Host space to effect space: each matrix is conjugated by the coordinate basis (Transform).
        auto converted = std::vector<float>(std::size_t{boneCount} * 12);
        for (auto bone = std::size_t{}; bone < boneCount; ++bone)
        {
            double matrix[16] = {};
            for (auto i = 0; i < 12; ++i) matrix[i] = matrices[bone * 12 + i];
            matrix[15] = 1;
            if (convertCoordinates(impl_->coordinateBasis, SpatialValueKind::Transform, false, matrix, 16, matrix) != Result::Ok)
                return Result::InvalidArgument;
            for (auto i = 0; i < 12; ++i) converted[bone * 12 + i] = static_cast<float>(matrix[i]);
        }
        auto set = std::make_shared<point_set::PointSet>(*current);
        if (const auto result = set->setPose(converted.data(), boneCount); result != Result::Ok) return result;
        publishPointSetMesh(impl_->pointSetMeshes, {identity}, std::move(set));
        return Result::Ok;
    }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

// #140 GPU sources: the scope's world (the root, or an instance of a Spawnable Group template).
auto SpawnableHost::gpuPointSetReadBack(const SpawnableScope& scope, std::uint32_t set, bool& wanted) const noexcept -> Result
{
    wanted = false;
    if (!spawnable_host_detail::validScope(scope)) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    const CpuParticleWorld* world = nullptr;
    if (scope.kind == SpawnableScopeKind::Effect) world = impl_->cpuParticles.get();
    else if (const auto state = impl_->findTemplate(scope.containerId))
        if (const auto instance = impl_->findInstance(*state, scope.instanceId)) world = instance->cpuParticles.get();
    if (!world) return Result::InvalidHandle;
    wanted = world->gpuPointSetReadBack(set);
    return Result::Ok;
}

auto SpawnableHost::setGpuPointSet(const SpawnableScope& scope, std::uint32_t set, const std::uint32_t* words, std::uint64_t count) noexcept
    -> Result
{
    if (!spawnable_host_detail::validScope(scope) || !words) return Result::InvalidArgument;
    if (impl_->operationActive) return Result::Busy;
    if (impl_->failure != Result::Ok) return impl_->failure;
    CpuParticleWorld* world = nullptr;
    if (scope.kind == SpawnableScopeKind::Effect) world = impl_->cpuParticles.get();
    else if (const auto state = impl_->findTemplate(scope.containerId))
        if (const auto instance = impl_->findInstance(*state, scope.instanceId)) world = instance->cpuParticles.get();
    if (!world) return Result::InvalidHandle;
    try { return world->setGpuPointSet(set, words, count); }
    catch (const std::bad_alloc&) { return Result::InsufficientWork; }
}

}
