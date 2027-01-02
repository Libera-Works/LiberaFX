#include "../Interop/LbInteropInternal.h"
#include "LbPointSetNodes.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include <algorithm>
#include <cstring>
#include <new>
#include <string>
#include <vector>

using namespace liberafx::interop_detail;

auto readCpuParticleScope(const uint8_t containerId[16], uint64_t instanceId,
                          liberafx::SpawnableScope& out) -> bool
{
    if (!containerId)
    {
        return false;
    }
    auto anyContainerByte = false;
    for (auto index = 0u; index < 16; ++index)
    {
        anyContainerByte = anyContainerByte || containerId[index] != 0;
    }
    if (!instanceId && !anyContainerByte)
    {
        out = {};
        return true;
    }
    if (!instanceId || !anyContainerByte)
    {
        return false;
    }
    out = {};
    out.kind = liberafx::SpawnableScopeKind::Instance;
    std::memcpy(out.containerId, containerId, 16);
    out.instanceId = instanceId;
    return true;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_sample(
    LiberaSpawnableHostHandle host, uint32_t field, const double* positions, uint64_t count, double* out)
{
    if ((count && (!positions || !out)) || count > (1ull << 22)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->sampleWorldField(field, positions, static_cast<std::size_t>(count), out));
    });
}

// The points and primitives of a set into the buffers of a caller, or only how many there are.
static auto giveSet(const std::vector<float>& values, const std::vector<std::uint32_t>& corners, float* points, std::uint64_t pointCapacity,
                    std::uint64_t* pointFloats, std::uint32_t* indices, std::uint64_t indexCapacity, std::uint64_t* indexCount) -> LiberaResult
{
    *pointFloats = values.size();
    *indexCount = corners.size();
    if (!points || pointCapacity < values.size() || (!corners.empty() && (!indices || indexCapacity < corners.size())))
        return LIBERA_INSUFFICIENT_WORK;
    std::copy(values.begin(), values.end(), points);
    std::copy(corners.begin(), corners.end(), indices);
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_freeze(
    LiberaSpawnableHostHandle host, uint32_t index, float* points, uint64_t pointCapacity, uint64_t* pointFloats,
    uint32_t* indices, uint64_t indexCapacity, uint64_t* indexCount, uint32_t* primitive)
{
    if (!pointFloats || !indexCount || !primitive) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto values = std::vector<float>{};
        auto corners = std::vector<std::uint32_t>{};
        auto kind = std::uint8_t{};
        if (const auto status = findSpawnableHost(host)->freezePointSet(index, values, corners, kind); status != liberafx::Result::Ok)
            return toLiberaResult(status);
        *primitive = kind;
        return giveSet(values, corners, points, pointCapacity, pointFloats, indices, indexCapacity, indexCount);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_point_set_table_read(
    const uint8_t* table, uint64_t tableBytes, uint32_t index, float* points, uint64_t pointCapacity, uint64_t* pointFloats,
    uint32_t* indices, uint64_t indexCapacity, uint64_t* indexCount, uint32_t* primitive)
{
    if (!table || tableBytes == 0 || !pointFloats || !indexCount || !primitive) return LIBERA_INVALID_ARGUMENT;
    try
    {
        auto values = std::vector<float>{};
        auto corners = std::vector<std::uint32_t>{};
        auto kind = std::uint8_t{};
        if (const auto status = liberafx::cpu_particle_detail::readPointSetTable({table, table + tableBytes}, index, values, corners, kind);
            status != liberafx::Result::Ok)
            return toLiberaResult(status);
        *primitive = kind;
        return giveSet(values, corners, points, pointCapacity, pointFloats, indices, indexCapacity, indexCount);
    }
    catch (const std::bad_alloc&) { return LIBERA_INSUFFICIENT_WORK; }
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_grid(
    LiberaSpawnableHostHandle host, uint32_t field, uint32_t outDims[3], double* outCell,
    float* values, uint64_t capacity, uint64_t* outCount)
{
    if (!outDims || !outCell || !outCount) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto xyz = std::vector<float>{};
        auto cell = 0.0;
        std::uint32_t dims[3]{};
        const auto result = findSpawnableHost(host)->cpuWorldFieldGrid(field, dims, cell, xyz);
        if (result != liberafx::Result::Ok) return toLiberaResult(result);
        *outCount = xyz.size();
        for (auto k = 0; k < 3; ++k) outDims[k] = dims[k];
        *outCell = cell;
        if (!values) return LIBERA_OK;
        if (capacity < xyz.size()) return LIBERA_INVALID_ARGUMENT;
        std::copy(xyz.begin(), xyz.end(), values);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_particle_count(
    LiberaSpawnableHostHandle host, const uint8_t* id, uint32_t* outCount)
{
    if (!id || !outCount)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto count = std::size_t{};
        auto result = findSpawnableHost(host)->cpuParticleCount(id, count);
        if (result == liberafx::Result::Ok)
        {
            *outCount = static_cast<std::uint32_t>(count);
        }
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_timing(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t* systemId, uint32_t index, double* age, double* life)
{
    if (!containerId || !systemId || !age || !life) return LIBERA_INVALID_ARGUMENT;
    *age = 0; *life = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto timing = liberafx::CpuParticleTiming{};
        const auto result = findSpawnableHost(host)->cpuParticleTiming(scope,systemId,index,timing);
        if (result == liberafx::Result::Ok) { *age = timing.age; *life = timing.life; }
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_count(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t* systemId, uint32_t* outCount)
{
    if (!containerId || !systemId || !outCount)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    *outCount = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!readCpuParticleScope(containerId, instanceId, scope))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto count = std::size_t{};
        auto result =
            findSpawnableHost(host)->cpuParticleCount(scope, systemId, count);
        if (result == liberafx::Result::Ok)
        {
            if (count > UINT32_MAX)
            {
                return LIBERA_ARITHMETIC_OVERFLOW;
            }
            *outCount = static_cast<std::uint32_t>(count);
        }
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_at(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16],
    uint64_t instanceId, const uint8_t* systemId, uint32_t index,
    LiberaCpuParticleSnapshot* out)
{
    if (!containerId || !systemId || !out)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    std::memset(out, 0, sizeof(*out));
    auto scope = liberafx::SpawnableScope{};
    if (!readCpuParticleScope(containerId, instanceId, scope))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto snapshot = liberafx::CpuParticleSnapshot{};
        auto result = findSpawnableHost(host)->cpuParticleAt(
            scope, systemId, index, snapshot);
        if (result == liberafx::Result::Ok)
        {
            static_assert(sizeof(snapshot) == sizeof(*out));
            std::memcpy(out, &snapshot, sizeof(snapshot));
        }
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LiberaCpuParticleSnapshot* snapshots,
    LiberaCpuParticleTiming* timings, uint32_t capacity, uint32_t* written)
{
    if (written) *written=0;
    auto scope=liberafx::SpawnableScope{};
    if (!systemId || !snapshots || !written || capacity==0 || capacity>256 ||
        !readCpuParticleScope(containerId,instanceId,scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host,[&]() -> LiberaResult {
        std::array<liberafx::CpuParticleSnapshot,256> particles;
        std::array<liberafx::CpuParticleTiming,256> clocks;
        std::size_t count=0;
        const auto status=findSpawnableHost(host)->cpuParticleRead(scope,systemId,first,particles.data(),
            timings ? clocks.data() : nullptr,capacity,count);
        if (status==liberafx::Result::Ok) {
            static_assert(sizeof(particles[0])==sizeof(*snapshots));
            static_assert(sizeof(clocks[0])==sizeof(*timings));
            std::memcpy(snapshots,particles.data(),count*sizeof(*snapshots));
            if (timings) std::memcpy(timings,clocks.data(),count*sizeof(*timings));
            *written=static_cast<uint32_t>(count);
        }
        return toLiberaResult(status);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_render(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LiberaRenderParticle* particles,
    uint32_t capacity, uint32_t* written, double* custom, uint32_t customStride)
{
    if (written) *written = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!systemId || !particles || !written || capacity == 0 || capacity > 256 ||
        (customStride != 0 && !custom) || customStride > 4096 ||
        !readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        static_assert(sizeof(liberafx::RenderParticle) == sizeof(LiberaRenderParticle));
        std::size_t count = 0;
        const auto status = findSpawnableHost(host)->cpuParticleReadRender(scope, systemId, first,
            reinterpret_cast<liberafx::RenderParticle*>(particles), capacity, count,
            customStride ? custom : nullptr, customStride);
        if (status == liberafx::Result::Ok) *written = static_cast<uint32_t>(count);
        return toLiberaResult(status);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, LiberaCpuParticleMaterialValues* values,
    uint32_t capacity, uint32_t* written)
{
    return libera_spawnable_host_scoped_cpu_particle_read_material_mapped(host, containerId, instanceId,
        systemId, first, nullptr, values, capacity, written);
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material_mapped(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t customSlots[16],
    LiberaCpuParticleMaterialValues* values, uint32_t capacity, uint32_t* written)
{
    if (written)
    {
        *written = 0;
    }
    auto scope = liberafx::SpawnableScope{};
    if (!systemId || !values || !written || capacity == 0 || capacity > 256 ||
        !readCpuParticleScope(containerId, instanceId, scope))
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult {
        std::array<LiberaParticleMaterialValues, 256> batch;
        std::size_t count = 0;
        const auto status = findSpawnableHost(host)->cpuParticleReadMaterial(scope, systemId, first, batch.data(), capacity, count, customSlots);
        if (status == liberafx::Result::Ok)
        {
            static_assert(sizeof(batch[0]) == sizeof(*values));
            std::memcpy(values, batch.data(), count * sizeof(*values));
            *written = static_cast<uint32_t>(count);
        }
        return toLiberaResult(status);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_particle_custom_texture_layout(
    uint64_t particles, uint32_t channels, uint32_t maxDimension, uint32_t* width, uint32_t* height, uint64_t* floats)
{
    if (!width || !height || !floats || particles > SIZE_MAX) return LIBERA_INVALID_ARGUMENT;
    *width = *height = 0; *floats = 0;
    const auto layout = liberafx::procedural::particleCustomTextureLayout(static_cast<std::size_t>(particles), channels, maxDimension);
    if (!layout) return LIBERA_INVALID_ARGUMENT;
    *width = static_cast<uint32_t>(layout.width); *height = static_cast<uint32_t>(layout.height); *floats = layout.floats;
    return LIBERA_OK;
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_scoped_cpu_particle_read_material_custom(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    const uint8_t systemId[16], uint32_t first, const uint32_t* slots, uint32_t slotCount,
    float* values, uint32_t capacity, uint32_t* written)
{
    if (written) *written = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!systemId || !slots || !values || !written || slotCount == 0 || slotCount > 1000000 || capacity == 0 || capacity > 256 ||
        !readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult {
        auto count = std::size_t{};
        const auto status = findSpawnableHost(host)->cpuParticleReadMaterialCustom(scope, systemId, first, slots, slotCount, values, capacity, count);
        if (status == liberafx::Result::Ok) *written = static_cast<uint32_t>(count);
        return toLiberaResult(status);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_particle_at(
    LiberaSpawnableHostHandle host, const uint8_t* id, uint32_t index, LiberaCpuParticleSnapshot* out)
{
    if (!id || !out)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto snapshot = liberafx::CpuParticleSnapshot{};
        auto result = findSpawnableHost(host)->cpuParticleAt(id, index, snapshot);
        if (result == liberafx::Result::Ok)
        {
            static_assert(sizeof(snapshot) == sizeof(*out));
            std::memcpy(out, &snapshot, sizeof(snapshot));
        }
        return toLiberaResult(result);
    });
}
namespace interop_cpu_particles_detail {
// 0 meshes, 1 skeletal meshes, 2 Engine Spline slots (maxima filled), 3 External Points slots, 4 #102 textures,
// 5 #165 bone slots (each a slot and its list).
LiberaResult writeIdentities(LiberaSpawnableHostHandle host, int which, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count,
    uint32_t* maxima = nullptr, uint32_t maximaCapacity = 0)
{
    if (bytes) *bytes = 0;
    if (count) *count = 0;
    if (!bytes || !count || (!buffer && capacity != 0) || (!maxima && maximaCapacity != 0)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        const auto* found = findSpawnableHost(host);
        auto identities = std::vector<std::string>{};
        auto most = std::vector<uint32_t>{};
        if (which == 0) identities = found->pointSetMeshIdentities();
        else if (which == 1) identities = found->pointSetSkinnedMeshIdentities();
        else if (which == 3) identities = found->pointSetPointSlots();
        else if (which == 4) identities = found->pointSetTextureIdentities();
        else if (which == 5)
            for (const auto& [slot, list] : found->pointSetBoneLists())
            {
                identities.push_back(slot);
                identities.push_back(list);
            }
        else
            for (const auto& slot : found->pointSetCurveSlots())
            {
                identities.push_back(slot.name);
                most.push_back(slot.count);
            }
        if (maxima)
        {
            if (most.size() > maximaCapacity)
            {
                *count = static_cast<uint32_t>(most.size());
                return LIBERA_INSUFFICIENT_WORK;
            }
            std::copy(most.begin(), most.end(), maxima);
        }
        auto total = std::size_t{};
        for (const auto& identity : identities) total += identity.size() + 1;
        *bytes = static_cast<uint32_t>(total);
        *count = static_cast<uint32_t>(which == 5 ? identities.size() / 2 : identities.size());
        if (total > capacity) return LIBERA_INSUFFICIENT_WORK;
        for (const auto& identity : identities)
        {
            std::memcpy(buffer, identity.c_str(), identity.size() + 1);
            buffer += identity.size() + 1;
        }
        return LIBERA_OK;
    });
}
} // namespace interop_cpu_particles_detail
using namespace interop_cpu_particles_detail;
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_mesh_identities(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count)
{
    return writeIdentities(host, 0, buffer, capacity, bytes, count);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_message(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes)
{
    if (bytes) *bytes = 0;
    if (!bytes || (!buffer && capacity != 0)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto text = std::string{};
        if (!findSpawnableHost(host)->nextPointSetMessage(text, capacity)) return LIBERA_OK;
        *bytes = static_cast<uint32_t>(text.size());
        if (text.size() > capacity) return LIBERA_INSUFFICIENT_WORK;
        std::memcpy(buffer, text.data(), text.size());
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_take_point_set_assets_turn(LiberaSpawnableHostHandle host, uint32_t* now)
{
    if (!now) return LIBERA_INVALID_ARGUMENT;
    *now = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        *now = findSpawnableHost(host)->takePointSetAssetsTurn() ? 1u : 0u;
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_texture_identities(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count)
{
    return writeIdentities(host, 4, buffer, capacity, bytes, count);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_texture(
    LiberaSpawnableHostHandle host, const char* identity, uint32_t width, uint32_t height, const uint8_t* rgba, uint32_t srgb)
{
    if (!identity || (!rgba && width != 0 && height != 0) || srgb > 1) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetTexture(identity, width, height, rgba, srgb == 1));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_curve_slots(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* maxima, uint32_t maximaCapacity,
    uint32_t* bytes, uint32_t* count)
{
    return writeIdentities(host, 2, buffer, capacity, bytes, count, maxima, maximaCapacity);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_point_slots(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count)
{
    return writeIdentities(host, 3, buffer, capacity, bytes, count);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_bone_slots(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count)
{
    return writeIdentities(host, 5, buffer, capacity, bytes, count);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_curve(
    LiberaSpawnableHostHandle host, const char* slot, uint32_t index, uint32_t type, uint32_t closed, const float* knots, uint32_t count)
{
    if (!slot || (!knots && count) || closed > 1) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetCurve(slot, index, type, closed == 1, knots, count));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_points(
    LiberaSpawnableHostHandle host, const char* slot, const LiberaProceduralModelVertex* vertices, uint32_t count)
{
    if (!slot || (!vertices && count)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetPoints(slot, vertices, count));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_bones(
    LiberaSpawnableHostHandle host, const char* slot, const char* list, const char* names, uint32_t namesBytes,
    uint32_t* bones, uint32_t* count, char* message, uint32_t messageCapacity)
{
    if (!slot || !list || (!names && namesBytes) || !bones || !count || (!message && messageCapacity)) return LIBERA_INVALID_ARGUMENT;
    *count = 0;
    if (messageCapacity) message[0] = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto chosen = std::vector<std::uint32_t>{};
        auto text = std::string{};
        if (const auto result = findSpawnableHost(host)->setPointSetBones(slot, list, names, namesBytes, chosen, text); result != liberafx::Result::Ok)
            return toLiberaResult(result);
        std::copy(chosen.begin(), chosen.end(), bones);
        *count = static_cast<uint32_t>(chosen.size());
        if (messageCapacity)
        {
            auto bytes = std::min<std::size_t>(text.size(), messageCapacity - 1);
            // Never half a letter.
            while (bytes < text.size() && bytes && (static_cast<unsigned char>(text[bytes]) & 0xc0) == 0x80) --bytes;
            std::memcpy(message, text.data(), bytes);
            message[bytes] = 0;
        }
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_bone_turns(
    LiberaSpawnableHostHandle host, const char* slot, uint32_t* wanted)
{
    if (!slot || !wanted) return LIBERA_INVALID_ARGUMENT;
    *wanted = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        *wanted = findSpawnableHost(host)->pointSetBoneTurns(slot) ? 1u : 0u;
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_bone_pose(
    LiberaSpawnableHostHandle host, const char* slot, const float* matrices, uint32_t count, const float* bones, const float* rest)
{
    if (!slot || (!matrices && count)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetBonePose(slot, matrices, count, bones, rest));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_skinned_mesh_identities(
    LiberaSpawnableHostHandle host, char* buffer, uint32_t capacity, uint32_t* bytes, uint32_t* count)
{
    return writeIdentities(host, 1, buffer, capacity, bytes, count);
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_skin(
    LiberaSpawnableHostHandle host, const char* identity, const uint16_t* bones, const float* weights, uint32_t vertexCount,
    uint32_t boneCount, const char* boneNames, uint32_t boneNamesBytes)
{
    if (!identity || ((!bones || !weights) && vertexCount) || (!boneNames && boneNamesBytes)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMeshSkin(identity, bones, weights, vertexCount, boneCount,
            boneNames, boneNamesBytes));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_sections(
    LiberaSpawnableHostHandle host, const char* identity, const uint32_t* first, uint32_t sectionCount,
    const char* names, uint32_t namesBytes)
{
    if (!identity || (!first && sectionCount) || (!names && namesBytes)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMeshSections(identity, first, sectionCount, names, namesBytes));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_pose(
    LiberaSpawnableHostHandle host, const char* identity, const float* matrices, uint32_t boneCount)
{
    if (!identity || !matrices) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMeshPose(identity, matrices, boneCount));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_morphs(
    LiberaSpawnableHostHandle host, const char* identity, const float* deltas, uint32_t vertexCount, uint32_t morphCount)
{
    if (!identity || (!deltas && vertexCount)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMeshMorphs(identity, deltas, vertexCount, morphCount));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_morph_weights(
    LiberaSpawnableHostHandle host, const char* identity, const float* weights, uint32_t morphCount)
{
    if (!identity || !weights) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMeshMorphWeights(identity, weights, morphCount));
    });
}
// #593: by the number of the shared name.
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_curve_by_id(
    LiberaSpawnableHostHandle host, uint64_t slot, uint32_t index, uint32_t type, uint32_t closed, const float* knots, uint32_t count)
{
    if ((!knots && count) || closed > 1) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetCurve(liberafx::NameId::of(slot), index, type, closed == 1, knots, count));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_points_by_id(
    LiberaSpawnableHostHandle host, uint64_t slot, const LiberaProceduralModelVertex* vertices, uint32_t count)
{
    if ((!vertices && count)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetPoints(liberafx::NameId::of(slot), vertices, count));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_point_set_bone_turns_by_id(
    LiberaSpawnableHostHandle host, uint64_t slot, uint32_t* wanted)
{
    if (!wanted) return LIBERA_INVALID_ARGUMENT;
    *wanted = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        *wanted = findSpawnableHost(host)->pointSetBoneTurns(liberafx::NameId::of(slot)) ? 1u : 0u;
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_bone_pose_by_id(
    LiberaSpawnableHostHandle host, uint64_t slot, const float* matrices, uint32_t count, const float* bones, const float* rest)
{
    if (!matrices && count) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetBonePose(liberafx::NameId::of(slot), matrices, count, bones, rest));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_pose_by_id(
    LiberaSpawnableHostHandle host, uint64_t identity, const float* matrices, uint32_t boneCount)
{
    if (!matrices) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMeshPose(liberafx::NameId::of(identity), matrices, boneCount));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh_morph_weights_by_id(
    LiberaSpawnableHostHandle host, uint64_t identity, const float* weights, uint32_t morphCount)
{
    if (!weights) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMeshMorphWeights(liberafx::NameId::of(identity), weights, morphCount));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_point_set_mesh(
    LiberaSpawnableHostHandle host, const char* identity, const LiberaProceduralModelVertex* vertices, uint32_t vertexCount,
    const uint32_t* indices, uint32_t indexCount)
{
    if (!identity || (!vertices && vertexCount) || (!indices && indexCount)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setPointSetMesh(identity, vertices, vertexCount, indices, indexCount));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_cpu_field_read(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId,
    uint32_t field, uint32_t first, LiberaCpuParticleSnapshot* out, uint32_t capacity, uint32_t* written)
{
    if (written) *written = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!out || !written || capacity == 0 || !readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        static_assert(sizeof(liberafx::CpuParticleSnapshot) == sizeof(*out));
        auto count = std::size_t{};
        const auto result = findSpawnableHost(host)->cpuFieldRead(scope, field, first,
            reinterpret_cast<liberafx::CpuParticleSnapshot*>(out), nullptr, capacity, count);
        *written = static_cast<uint32_t>(count);
        return toLiberaResult(result);
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_world_field_gpu_data(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId, int32_t step,
    uint32_t* out, uint32_t capacity, uint32_t* words)
{
    if (words) *words = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!words || (capacity != 0 && !out) || !readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        const std::uint32_t* data = nullptr;
        auto size = std::size_t{};
        const auto result = findSpawnableHost(host)->worldFieldGpuData(scope, step, data, size);
        if (result == liberafx::Result::InvalidHandle) return LIBERA_OK; // no CPU world: nothing to upload
        if (result != liberafx::Result::Ok) return toLiberaResult(result);
        if (size > UINT32_MAX) return LIBERA_INVALID_ARGUMENT;
        *words = static_cast<uint32_t>(size);
        if (size != 0 && capacity != 0) std::memcpy(out, data, sizeof(std::uint32_t) * (capacity < size ? capacity : size));
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_surface_rows(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId, uint32_t set, uint64_t known,
    float* out, uint32_t capacity, uint64_t* revision, uint32_t* points, uint32_t* count)
{
    if (points) *points = 0;
    if (count) *count = 0;
    auto scope = liberafx::SpawnableScope{};
    if (!revision || !points || !count || (capacity != 0 && !out) || !readCpuParticleScope(containerId, instanceId, scope))
        return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        auto edges = std::shared_ptr<const liberafx::point_set::SurfaceEdges>{};
        if (const auto result = findSpawnableHost(host)->cpuSurfaceEdges(scope, set, edges); result != liberafx::Result::Ok)
            return toLiberaResult(result);
        *revision = edges ? edges->revision : 0;
        if (!edges || edges->revision == known) return LIBERA_OK;
        auto rows = std::vector<float>{};
        if (const auto result = liberafx::point_set::packSurface(*edges, rows); result != liberafx::Result::Ok) return toLiberaResult(result);
        *points = edges->points;
        *count = static_cast<uint32_t>(rows.size());
        if (capacity != 0) std::memcpy(out, rows.data(), sizeof(float) * std::min<std::size_t>(capacity, rows.size()));
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_field_source_scope(
    LiberaSpawnableHostHandle host, uint32_t kind, uint32_t source, const uint8_t containerId[16], uint64_t instanceId)
{
    auto scope = liberafx::SpawnableScope{};
    if (kind > LIBERA_FIELD_SOURCE_PARTICLE_GRID || !readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setFieldSourceScope(static_cast<liberafx::FieldSourceKind>(kind), source, scope));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_field_origin(
    LiberaSpawnableHostHandle host, const uint8_t containerId[16], uint64_t instanceId, double outOrigin[3])
{
    auto scope = liberafx::SpawnableScope{};
    if (!outOrigin || !readCpuParticleScope(containerId, instanceId, scope)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->fieldOrigin(scope, outOrigin));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_gpu_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, const char* const* tags, uint32_t tagCount,
    const double* points, const uint64_t* ids, uint32_t count)
{
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setGpuFieldSource(source, tags, tagCount, points,
            reinterpret_cast<const std::uint64_t*>(ids), count));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_gpu_field_source_by_id(
    LiberaSpawnableHostHandle host, uint32_t source, const uint64_t* tags, uint32_t tagCount,
    const double* points, const uint64_t* ids, uint32_t count)
{
    auto numbers = NameNumbers{};
    if (!numbers.read(tags, tagCount)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setGpuFieldSource(source, numbers.names(), points,
            reinterpret_cast<const std::uint64_t*>(ids), count));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_gpu_field_source_collected(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* collected)
{
    if (!collected) return LIBERA_INVALID_ARGUMENT;
    *collected = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        *collected = findSpawnableHost(host)->gpuFieldSourceCollected(source) ? 1u : 0u;
        return LIBERA_OK;
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_fluid_field_source(
    LiberaSpawnableHostHandle host, uint32_t source, const char* const* tags, uint32_t tagCount,
    const double* domainToEffect, const double* boxMin, const double* boxSize, const uint32_t* dims,
    const float* cells)
{
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setFluidFieldSource(source, tags, tagCount, domainToEffect,
            boxMin, boxSize, dims, cells));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_set_fluid_field_source_by_id(
    LiberaSpawnableHostHandle host, uint32_t source, const uint64_t* tags, uint32_t tagCount,
    const double* domainToEffect, const double* boxMin, const double* boxSize, const uint32_t* dims,
    const float* cells)
{
    auto numbers = NameNumbers{};
    if (!numbers.read(tags, tagCount)) return LIBERA_INVALID_ARGUMENT;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        return toLiberaResult(findSpawnableHost(host)->setFluidFieldSource(source, numbers.names(), domainToEffect,
            boxMin, boxSize, dims, cells));
    });
}
LiberaResult LIBERA_INTEROP_CALL libera_spawnable_host_fluid_field_source_readers(
    LiberaSpawnableHostHandle host, uint32_t source, uint32_t* readers)
{
    if (!readers) return LIBERA_INVALID_ARGUMENT;
    *readers = 0;
    return guardedSpawnable(host, [&]() -> LiberaResult
    {
        *readers = findSpawnableHost(host)->fluidFieldSourceReaders(source);
        return LIBERA_OK;
    });
}
